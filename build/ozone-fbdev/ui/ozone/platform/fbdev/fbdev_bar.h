// Copyright 2026 The KOBrowser Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef UI_OZONE_PLATFORM_FBDEV_FBDEV_BAR_H_
#define UI_OZONE_PLATFORM_FBDEV_FBDEV_BAR_H_

#include <string>
#include <vector>

#include "base/functional/callback.h"
#include "base/no_destructor.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "ui/events/event.h"
#include "ui/gfx/geometry/rect.h"

class SkCanvas;

namespace ui {

// A strip at the top of the screen, drawn by the platform, with the controls
// an e-reader needs and content_shell lacks: close the current page (windows
// opened by links), toggle the keyboard, exit the browser. UI thread.
// Off unless FBDEV_BAR=1 (content_shell draws its own toolbar).
class FbdevBar {
 public:
  struct Actions {
    base::RepeatingClosure close_page;
    base::RepeatingClosure toggle_keyboard;
    base::RepeatingClosure exit;
  };

  static FbdevBar* Get();

  void SetActions(Actions actions);

  // Height reserved at the top of the screen (0 when disabled).
  int height() const { return bounds_.height(); }

  // (Re)draws the bar. |can_close_page|: more than one page is open.
  void Draw(bool can_close_page);

  // A touch or mouse event at |screen_point|. Returns true if it is ours.
  bool HandleEvent(EventType type, const gfx::PointF& screen_point);

 private:
  friend class base::NoDestructor<FbdevBar>;

  enum class Action { kClosePage, kKeyboard, kExit };
  struct Button {
    std::string label;
    Action action;
    gfx::Rect rect;  // on screen
  };

  FbdevBar();
  ~FbdevBar();

  void DrawButton(SkCanvas* canvas, const Button& button, bool pressed);
  void Paint(const gfx::Rect& screen_rect, bool fast);
  int ButtonAt(const gfx::Point& p) const;

  Actions actions_;
  gfx::Rect bounds_;
  std::vector<Button> buttons_;
  SkBitmap bitmap_;
  bool can_close_page_ = false;
  int pressed_ = -1;
};

}  // namespace ui

#endif  // UI_OZONE_PLATFORM_FBDEV_FBDEV_BAR_H_
