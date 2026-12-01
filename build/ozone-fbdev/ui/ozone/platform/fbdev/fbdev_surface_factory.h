// Copyright 2026 The KOBrowser Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef UI_OZONE_PLATFORM_FBDEV_FBDEV_SURFACE_FACTORY_H_
#define UI_OZONE_PLATFORM_FBDEV_FBDEV_SURFACE_FACTORY_H_

#include <memory>

#include "ui/gfx/geometry/point.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/size.h"
#include "ui/gfx/native_ui_types.h"
#include "ui/ozone/platform/headless/headless_surface_factory.h"

class SkPixmap;

namespace ui {

// Software rendering only: every window gets a canvas whose presented
// (damaged) area is copied to the framebuffer, then refreshed on the e-ink
// panel through $FBDEV_EINK_LIB (libeink.so, FBInk as a library) or, as a
// fallback, by running $FBDEV_REFRESH (e.g. "/mnt/us/koreader/fbink -q -s")
// with "top=Y,left=X,width=W,height=H" appended.
class FbdevSurfaceFactory : public HeadlessSurfaceFactory {
 public:
  FbdevSurfaceFactory();
  FbdevSurfaceFactory(const FbdevSurfaceFactory&) = delete;
  FbdevSurfaceFactory& operator=(const FbdevSurfaceFactory&) = delete;
  ~FbdevSurfaceFactory() override;

  // SurfaceFactoryOzone:
  std::unique_ptr<SurfaceOzoneCanvas> CreateCanvasForWidget(
      gfx::AcceleratedWidget widget) override;
};

// Visible size of the framebuffer ($FBDEV_DEVICE, default /dev/fb0), or an
// empty size if it can't be opened.
gfx::Size GetFramebufferSize();

// Copies |src_rect| of |src| (32-bit Skia pixels) to the screen at |dst|.
void FramebufferPaint(const SkPixmap& src,
                      const gfx::Rect& src_rect,
                      const gfx::Point& dst);

// E-ink waveform choice (values match libeink's eink_refresh modes).
enum class RefreshMode {
  kAuto = 0,   // the controller picks from the content
  kFast = 1,   // black & white, fast (DU): typing, scrolling
  kFull = 2,   // full quality (GC16)
  kFlash = 3,  // full quality with a flash, clears ghosting
};

// Refreshes |rect| (screen coordinates) on the e-ink panel.
void FramebufferRefresh(const gfx::Rect& rect, RefreshMode mode);

// Keeps window frames out of the bottom |height| pixels (the keyboard).
void SetReservedBottom(int height);

// Where each window's canvas lands on screen (default 0,0). UI thread.
void SetWindowOrigin(gfx::AcceleratedWidget widget, const gfx::Point& origin);
void RemoveWindowOrigin(gfx::AcceleratedWidget widget);

}  // namespace ui

#endif  // UI_OZONE_PLATFORM_FBDEV_FBDEV_SURFACE_FACTORY_H_
