// Copyright 2026 The KOBrowser Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/ozone/platform/fbdev/fbdev_bar.h"

#include <stdlib.h>
#include <string.h>

#include <utility>

#include "skia/ext/font_utils.h"
#include "third_party/skia/include/core/SkCanvas.h"
#include "base/no_destructor.h"
#include "third_party/skia/include/core/SkFont.h"
#include "third_party/skia/include/core/SkFontStyle.h"
#include "third_party/skia/include/core/SkPaint.h"
#include "third_party/skia/include/core/SkPixmap.h"
#include "third_party/skia/include/core/SkTypeface.h"
#include "ui/gfx/geometry/point_conversions.h"
#include "ui/ozone/platform/fbdev/fbdev_surface_factory.h"

namespace ui {

namespace {

// KOReader's sans font if there is one (the fontconfig default is often a
// serif font on these devices).
sk_sp<SkTypeface> UiTypeface() {
  static base::NoDestructor<sk_sp<SkTypeface>> typeface([] {
    for (const char* name : {"Noto Sans", "FreeSans", "sans-serif"}) {
      if (sk_sp<SkTypeface> t =
              skia::MakeTypefaceFromName(name, SkFontStyle::Normal())) {
        return t;
      }
    }
    return skia::DefaultTypeface();
  }());
  return *typeface;
}

constexpr float kHeightFraction = 0.045f;
constexpr SkColor kBackground = SkColorSetRGB(0xe8, 0xe8, 0xe8);
constexpr SkColor kInk = SK_ColorBLACK;
constexpr SkColor kDisabledInk = SkColorSetRGB(0xa0, 0xa0, 0xa0);

}  // namespace

FbdevBar* FbdevBar::Get() {
  static base::NoDestructor<FbdevBar> bar;
  return bar.get();
}

FbdevBar::FbdevBar() {
  const char* env = getenv("FBDEV_BAR");
  // Off by default: the browser draws its own toolbar. FBDEV_BAR=1 turns
  // it on (for programs without one).
  if (!env || strcmp(env, "1") != 0) {
    return;
  }
  const gfx::Size screen = GetFramebufferSize();
  if (screen.IsEmpty()) {
    return;
  }
  const int h = static_cast<int>(screen.height() * kHeightFraction);
  bounds_ = gfx::Rect(0, 0, screen.width(), h);
  bitmap_.allocN32Pixels(bounds_.width(), bounds_.height());
  const int w = screen.width() / 3;
  buttons_ = {
      {"Close page", Action::kClosePage, gfx::Rect(0, 0, w, h)},
      {"Keyboard", Action::kKeyboard, gfx::Rect(w, 0, w, h)},
      {"Exit", Action::kExit, gfx::Rect(2 * w, 0, screen.width() - 2 * w, h)},
  };
}

FbdevBar::~FbdevBar() = default;

void FbdevBar::SetActions(Actions actions) {
  actions_ = std::move(actions);
}

void FbdevBar::DrawButton(SkCanvas* canvas, const Button& b, bool pressed) {
  const bool enabled = b.action != Action::kClosePage || can_close_page_;
  SkPaint paint;
  paint.setAntiAlias(true);
  paint.setColor(pressed ? kInk : kBackground);
  canvas->drawRect(
      SkRect::MakeXYWH(b.rect.x(), b.rect.y(), b.rect.width(), b.rect.height()),
      paint);
  // separators and bottom rule
  paint.setColor(kInk);
  canvas->drawRect(SkRect::MakeXYWH(b.rect.x(), b.rect.bottom() - 2,
                                    b.rect.width(), 2),
                   paint);
  if (b.rect.x() > 0) {
    canvas->drawRect(SkRect::MakeXYWH(b.rect.x(), b.rect.y() + b.rect.height() / 5,
                                      2, b.rect.height() * 3 / 5),
                     paint);
  }
  SkFont font(UiTypeface(), b.rect.height() * 0.45f);
  font.setEdging(SkFont::Edging::kAntiAlias);
  SkRect tb;
  const float tw = font.measureText(b.label.data(), b.label.size(),
                                    SkTextEncoding::kUTF8, &tb);
  paint.setColor(pressed ? SK_ColorWHITE : (enabled ? kInk : kDisabledInk));
  canvas->drawSimpleText(b.label.data(), b.label.size(), SkTextEncoding::kUTF8,
                         b.rect.CenterPoint().x() - tw / 2,
                         b.rect.CenterPoint().y() - (tb.top() + tb.bottom()) / 2,
                         font, paint);
}

void FbdevBar::Paint(const gfx::Rect& screen_rect, bool fast) {
  SkPixmap pixmap;
  if (bitmap_.peekPixels(&pixmap)) {
    FramebufferPaint(pixmap, screen_rect, screen_rect.origin());
    FramebufferRefresh(screen_rect,
                       fast ? RefreshMode::kFast : RefreshMode::kAuto);
  }
}

void FbdevBar::Draw(bool can_close_page) {
  if (bounds_.IsEmpty()) {
    return;
  }
  can_close_page_ = can_close_page;
  SkCanvas canvas(bitmap_);
  canvas.clear(kBackground);
  for (const Button& b : buttons_) {
    DrawButton(&canvas, b, false);
  }
  Paint(bounds_, false);
}

int FbdevBar::ButtonAt(const gfx::Point& p) const {
  for (size_t i = 0; i < buttons_.size(); ++i) {
    if (buttons_[i].rect.Contains(p)) {
      return static_cast<int>(i);
    }
  }
  return -1;
}

bool FbdevBar::HandleEvent(EventType type, const gfx::PointF& screen_point) {
  if (bounds_.IsEmpty()) {
    return false;
  }
  const gfx::Point p = gfx::ToFlooredPoint(screen_point);
  if (!bounds_.Contains(p) && pressed_ < 0) {
    return false;
  }
  switch (type) {
    case EventType::kTouchPressed:
    case EventType::kMousePressed: {
      pressed_ = ButtonAt(p);
      if (pressed_ >= 0) {
        SkCanvas canvas(bitmap_);
        DrawButton(&canvas, buttons_[pressed_], true);
        Paint(buttons_[pressed_].rect, true);
      }
      break;
    }
    case EventType::kTouchReleased:
    case EventType::kMouseReleased:
    case EventType::kTouchCancelled: {
      if (pressed_ < 0) {
        break;
      }
      const Button b = buttons_[pressed_];
      pressed_ = -1;
      SkCanvas canvas(bitmap_);
      DrawButton(&canvas, b, false);
      Paint(b.rect, true);
      if (type == EventType::kTouchCancelled) {
        break;
      }
      switch (b.action) {
        case Action::kClosePage:
          if (can_close_page_ && actions_.close_page) {
            actions_.close_page.Run();
          }
          break;
        case Action::kKeyboard:
          if (actions_.toggle_keyboard) {
            actions_.toggle_keyboard.Run();
          }
          break;
        case Action::kExit:
          if (actions_.exit) {
            actions_.exit.Run();
          }
          break;
      }
      break;
    }
    default:
      break;
  }
  return true;
}

}  // namespace ui
