// Copyright 2026 The KOBrowser Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/ozone/platform/fbdev/fbdev_surface_factory.h"

#include <dlfcn.h>
#include <fcntl.h>
#include <linux/fb.h>
#include <stdint.h>

#include <algorithm>
#include <atomic>
#include <stdlib.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

#include <map>
#include <string>
#include <vector>

#include "base/functional/bind.h"
#include "base/logging.h"
#include "base/memory/scoped_refptr.h"
#include "base/process/launch.h"
#include "base/process/process.h"
#include "base/strings/string_split.h"
#include "base/strings/stringprintf.h"
#include "base/synchronization/lock.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/thread_pool.h"
#include "base/threading/platform_thread.h"
#include "base/time/time.h"
#include "skia/ext/legacy_display_globals.h"
#include "third_party/skia/include/core/SkCanvas.h"
#include "third_party/skia/include/core/SkImageInfo.h"
#include "third_party/skia/include/core/SkPixmap.h"
#include "third_party/skia/include/core/SkRefCnt.h"
#include "third_party/skia/include/core/SkSurface.h"
#include "third_party/skia/include/core/SkSurfaceProps.h"
#include "ui/gfx/geometry/point.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/vsync_provider.h"
#include "ui/ozone/public/surface_ozone_canvas.h"

namespace ui {

namespace {

// The mapped framebuffer, shared by every canvas. Lives for the whole process.
class Framebuffer {
 public:
  static Framebuffer* Get() {
    static Framebuffer* fb = new Framebuffer();
    return fb;
  }

  bool ok() const { return mem_ != nullptr; }
  gfx::Size size() const {
    return ok() ? gfx::Size(var_.xres, var_.yres) : gfx::Size();
  }

  // Copies |rect| of |src| (32-bit Skia pixels) to the screen with its
  // top-left corner at |dst|.
  void Blit(const SkPixmap& src, gfx::Rect rect, const gfx::Point& dst) {
    rect.Intersect(gfx::Rect(src.width(), src.height()));
    // Clip against the screen in screen coordinates.
    gfx::Rect on_screen(dst, rect.size());
    on_screen.Intersect(gfx::Rect(size()));
    if (on_screen.IsEmpty()) {
      return;
    }
    rect = gfx::Rect(rect.x() + on_screen.x() - dst.x(),
                     rect.y() + on_screen.y() - dst.y(), on_screen.width(),
                     on_screen.height());
    const int dx = on_screen.x() - rect.x();
    const int dy = on_screen.y() - rect.y();
    const bool bgra = src.colorType() == kBGRA_8888_SkColorType;
    const int bpp = var_.bits_per_pixel;
    uint8_t* base = mem_ + var_.yoffset * fix_.line_length +
                    var_.xoffset * bpp / 8;
    for (int y = rect.y(); y < rect.bottom(); ++y) {
      const uint8_t* s =
          static_cast<const uint8_t*>(src.addr(rect.x(), y));
      uint8_t* d =
          base + (y + dy) * fix_.line_length + (rect.x() + dx) * bpp / 8;
      for (int x = 0; x < rect.width(); ++x, s += 4) {
        const uint32_t r = bgra ? s[2] : s[0];
        const uint32_t g = s[1];
        const uint32_t b = bgra ? s[0] : s[2];
        if (bpp == 8) {
          d[x] = static_cast<uint8_t>((r * 77 + g * 151 + b * 28) >> 8);
        } else if (bpp == 16) {
          reinterpret_cast<uint16_t*>(d)[x] = static_cast<uint16_t>(
              ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
        } else if (bpp == 32) {
          uint32_t v = (r << var_.red.offset) | (g << var_.green.offset) |
                       (b << var_.blue.offset);
          if (var_.transp.length) {
            v |= 0xffu << var_.transp.offset;
          }
          reinterpret_cast<uint32_t*>(d)[x] = v;
        }
      }
    }
  }

  // Asks the panel to refresh |rect|. With libeink this is a direct ioctl;
  // with the $FBDEV_REFRESH command, requests arriving while a refresh runs
  // are merged into the next one.
  void Refresh(const gfx::Rect& rect, RefreshMode mode) {
    if (eink_refresh_) {
      gfx::Rect r = rect;
      r.Intersect(gfx::Rect(size()));
      if (r.IsEmpty()) {
        return;
      }
      if (mode == RefreshMode::kAuto) {
        QueuePageRefresh(r);
        return;
      }
      {
        base::AutoLock lock(eink_lock_);
        eink_refresh_(r.y(), r.x(), r.width(), r.height(),
                      static_cast<int>(mode));
      }
      if (mode == RefreshMode::kFast) {
        ScheduleSettle(r);
      }
      return;
    }
    if (refresh_cmd_.empty()) {
      return;
    }
    scoped_refptr<base::SequencedTaskRunner> runner;
    {
      base::AutoLock lock(lock_);
      pending_.Union(rect);
      // Created lazily: the first Get() can run before the thread pool exists.
      if (!refresh_runner_) {
        refresh_runner_ = base::ThreadPool::CreateSequencedTaskRunner(
            {base::MayBlock(), base::WithBaseSyncPrimitives(),
             base::TaskPriority::USER_BLOCKING,
             base::TaskShutdownBehavior::CONTINUE_ON_SHUTDOWN});
      }
      runner = refresh_runner_;
    }
    runner->PostTask(FROM_HERE,
                              base::BindOnce(&Framebuffer::RunRefresh,
                                             base::Unretained(this)));
  }

 private:
  Framebuffer() {
    const char* dev = getenv("FBDEV_DEVICE");
    fd_ = open(dev ? dev : "/dev/fb0", O_RDWR | O_CLOEXEC);
    if (fd_ < 0 || ioctl(fd_, FBIOGET_FSCREENINFO, &fix_) < 0 ||
        ioctl(fd_, FBIOGET_VSCREENINFO, &var_) < 0) {
      PLOG(ERROR) << "fbdev: cannot open framebuffer";
      return;
    }
    void* mem =
        mmap(nullptr, fix_.smem_len, PROT_READ | PROT_WRITE, MAP_SHARED, fd_, 0);
    if (mem == MAP_FAILED) {
      PLOG(ERROR) << "fbdev: mmap failed";
      return;
    }
    mem_ = static_cast<uint8_t*>(mem);
    if (const char* cmd = getenv("FBDEV_REFRESH")) {
      refresh_cmd_ = base::SplitString(cmd, " ", base::TRIM_WHITESPACE,
                                       base::SPLIT_WANT_NONEMPTY);
    }
    // libeink.so (build/eink): FBInk as a library, one ioctl per refresh.
    if (const char* lib = getenv("FBDEV_EINK_LIB")) {
      if (void* h = dlopen(lib, RTLD_NOW | RTLD_LOCAL)) {
        auto init = reinterpret_cast<int (*)()>(dlsym(h, "eink_init"));
        auto refresh =
            reinterpret_cast<int (*)(int, int, int, int, int)>(
                dlsym(h, "eink_refresh"));
        auto device =
            reinterpret_cast<const char* (*)()>(dlsym(h, "eink_device"));
        if (init && refresh && init() == 0) {
          eink_refresh_ = refresh;
          eink_wait_ = reinterpret_cast<int (*)()>(dlsym(h, "eink_wait"));
          LOG(WARNING) << "fbdev: libeink " << lib << " on "
                       << (device ? device() : "?");
        } else {
          LOG(ERROR) << "fbdev: libeink init failed, using FBDEV_REFRESH";
        }
      } else {
        LOG(ERROR) << "fbdev: cannot load " << lib << ": " << dlerror();
      }
    }
    LOG(WARNING) << "fbdev: " << var_.xres << "x" << var_.yres << " "
                 << var_.bits_per_pixel << "bpp, stride " << fix_.line_length
                 << ", refresh: " << (getenv("FBDEV_REFRESH") ?: "(none)");
  }

  // Page updates. Chromium presents up to 60 frames a second, an e-ink
  // update takes hundreds of milliseconds, and overlapping updates smear. So
  // one update at a time: send it, wait until the panel has finished, then
  // send everything that changed meanwhile as one. The waveform is
  // FBDEV_WAVEFORM: reagl (default; GL16 where missing), gl16, du (fastest,
  // ghosts), auto (the controller picks).
  void QueuePageRefresh(const gfx::Rect& r) {
    scoped_refptr<base::SequencedTaskRunner> runner;
    {
      base::AutoLock lock(lock_);
      page_rect_.Union(r);
      if (page_refresh_running_) {
        return;  // picked up by the running loop
      }
      page_refresh_running_ = true;
      if (!page_runner_) {
        page_runner_ = base::ThreadPool::CreateSequencedTaskRunner(
            {base::MayBlock(), base::TaskPriority::USER_BLOCKING,
             base::TaskShutdownBehavior::CONTINUE_ON_SHUTDOWN});
      }
      runner = page_runner_;
    }
    runner->PostTask(FROM_HERE, base::BindOnce(&Framebuffer::PageRefreshLoop,
                                               base::Unretained(this)));
  }

  static int PageWaveform() {
    static const int mode = [] {
      const char* env = getenv("FBDEV_WAVEFORM");
      const std::string w = env ? env : "reagl";
      if (w == "auto") return 0;
      if (w == "du") return 1;
      if (w == "gl16") return 4;
      return 5;  // reagl
    }();
    return mode;
  }

  void PageRefreshLoop() {
    for (;;) {
      gfx::Rect r;
      {
        base::AutoLock lock(lock_);
        r = page_rect_;
        page_rect_ = gfx::Rect();
        if (r.IsEmpty()) {
          page_refresh_running_ = false;
          return;
        }
      }
      {
        base::AutoLock lock(eink_lock_);
        eink_refresh_(r.y(), r.x(), r.width(), r.height(), PageWaveform());
      }
      if (eink_wait_) {
        eink_wait_();  // not under eink_lock_: keys may refresh meanwhile
      } else {
        base::PlatformThread::Sleep(base::Milliseconds(150));
      }
      ScheduleSettle(r);
    }
  }

  // Fast updates (scrolling, typing) leave ghosts of the previous image on
  // the panel, worse on some Kindles. Once the screen has been still for
  // FBDEV_SETTLE_MS (default 500, 0 = off), the area that changed gets one
  // high-quality refresh (GC16, no flash).
  void ScheduleSettle(const gfx::Rect& r) {
    static const int delay_ms = [] {
      const char* env = getenv("FBDEV_SETTLE_MS");
      return env ? atoi(env) : 500;
    }();
    if (delay_ms <= 0) {
      return;
    }
    scoped_refptr<base::SequencedTaskRunner> runner;
    uint64_t generation;
    {
      base::AutoLock lock(lock_);
      settle_rect_.Union(r);
      generation = ++settle_generation_;
      if (!settle_runner_) {
        settle_runner_ = base::ThreadPool::CreateSequencedTaskRunner(
            {base::MayBlock(), base::TaskPriority::USER_VISIBLE,
             base::TaskShutdownBehavior::CONTINUE_ON_SHUTDOWN});
      }
      runner = settle_runner_;
    }
    runner->PostDelayedTask(
        FROM_HERE,
        base::BindOnce(&Framebuffer::Settle, base::Unretained(this),
                       generation),
        base::Milliseconds(delay_ms));
  }

  void Settle(uint64_t generation) {
    gfx::Rect r;
    {
      base::AutoLock lock(lock_);
      if (generation != settle_generation_) {
        return;  // the screen changed again since; a later task will do it
      }
      r = settle_rect_;
      settle_rect_ = gfx::Rect();
    }
    if (!r.IsEmpty()) {
      base::AutoLock lock(eink_lock_);
      eink_refresh_(r.y(), r.x(), r.width(), r.height(),
                    static_cast<int>(RefreshMode::kFull));
    }
  }

  void RunRefresh() {
    gfx::Rect r;
    {
      base::AutoLock lock(lock_);
      r = pending_;
      pending_ = gfx::Rect();
    }
    r.Intersect(gfx::Rect(size()));
    if (r.IsEmpty()) {
      return;
    }
    std::vector<std::string> argv = refresh_cmd_;
    argv.push_back(base::StringPrintf("top=%d,left=%d,width=%d,height=%d",
                                      r.y(), r.x(), r.width(), r.height()));
    base::Process p = base::LaunchProcess(argv, base::LaunchOptions());
    if (p.IsValid()) {
      int code;
      p.WaitForExit(&code);
    }
  }

  int fd_ = -1;
  uint8_t* mem_ = nullptr;
  fb_var_screeninfo var_{};
  fb_fix_screeninfo fix_{};
  std::vector<std::string> refresh_cmd_;
  int (*eink_refresh_)(int top, int left, int width, int height,
                       int mode) = nullptr;
  int (*eink_wait_)() = nullptr;
  base::Lock eink_lock_;  // one ioctl at a time on the shared fd
  scoped_refptr<base::SequencedTaskRunner> refresh_runner_;  // Guarded by |lock_|.
  base::Lock lock_;
  gfx::Rect pending_;  // Guarded by |lock_|.
  gfx::Rect settle_rect_;  // Guarded by |lock_|.
  gfx::Rect page_rect_;  // Guarded by |lock_|.
  bool page_refresh_running_ = false;  // Guarded by |lock_|.
  scoped_refptr<base::SequencedTaskRunner> page_runner_;  // Guarded by |lock_|.
  uint64_t settle_generation_ = 0;  // Guarded by |lock_|.
  scoped_refptr<base::SequencedTaskRunner> settle_runner_;  // Guarded by |lock_|.
};

// Screen position of each window, set on the UI thread by the platform and
// read by canvases on the compositor thread.
class WindowOrigins {
 public:
  static WindowOrigins* Get() {
    static WindowOrigins* o = new WindowOrigins();
    return o;
  }
  void Set(gfx::AcceleratedWidget w, const gfx::Point& p) {
    base::AutoLock lock(lock_);
    origins_[w] = p;
  }
  void Remove(gfx::AcceleratedWidget w) {
    base::AutoLock lock(lock_);
    origins_.erase(w);
  }
  gfx::Point Lookup(gfx::AcceleratedWidget w) {
    base::AutoLock lock(lock_);
    auto it = origins_.find(w);
    return it == origins_.end() ? gfx::Point() : it->second;
  }

 private:
  base::Lock lock_;
  std::map<gfx::AcceleratedWidget, gfx::Point> origins_;
};

// Height of the band at the bottom of the screen owned by the on-screen
// keyboard (0 when it is hidden). Window frames never draw into it: one
// rendered at the old size could otherwise land right after the keyboard and
// cover it.
std::atomic<int> g_reserved_bottom{0};

class FbdevCanvas : public SurfaceOzoneCanvas {
 public:
  explicit FbdevCanvas(gfx::AcceleratedWidget widget) : widget_(widget) {}
  ~FbdevCanvas() override = default;

  // SurfaceOzoneCanvas:
  void ResizeCanvas(const gfx::Size& viewport_size, float scale) override {
    SkSurfaceProps props = skia::LegacyDisplayGlobals::GetSkSurfaceProps();
    surface_ = SkSurfaces::Raster(
        SkImageInfo::MakeN32Premul(viewport_size.width(),
                                   viewport_size.height()),
        &props);
  }
  SkCanvas* GetCanvas() override { return surface_->getCanvas(); }
  void PresentCanvas(const gfx::Rect& damage) override {
    Framebuffer* fb = Framebuffer::Get();
    SkPixmap pixmap;
    if (!fb->ok() || !surface_ || !surface_->peekPixels(&pixmap)) {
      return;
    }
    gfx::Rect r = damage;
    r.Intersect(gfx::Rect(pixmap.width(), pixmap.height()));
    if (r.IsEmpty()) {
      return;
    }
    const gfx::Point origin = WindowOrigins::Get()->Lookup(widget_);
    if (const int reserved = g_reserved_bottom.load()) {
      const int limit = fb->size().height() - reserved - origin.y();
      r.Intersect(gfx::Rect(r.x(), 0, r.width(), std::max(0, limit)));
      if (r.IsEmpty()) {
        return;
      }
    }
    fb->Blit(pixmap, r, origin + r.OffsetFromOrigin());
    fb->Refresh(r + origin.OffsetFromOrigin(), RefreshMode::kAuto);
  }
  std::unique_ptr<gfx::VSyncProvider> CreateVSyncProvider() override {
    return nullptr;
  }

 private:
  const gfx::AcceleratedWidget widget_;
  sk_sp<SkSurface> surface_;
};

}  // namespace

FbdevSurfaceFactory::FbdevSurfaceFactory()
    : HeadlessSurfaceFactory(base::FilePath()) {}

FbdevSurfaceFactory::~FbdevSurfaceFactory() = default;

std::unique_ptr<SurfaceOzoneCanvas> FbdevSurfaceFactory::CreateCanvasForWidget(
    gfx::AcceleratedWidget widget) {
  return std::make_unique<FbdevCanvas>(widget);
}

gfx::Size GetFramebufferSize() {
  return Framebuffer::Get()->size();
}

void FramebufferPaint(const SkPixmap& src,
                      const gfx::Rect& src_rect,
                      const gfx::Point& dst) {
  if (Framebuffer::Get()->ok()) {
    Framebuffer::Get()->Blit(src, src_rect, dst);
  }
}

void SetReservedBottom(int height) {
  g_reserved_bottom.store(std::max(0, height));
}

void FramebufferRefresh(const gfx::Rect& rect, RefreshMode mode) {
  if (Framebuffer::Get()->ok()) {
    Framebuffer::Get()->Refresh(rect, mode);
  }
}

void SetWindowOrigin(gfx::AcceleratedWidget widget, const gfx::Point& origin) {
  WindowOrigins::Get()->Set(widget, origin);
}

void RemoveWindowOrigin(gfx::AcceleratedWidget widget) {
  WindowOrigins::Get()->Remove(widget);
}

}  // namespace ui
