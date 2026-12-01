// Copyright 2026 The KOBrowser Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// kindle patch: Ozone platform for e-readers. Chromium renders in software;
// frames go straight to /dev/fb0 (fbdev_surface_factory.cc) and input comes
// from /dev/input/event* through Chromium's evdev code. Windows, screen and
// window management are the headless platform's.
//
// Environment:
//   FBDEV_DEVICE          framebuffer device (default /dev/fb0)
//   FBDEV_REFRESH         e-ink refresh command, region appended
//   FBDEV_TOUCH_SWAP_XY   1: swap touch axes (before scaling)
//   FBDEV_TOUCH_MIRROR_X  1: mirror touch x (after scaling)
//   FBDEV_TOUCH_MIRROR_Y  1: mirror touch y (after scaling)

#include "ui/ozone/platform/fbdev/ozone_platform_fbdev.h"

#include <dirent.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>

#include <algorithm>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/command_line.h"
#include "base/files/file_path.h"
#include "base/logging.h"
#include "base/time/time.h"
#include "base/functional/bind.h"
#include "base/no_destructor.h"
#include "base/strings/stringprintf.h"
#include "base/synchronization/lock.h"
#include "base/task/single_thread_task_runner.h"
#include "build/build_config.h"
#include "ui/base/cursor/cursor_factory.h"
#include "ui/base/ime/input_method_minimal.h"
#include "ui/display/types/native_display_delegate.h"
#include "ui/events/devices/device_data_manager.h"
#include "ui/events/devices/touchscreen_device.h"
#include "ui/events/event.h"
#include "ui/events/event_utils.h"
#include "ui/events/ozone/device/device_event.h"
#include "ui/events/ozone/device/device_event_observer.h"
#include "ui/events/ozone/device/device_manager.h"
#include "ui/events/ozone/evdev/cursor_delegate_evdev.h"
#include "ui/events/ozone/evdev/event_factory_evdev.h"
#include "ui/events/ozone/events_ozone.h"
#include "ui/events/ozone/layout/keyboard_layout_engine_manager.h"
#include "ui/events/ozone/layout/stub/stub_keyboard_layout_engine.h"
#include "ui/events/platform/platform_event_dispatcher.h"
#include "ui/events/platform/platform_event_source.h"
#include "ui/gfx/geometry/point_f.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/ozone/common/bitmap_cursor_factory.h"
#include "ui/ozone/common/stub_overlay_manager.h"
#include "ui/ozone/platform/fbdev/fbdev_bar.h"
#include "ui/ozone/platform/fbdev/fbdev_keyboard.h"
#include "ui/ozone/platform/fbdev/fbdev_surface_factory.h"
#include "ui/ozone/platform/headless/headless_screen.h"
#include "ui/ozone/platform/headless/headless_window.h"
#include "ui/ozone/platform/headless/headless_window_manager.h"
#include "ui/ozone/platform/headless/ozone_platform_headless.h"
#include "ui/ozone/public/gpu_platform_support_host.h"
#include "ui/ozone/public/ozone_switches.h"
#include "ui/ozone/public/system_input_injector.h"
#include "ui/platform_window/platform_window_init_properties.h"

namespace ui {

namespace {

bool EnvFlag(const char* name) {
  const char* v = getenv(name);
  return v && strcmp(v, "0") != 0 && *v;
}

// No visible cursor; only tracks where a mouse (if any) points.
class FbdevCursor : public CursorDelegateEvdev {
 public:
  FbdevCursor() = default;
  ~FbdevCursor() override = default;

  void MoveCursor(const gfx::Vector2dF& delta) override {
    base::AutoLock lock(lock_);
    location_ += delta;
    location_.SetToMax(gfx::PointF());
    gfx::Size s = GetFramebufferSize();
    location_.SetToMin(gfx::PointF(s.width() - 1, s.height() - 1));
  }
  void MoveCursorTo(gfx::AcceleratedWidget widget,
                    const gfx::PointF& location) override {
    MoveCursorTo(location);
  }
  void MoveCursorTo(const gfx::PointF& location) override {
    base::AutoLock lock(lock_);
    location_ = location;
  }
  gfx::PointF GetLocation() override {
    base::AutoLock lock(lock_);
    return location_;
  }
  bool IsCursorVisible() override { return false; }
  gfx::Rect GetCursorConfinedBounds() override {
    return gfx::Rect(GetFramebufferSize());
  }
  void InitializeOnEvdev() override {}

 private:
  base::Lock lock_;
  gfx::PointF location_;
};

// Maps raw touchscreen coordinates (tuxels) to framebuffer pixels.
gfx::PointF MapTouch(const Event& event, gfx::PointF p) {
  gfx::Size range;
  for (const TouchscreenDevice& t :
       DeviceDataManager::GetInstance()->GetTouchscreenDevices()) {
    if (t.id == event.source_device_id()) {
      range = t.size;
    }
  }
  float x = p.x(), y = p.y();
  const gfx::Size screen = GetFramebufferSize();
  // FBDEV_TOUCH_SWAP_XY=1/0 decides; unset: swap when the touch panel's
  // orientation (raw range) differs from the screen's, e.g. a landscape
  // panel under a portrait framebuffer (Kobo).
  bool swap;
  if (getenv("FBDEV_TOUCH_SWAP_XY")) {
    swap = EnvFlag("FBDEV_TOUCH_SWAP_XY");
  } else {
    swap = !range.IsEmpty() && !screen.IsEmpty() &&
           (range.width() > range.height()) !=
               (screen.width() > screen.height());
  }
  if (swap) {
    std::swap(x, y);
    range = gfx::Size(range.height(), range.width());
  }
  if (!range.IsEmpty() && !screen.IsEmpty()) {
    x = x * screen.width() / range.width();
    y = y * screen.height() / range.height();
  }
  if (EnvFlag("FBDEV_TOUCH_MIRROR_X")) {
    x = screen.width() - 1 - x;
  }
  if (EnvFlag("FBDEV_TOUCH_MIRROR_Y")) {
    y = screen.height() - 1 - y;
  }
  return gfx::PointF(x, y);
}

// A headless window that also receives the evdev events. Only the most
// recently created visible window (e.g. an open menu) gets them.
class FbdevWindow : public HeadlessWindow, public PlatformEventDispatcher {
 public:
  FbdevWindow(PlatformWindowDelegate* delegate,
              HeadlessWindowManager* manager,
              const gfx::Rect& bounds,
              bool top_level)
      : HeadlessWindow(delegate, manager, bounds), top_level_(top_level) {
    SetWindowOrigin(widget(), bounds.origin());
    Windows().push_back(this);
    PlatformEventSource::GetInstance()->AddPlatformEventDispatcher(this);
    if (top_level_) {
      FbdevBar::Get()->Draw(TopLevelCount() > 1);
    }
  }
  ~FbdevWindow() override {
    PlatformEventSource::GetInstance()->RemovePlatformEventDispatcher(this);
    std::erase(Windows(), this);
    if (IsVisible()) {
      DamageOthers(GetBoundsInPixels());
    }
    RemoveWindowOrigin(widget());
    if (top_level_ && TopLevelCount() > 0) {
      FbdevBar::Get()->Draw(TopLevelCount() > 1);
    }
  }

  // Top-level windows fill the work area: the screen minus the bar at the
  // top and, while it is open, the keyboard at the bottom.
  static gfx::Rect WorkArea() {
    const gfx::Size s = GetFramebufferSize();
    const int top = FbdevBar::Get()->height();
    return gfx::Rect(0, top, s.width(),
                     std::max(1, s.height() - top - BottomReserve()));
  }

  // The keyboard asks for |height| pixels at the bottom (0 to give them back).
  static void ReserveBottom(int height) {
    BottomReserve() = height;
    SetReservedBottom(height);
    const gfx::Rect area = WorkArea();
    for (FbdevWindow* w : Windows()) {
      if (w->top_level_ && w->GetBoundsInPixels() != area) {
        w->SetBoundsInPixels(area);
      }
    }
  }

  // Bar actions.
  static void CloseTopPage() {
    if (TopLevelCount() < 2) {
      return;
    }
    for (auto it = Windows().rbegin(); it != Windows().rend(); ++it) {
      if ((*it)->top_level_ && (*it)->IsVisible()) {
        (*it)->delegate()->OnCloseRequest();
        return;
      }
    }
  }
  static void CloseAll() {
    const std::vector<FbdevWindow*> windows = Windows();
    for (FbdevWindow* w : windows) {
      if (std::ranges::contains(Windows(), w) && w->top_level_) {
        w->delegate()->OnCloseRequest();
      }
    }
    // content_shell quits when its last window closes; make sure we do.
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostDelayedTask(
        FROM_HERE, base::BindOnce([] { raise(SIGTERM); }), base::Seconds(5));
  }

  // Delivers a keyboard-generated key event to the topmost window.
  static void SendKey(KeyEvent* event) {
    if (FbdevWindow* top = Top()) {
      top->delegate()->DispatchEvent(event);
    }
  }

  // PlatformWindow:
  void SetBoundsInPixels(const gfx::Rect& bounds) override {
    // Pages always fill the work area, whatever size the browser asks for
    // (content_shell defaults to 800x600); the delegate is told the real
    // bounds either way.
    const gfx::Rect b = top_level_ ? WorkArea() : bounds;
    SetWindowOrigin(widget(), b.origin());
    HeadlessWindow::SetBoundsInPixels(b);
  }
  void Hide() override {
    const bool was_visible = IsVisible();
    HeadlessWindow::Hide();
    if (was_visible) {
      DamageOthers(GetBoundsInPixels());
    }
  }

  // PlatformWindow: no window decorations (Views would draw its own title bar
  // and min/max/close buttons otherwise).
  bool ShouldUseNativeFrame() const override { return true; }

  // PlatformEventDispatcher:
  bool CanDispatchEvent(const PlatformEvent& event) override {
    return Top() == this;
  }
  uint32_t DispatchEvent(const PlatformEvent& event) override {
    if (event->IsLocatedEvent()) {
      LocatedEvent* located = event->AsLocatedEvent();
      gfx::PointF screen = located->location_f();
      if (event->IsTouchEvent()) {
        screen = MapTouch(*event, screen);
      }
      static const bool debug = EnvFlag("FBDEV_DEBUG_INPUT");
      if (debug) {
        LOG(WARNING) << "fbdev: input " << EventTypeName(event->type())
                     << " raw " << located->location_f().ToString()
                     << " screen " << screen.ToString() << " window "
                     << GetBoundsInPixels().ToString();
        if (event->IsTouchEvent()) {
          const PointerDetails& d = event->AsTouchEvent()->pointer_details();
          LOG(WARNING) << "fbdev:   id " << d.id << " radius " << d.radius_x
                       << "x" << d.radius_y << " force " << d.force
                       << " age_ms "
                       << (base::TimeTicks::Now() - event->time_stamp())
                              .InMillisecondsF();
        }
      }
      if ((event->IsTouchEvent() || event->IsMouseEvent()) &&
          (FbdevBar::Get()->HandleEvent(event->type(), screen) ||
           FbdevKeyboard::Get()->HandleEvent(event->type(), screen))) {
        return POST_DISPATCH_STOP_PROPAGATION;
      }
      const gfx::Point origin = GetBoundsInPixels().origin();
      located->set_root_location_f(screen);
      located->set_location_f(
          gfx::PointF(screen.x() - origin.x(), screen.y() - origin.y()));
    }
    DispatchEventFromNativeUiEvent(
        event, base::BindOnce(&PlatformWindowDelegate::DispatchEvent,
                              base::Unretained(delegate())));
    return POST_DISPATCH_STOP_PROPAGATION;
  }

 private:
  static std::vector<FbdevWindow*>& Windows() {
    static base::NoDestructor<std::vector<FbdevWindow*>> windows;
    return *windows;
  }

  static int& BottomReserve() {
    static int reserve = 0;
    return reserve;
  }

  static int TopLevelCount() {
    return std::ranges::count_if(Windows(),
                                 [](FbdevWindow* w) { return w->top_level_; });
  }

  // The most recently created visible window gets the input.
  static FbdevWindow* Top() {
    for (auto it = Windows().rbegin(); it != Windows().rend(); ++it) {
      if ((*it)->IsVisible()) {
        return *it;
      }
    }
    return nullptr;
  }

  // Makes the other windows repaint |screen_rect| (e.g. under a closed menu).
  void DamageOthers(const gfx::Rect& screen_rect) {
    for (FbdevWindow* w : Windows()) {
      if (w == this || !w->IsVisible()) {
        continue;
      }
      gfx::Rect r = screen_rect;
      r.Intersect(w->GetBoundsInPixels());
      if (!r.IsEmpty()) {
        r.Offset(-w->GetBoundsInPixels().OffsetFromOrigin());
        w->delegate()->OnDamageRect(r);
      }
    }
  }

  const bool top_level_;
};

// Lists /dev/input/event* once, at startup (e-readers have no hotplug that
// matters). Chromium's DeviceManagerManual found no devices on the Kindle:
// its fnmatch("event*[0-9]") fails under the Kindle's locale (LC_ALL is set
// to en_US.utf8, read with our bundled glibc).
class FbdevDeviceManager : public DeviceManager {
 public:
  void ScanDevices(DeviceEventObserver* observer) override {
    std::vector<std::string> names;
    if (DIR* dir = opendir("/dev/input")) {
      while (struct dirent* e = readdir(dir)) {
        // "event<N>" (no fnmatch: its [0-9] depends on the locale).
        const std::string_view name(e->d_name);
        if (name.size() > 5 && name.starts_with("event") &&
            std::ranges::all_of(name.substr(5),
                                [](char c) { return c >= '0' && c <= '9'; })) {
          names.emplace_back(name);
        }
      }
      closedir(dir);
    } else {
      PLOG(ERROR) << "fbdev: /dev/input";
    }
    std::sort(names.begin(), names.end());
    std::string list;
    for (const std::string& name : names) {
      list += " " + name;
      observer->OnDeviceEvent(DeviceEvent(
          DeviceEvent::INPUT, DeviceEvent::ADD,
          base::FilePath("/dev/input").Append(name)));
    }
    LOG(WARNING) << "fbdev: input devices:" << list;
  }
  void AddObserver(DeviceEventObserver* observer) override {}
  void RemoveObserver(DeviceEventObserver* observer) override {}
};

class OzonePlatformFbdevImpl : public OzonePlatformHeadless {
 public:
  OzonePlatformFbdevImpl() = default;
  OzonePlatformFbdevImpl(const OzonePlatformFbdevImpl&) = delete;
  OzonePlatformFbdevImpl& operator=(const OzonePlatformFbdevImpl&) = delete;
  ~OzonePlatformFbdevImpl() override = default;

  // OzonePlatformHeadless:
  HeadlessWindowManager* GetHeadlessWindowManager() override {
    return window_manager_.get();
  }

  // OzonePlatform:
  SurfaceFactoryOzone* GetSurfaceFactoryOzone() override {
    return surface_factory_.get();
  }
  OverlayManagerOzone* GetOverlayManager() override {
    return overlay_manager_.get();
  }
  CursorFactory* GetCursorFactory() override { return cursor_factory_.get(); }
  InputController* GetInputController() override {
    return event_factory_->input_controller();
  }
  GpuPlatformSupportHost* GetGpuPlatformSupportHost() override {
    return gpu_platform_support_host_.get();
  }
  std::unique_ptr<SystemInputInjector> CreateSystemInputInjector() override {
    return nullptr;
  }
  std::unique_ptr<PlatformWindow> CreatePlatformWindow(
      PlatformWindowDelegate* delegate,
      PlatformWindowInitProperties properties) override {
    // Browser windows (including pages opened as popups) fill the screen;
    // menus, tooltips and bubbles keep the bounds they ask for.
    const bool top_level = properties.type == PlatformWindowType::kWindow;
    gfx::Rect bounds = properties.bounds;
    const gfx::Size screen = GetFramebufferSize();
    if (top_level && !screen.IsEmpty()) {
      bounds = FbdevWindow::WorkArea();
    }
    return std::make_unique<FbdevWindow>(delegate, window_manager_.get(),
                                         bounds, top_level);
  }
  bool IsWindowCompositingSupported() const override { return true; }
  std::unique_ptr<display::NativeDisplayDelegate> CreateNativeDisplayDelegate()
      override {
    return nullptr;
  }
  std::unique_ptr<PlatformScreen> CreateScreen() override {
    return std::make_unique<HeadlessScreen>();
  }
  void InitScreen(PlatformScreen* screen) override {}
  std::unique_ptr<InputMethod> CreateInputMethod(
      ImeKeyEventDispatcher* ime_key_event_dispatcher,
      gfx::AcceleratedWidget widget) override {
    return std::make_unique<InputMethodFbdev>(ime_key_event_dispatcher);
  }

#if BUILDFLAG(IS_LINUX)
  const PlatformProperties& GetPlatformProperties() override {
    static base::NoDestructor<OzonePlatform::PlatformProperties> properties;
    return *properties;
  }
#endif

  bool InitializeUI(const InitParams& params) override {
    // The screen is the framebuffer, unless --ozone-override-screen-size says
    // otherwise (HeadlessScreen reads that switch).
    base::CommandLine* cmd = base::CommandLine::ForCurrentProcess();
    const gfx::Size fb = GetFramebufferSize();
    if (!cmd->HasSwitch(switches::kOzoneOverrideScreenSize) && !fb.IsEmpty()) {
      cmd->AppendSwitchASCII(
          switches::kOzoneOverrideScreenSize,
          base::StringPrintf("%d,%d", fb.width(), fb.height()));
    }

    window_manager_ = std::make_unique<HeadlessWindowManager>();
    surface_factory_ = std::make_unique<FbdevSurfaceFactory>();
    if (!DeviceDataManager::HasInstance()) {
      DeviceDataManager::CreateInstance();
    }
    keyboard_layout_engine_ = std::make_unique<StubKeyboardLayoutEngine>();
    KeyboardLayoutEngineManager::SetKeyboardLayoutEngine(
        keyboard_layout_engine_.get());

    // Plain /dev/input scan (no udev on e-readers).
    device_manager_ = std::make_unique<FbdevDeviceManager>();
    cursor_ = std::make_unique<FbdevCursor>();
    // Also the PlatformEventSource; starts reading devices once the first
    // window registers as a dispatcher.
    event_factory_ = std::make_unique<EventFactoryEvdev>(
        cursor_.get(), device_manager_.get(),
        KeyboardLayoutEngineManager::GetKeyboardLayoutEngine());
    // Replaced in PostCreateMainMessageLoop(), which not every embedder calls.
    if (base::SingleThreadTaskRunner::HasCurrentDefault()) {
      event_factory_->SetUserInputTaskRunner(
          base::SingleThreadTaskRunner::GetCurrentDefault());
    }

    FbdevKeyboard::Get()->SetCallbacks(
        base::BindRepeating(&FbdevWindow::ReserveBottom),
        base::BindRepeating(&FbdevWindow::SendKey));
    FbdevBar::Get()->SetActions(
        {.close_page = base::BindRepeating(&FbdevWindow::CloseTopPage),
         .toggle_keyboard = base::BindRepeating(
             [] { FbdevKeyboard::Get()->Toggle(); }),
         .exit = base::BindRepeating(&FbdevWindow::CloseAll)});

    overlay_manager_ = std::make_unique<StubOverlayManager>();
    cursor_factory_ = std::make_unique<BitmapCursorFactory>();
    gpu_platform_support_host_.reset(CreateStubGpuPlatformSupportHost());
    return true;
  }

  void PostCreateMainMessageLoop(base::OnceCallback<void()> shutdown_cb,
                                 scoped_refptr<base::SingleThreadTaskRunner>
                                     user_input_task_runner) override {
    // evdev posts device and input events to this thread.
    event_factory_->SetUserInputTaskRunner(std::move(user_input_task_runner));
  }

  void InitializeGPU(const InitParams& params) override {
    if (!surface_factory_) {
      surface_factory_ = std::make_unique<FbdevSurfaceFactory>();
    }
  }

 private:
  std::unique_ptr<KeyboardLayoutEngine> keyboard_layout_engine_;
  std::unique_ptr<HeadlessWindowManager> window_manager_;
  std::unique_ptr<FbdevSurfaceFactory> surface_factory_;
  std::unique_ptr<DeviceManager> device_manager_;
  std::unique_ptr<FbdevCursor> cursor_;
  std::unique_ptr<EventFactoryEvdev> event_factory_;
  std::unique_ptr<CursorFactory> cursor_factory_;
  std::unique_ptr<GpuPlatformSupportHost> gpu_platform_support_host_;
  std::unique_ptr<OverlayManagerOzone> overlay_manager_;
};

}  // namespace

OzonePlatform* CreateOzonePlatformFbdev() {
  return new OzonePlatformFbdevImpl();
}

}  // namespace ui
