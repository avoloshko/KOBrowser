// Copyright 2026 The KOBrowser Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/ozone/platform/fbdev/fbdev_keyboard.h"

#include <algorithm>
#include <utility>

#include "base/no_destructor.h"
#include "base/strings/utf_string_conversions.h"
#include "skia/ext/font_utils.h"
#include "third_party/skia/include/core/SkCanvas.h"
#include "third_party/skia/include/core/SkFont.h"
#include "third_party/skia/include/core/SkFontStyle.h"
#include "third_party/skia/include/core/SkPaint.h"
#include "third_party/skia/include/core/SkPixmap.h"
#include "third_party/skia/include/core/SkRRect.h"
#include "third_party/skia/include/core/SkTypeface.h"
#include "ui/base/ime/text_input_client.h"
#include "ui/base/ime/text_input_type.h"
#include "ui/events/event_utils.h"
#include "ui/events/keycodes/dom/dom_code.h"
#include "ui/events/keycodes/dom/dom_key.h"
#include "ui/events/keycodes/keyboard_codes.h"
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

// Share of the screen height the keyboard takes.
constexpr float kHeightFraction = 0.30f;
constexpr int kRows = 4;

constexpr SkColor kBackground = SkColorSetRGB(0xe0, 0xe0, 0xe0);
constexpr SkColor kKeyFace = SK_ColorWHITE;
constexpr SkColor kSpecialFace = SkColorSetRGB(0xc8, 0xc8, 0xc8);
constexpr SkColor kInk = SK_ColorBLACK;

}  // namespace

FbdevKeyboard* FbdevKeyboard::Get() {
  static base::NoDestructor<FbdevKeyboard> keyboard;
  return keyboard.get();
}

FbdevKeyboard::FbdevKeyboard() = default;
FbdevKeyboard::~FbdevKeyboard() = default;

void FbdevKeyboard::SetCallbacks(ReserveCallback reserve,
                                 SendKeyCallback send_key) {
  reserve_ = std::move(reserve);
  send_key_ = std::move(send_key);
}

void FbdevKeyboard::Show(InputMethodFbdev* input_method) {
  input_method_ = input_method;
  if (!visible_) {
    Open();
  } else if (reserve_) {
    reserve_.Run(bounds_.height());  // e.g. a window opened meanwhile
  }
}

void FbdevKeyboard::Hide(InputMethodFbdev* input_method) {
  if (input_method == input_method_ && visible_) {
    Close();
  }
}

void FbdevKeyboard::Toggle() {
  if (visible_) {
    Close();
  } else if (input_method_) {
    Open();
  }
}

void FbdevKeyboard::InputMethodDestroyed(InputMethodFbdev* input_method) {
  if (input_method != input_method_) {
    return;
  }
  input_method_ = nullptr;
  if (visible_) {
    Close();
  }
}

void FbdevKeyboard::Open() {
  const gfx::Size screen = GetFramebufferSize();
  if (screen.IsEmpty()) {
    return;
  }
  visible_ = true;
  symbols_ = false;
  shift_ = false;
  pressed_ = -1;
  const int height = static_cast<int>(screen.height() * kHeightFraction);
  bounds_ = gfx::Rect(0, screen.height() - height, screen.width(), height);
  bitmap_.allocN32Pixels(bounds_.width(), bounds_.height());
  Layout();
  // Shrink the browser first so it doesn't paint over the keyboard.
  if (reserve_) {
    reserve_.Run(height);
  }
  Draw();
}

void FbdevKeyboard::Close() {
  visible_ = false;
  pressed_ = -1;
  // The restored window repaints the area the keyboard used.
  if (reserve_) {
    reserve_.Run(0);
  }
}

void FbdevKeyboard::Layout() {
  struct Def {
    const char* label;
    const char* text;
    float width;
    Action action;
  };
  using A = Action;
  static const std::vector<std::vector<Def>> kLetters = {
      {{"q", "q", 1, A::kText}, {"w", "w", 1, A::kText},
       {"e", "e", 1, A::kText}, {"r", "r", 1, A::kText},
       {"t", "t", 1, A::kText}, {"y", "y", 1, A::kText},
       {"u", "u", 1, A::kText}, {"i", "i", 1, A::kText},
       {"o", "o", 1, A::kText}, {"p", "p", 1, A::kText}},
      {{"a", "a", 1, A::kText}, {"s", "s", 1, A::kText},
       {"d", "d", 1, A::kText}, {"f", "f", 1, A::kText},
       {"g", "g", 1, A::kText}, {"h", "h", 1, A::kText},
       {"j", "j", 1, A::kText}, {"k", "k", 1, A::kText},
       {"l", "l", 1, A::kText}},
      {{"Shift", "", 1.5f, A::kShift}, {"z", "z", 1, A::kText},
       {"x", "x", 1, A::kText}, {"c", "c", 1, A::kText},
       {"v", "v", 1, A::kText}, {"b", "b", 1, A::kText},
       {"n", "n", 1, A::kText}, {"m", "m", 1, A::kText},
       {"Del", "", 1.5f, A::kBackspace}},
      {{"123", "", 1.5f, A::kSymbols}, {",", ",", 1, A::kText},
       {"", " ", 4, A::kSpace}, {".", ".", 1, A::kText},
       {"Enter", "", 1.5f, A::kEnter}, {"Hide", "", 1, A::kHide}},
  };
  static const std::vector<std::vector<Def>> kSymbols = {
      {{"1", "1", 1, A::kText}, {"2", "2", 1, A::kText},
       {"3", "3", 1, A::kText}, {"4", "4", 1, A::kText},
       {"5", "5", 1, A::kText}, {"6", "6", 1, A::kText},
       {"7", "7", 1, A::kText}, {"8", "8", 1, A::kText},
       {"9", "9", 1, A::kText}, {"0", "0", 1, A::kText}},
      {{"-", "-", 1, A::kText}, {"/", "/", 1, A::kText},
       {":", ":", 1, A::kText}, {";", ";", 1, A::kText},
       {"(", "(", 1, A::kText}, {")", ")", 1, A::kText},
       {"$", "$", 1, A::kText}, {"&", "&", 1, A::kText},
       {"@", "@", 1, A::kText}, {"\"", "\"", 1, A::kText}},
      {{"=", "=", 1.5f, A::kText}, {"?", "?", 1, A::kText},
       {"!", "!", 1, A::kText}, {"'", "'", 1, A::kText},
       {"#", "#", 1, A::kText}, {"%", "%", 1, A::kText},
       {"+", "+", 1, A::kText}, {"_", "_", 1, A::kText},
       {"Del", "", 1.5f, A::kBackspace}},
      {{"ABC", "", 1.5f, A::kLetters}, {",", ",", 1, A::kText},
       {"", " ", 4, A::kSpace}, {".", ".", 1, A::kText},
       {"Enter", "", 1.5f, A::kEnter}, {"Hide", "", 1, A::kHide}},
  };

  const auto& rows = symbols_ ? kSymbols : kLetters;
  keys_.clear();
  const float unit = bounds_.width() / 10.0f;
  const float row_h = static_cast<float>(bounds_.height()) / kRows;
  for (size_t r = 0; r < rows.size(); ++r) {
    float units = 0;
    for (const Def& d : rows[r]) {
      units += d.width;
    }
    float x = (10 - units) * unit / 2;  // center short rows
    const int y0 = bounds_.y() + static_cast<int>(r * row_h);
    const int y1 = bounds_.y() + static_cast<int>((r + 1) * row_h);
    for (const Def& d : rows[r]) {
      const int x0 = static_cast<int>(x);
      x += d.width * unit;
      keys_.push_back({d.label, d.text, d.width, d.action,
                       gfx::Rect(x0, y0, static_cast<int>(x) - x0, y1 - y0)});
    }
  }
}

std::string FbdevKeyboard::LabelFor(const Key& key) const {
  if (key.action == Action::kText && shift_ && !symbols_) {
    std::string upper = key.label;
    std::transform(upper.begin(), upper.end(), upper.begin(), ::toupper);
    return upper;
  }
  if (key.action == Action::kShift && shift_) {
    return "SHIFT";
  }
  return key.label;
}

void FbdevKeyboard::DrawKey(SkCanvas* canvas, const Key& key, bool pressed) {
  const gfx::Rect local = key.rect - bounds_.OffsetFromOrigin();
  SkPaint paint;
  paint.setAntiAlias(true);
  paint.setColor(kBackground);
  canvas->drawRect(SkRect::MakeXYWH(local.x(), local.y(), local.width(),
                                    local.height()),
                   paint);

  const float pad = std::max(3.0f, local.height() * 0.05f);
  SkRect face = SkRect::MakeXYWH(local.x() + pad, local.y() + pad,
                                 local.width() - 2 * pad,
                                 local.height() - 2 * pad);
  const bool special = key.action != Action::kText &&
                       key.action != Action::kSpace;
  const bool active = key.action == Action::kShift && shift_;
  paint.setColor(pressed || active ? kInk : (special ? kSpecialFace : kKeyFace));
  canvas->drawRoundRect(face, pad * 2, pad * 2, paint);
  paint.setColor(kInk);
  paint.setStyle(SkPaint::kStroke_Style);
  paint.setStrokeWidth(2);
  canvas->drawRoundRect(face, pad * 2, pad * 2, paint);

  const std::string label = LabelFor(key);
  if (label.empty()) {
    return;
  }
  const bool word = label.size() > 1;
  SkFont font(UiTypeface(), local.height() * (word ? 0.28f : 0.42f));
  font.setEdging(SkFont::Edging::kAntiAlias);
  SkRect text_bounds;
  const float w = font.measureText(label.data(), label.size(),
                                   SkTextEncoding::kUTF8, &text_bounds);
  paint.setStyle(SkPaint::kFill_Style);
  paint.setColor(pressed || active ? SK_ColorWHITE : kInk);
  canvas->drawSimpleText(
      label.data(), label.size(), SkTextEncoding::kUTF8,
      face.centerX() - w / 2,
      face.centerY() - (text_bounds.top() + text_bounds.bottom()) / 2, font,
      paint);
}

void FbdevKeyboard::Draw() {
  SkCanvas canvas(bitmap_);
  canvas.clear(kBackground);
  for (const Key& key : keys_) {
    DrawKey(&canvas, key, false);
  }
  SkPixmap pixmap;
  if (bitmap_.peekPixels(&pixmap)) {
    FramebufferPaint(pixmap, gfx::Rect(bounds_.size()), bounds_.origin());
    FramebufferRefresh(bounds_, RefreshMode::kAuto);
  }
}

void FbdevKeyboard::PaintKey(int index, bool pressed) {
  if (index < 0 || index >= static_cast<int>(keys_.size())) {
    return;
  }
  const Key& key = keys_[index];
  SkCanvas canvas(bitmap_);
  DrawKey(&canvas, key, pressed);
  SkPixmap pixmap;
  if (bitmap_.peekPixels(&pixmap)) {
    FramebufferPaint(pixmap, key.rect - bounds_.OffsetFromOrigin(),
                     key.rect.origin());
    FramebufferRefresh(key.rect, RefreshMode::kFast);
  }
}

int FbdevKeyboard::KeyAt(const gfx::Point& p) const {
  for (size_t i = 0; i < keys_.size(); ++i) {
    if (keys_[i].rect.Contains(p)) {
      return static_cast<int>(i);
    }
  }
  return -1;
}

bool FbdevKeyboard::HandleEvent(EventType type,
                                const gfx::PointF& screen_point) {
  if (!visible_) {
    return false;
  }
  const gfx::Point p = gfx::ToFlooredPoint(screen_point);
  const bool inside = bounds_.Contains(p);
  if (!inside && pressed_ < 0) {
    return false;
  }
  switch (type) {
    case EventType::kTouchPressed:
    case EventType::kMousePressed:
      pressed_ = KeyAt(p);
      PaintKey(pressed_, true);
      break;
    case EventType::kTouchReleased:
    case EventType::kMouseReleased:
      if (pressed_ >= 0) {
        const int index = pressed_;
        pressed_ = -1;
        const Key key = keys_[index];
        PaintKey(index, false);
        Activate(key);
      }
      break;
    case EventType::kTouchCancelled:
      if (pressed_ >= 0) {
        PaintKey(pressed_, false);
        pressed_ = -1;
      }
      break;
    default:
      break;
  }
  return true;
}

void FbdevKeyboard::Activate(const Key& key) {
  auto send = [this](KeyboardCode code, DomCode dom_code, DomKey dom_key) {
    if (!send_key_) {
      return;
    }
    KeyEvent press(EventType::kKeyPressed, code, dom_code, EF_NONE, dom_key,
                   EventTimeForNow());
    send_key_.Run(&press);
    KeyEvent release(EventType::kKeyReleased, code, dom_code, EF_NONE,
                     dom_key, EventTimeForNow());
    send_key_.Run(&release);
  };
  TextInputClient* client =
      input_method_ ? input_method_->GetTextInputClient() : nullptr;

  switch (key.action) {
    case Action::kText:
    case Action::kSpace: {
      std::string text = key.text;
      if (shift_ && !symbols_) {
        std::transform(text.begin(), text.end(), text.begin(), ::toupper);
      }
      if (client) {
        client->InsertText(
            base::UTF8ToUTF16(text),
            TextInputClient::InsertTextCursorBehavior::kMoveCursorAfterText);
      }
      if (shift_) {
        shift_ = false;
        Draw();
      }
      break;
    }
    case Action::kBackspace:
      send(VKEY_BACK, DomCode::BACKSPACE, DomKey::BACKSPACE);
      break;
    case Action::kEnter:
      send(VKEY_RETURN, DomCode::ENTER, DomKey::ENTER);
      break;
    case Action::kShift:
      shift_ = !shift_;
      Draw();
      break;
    case Action::kSymbols:
    case Action::kLetters:
      symbols_ = key.action == Action::kSymbols;
      shift_ = false;
      Layout();
      Draw();
      break;
    case Action::kHide:
      Close();
      break;
  }
}

InputMethodFbdev::InputMethodFbdev(ImeKeyEventDispatcher* dispatcher)
    : InputMethodMinimal(dispatcher) {}

InputMethodFbdev::~InputMethodFbdev() {
  FbdevKeyboard::Get()->InputMethodDestroyed(this);
}

void InputMethodFbdev::OnFocus() {
  InputMethodMinimal::OnFocus();
  UpdateKeyboard();
}

void InputMethodFbdev::OnBlur() {
  InputMethodMinimal::OnBlur();
  FbdevKeyboard::Get()->Hide(this);
}

void InputMethodFbdev::OnTextInputTypeChanged(TextInputClient* client) {
  InputMethodMinimal::OnTextInputTypeChanged(client);
  UpdateKeyboard();
}

void InputMethodFbdev::SetVirtualKeyboardVisibilityIfEnabled(
    bool should_show) {
  InputMethodMinimal::SetVirtualKeyboardVisibilityIfEnabled(should_show);
  // Tapping an already focused field asks for the keyboard again.
  if (should_show && GetTextInputType() != TEXT_INPUT_TYPE_NONE) {
    FbdevKeyboard::Get()->Show(this);
  } else if (!should_show) {
    FbdevKeyboard::Get()->Hide(this);
  }
}

void InputMethodFbdev::OnDidChangeFocusedClient(TextInputClient* focused_before,
                                                TextInputClient* focused) {
  InputMethodMinimal::OnDidChangeFocusedClient(focused_before, focused);
  UpdateKeyboard();
}

void InputMethodFbdev::UpdateKeyboard() {
  if (GetTextInputType() != TEXT_INPUT_TYPE_NONE) {
    FbdevKeyboard::Get()->Show(this);
  } else {
    FbdevKeyboard::Get()->Hide(this);
  }
}

}  // namespace ui
