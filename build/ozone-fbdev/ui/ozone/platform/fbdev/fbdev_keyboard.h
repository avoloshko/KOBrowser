// Copyright 2026 The KOBrowser Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef UI_OZONE_PLATFORM_FBDEV_FBDEV_KEYBOARD_H_
#define UI_OZONE_PLATFORM_FBDEV_FBDEV_KEYBOARD_H_

#include <string>
#include <vector>

#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/no_destructor.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "ui/base/ime/input_method_minimal.h"
#include "ui/events/event.h"
#include "ui/gfx/geometry/point.h"
#include "ui/gfx/geometry/rect.h"

class SkCanvas;

namespace ui {

class InputMethodFbdev;

// On-screen keyboard drawn by the platform itself at the bottom of the
// framebuffer. Shown while a text field has focus (in a page or in browser
// UI); typed text goes straight to the focused TextInputClient. UI thread.
class FbdevKeyboard {
 public:
  // |reserve| is called with the keyboard height when it opens and 0 when it
  // closes, so the platform can shrink the browser window above it.
  // |send_key| delivers a synthesized key event to the focused window.
  using ReserveCallback = base::RepeatingCallback<void(int height)>;
  using SendKeyCallback = base::RepeatingCallback<void(KeyEvent* event)>;

  static FbdevKeyboard* Get();

  void SetCallbacks(ReserveCallback reserve, SendKeyCallback send_key);

  // Called by the input methods.
  void Show(InputMethodFbdev* input_method);
  void Hide(InputMethodFbdev* input_method);
  void InputMethodDestroyed(InputMethodFbdev* input_method);

  bool visible() const { return visible_; }

  // Bar button: close if open, else open for the last focused text field.
  void Toggle();

  // A touch or mouse event at |screen_point|. Returns true if the keyboard
  // took it (it lies on the keyboard).
  bool HandleEvent(EventType type, const gfx::PointF& screen_point);

 private:
  friend class base::NoDestructor<FbdevKeyboard>;

  enum class Action {
    kText,
    kShift,
    kBackspace,
    kEnter,
    kSpace,
    kSymbols,
    kLetters,
    kHide,
  };
  struct Key {
    std::string label;
    std::string text;
    float width;  // in key units; a row is 10 units wide
    Action action;
    gfx::Rect rect;  // on screen, filled in by Layout()
  };

  FbdevKeyboard();
  ~FbdevKeyboard();

  void Open();
  void Close();
  void Layout();
  void Draw();
  void DrawKey(SkCanvas* canvas, const Key& key, bool pressed);
  void PaintKey(int index, bool pressed);
  void Activate(const Key& key);
  int KeyAt(const gfx::Point& p) const;
  std::string LabelFor(const Key& key) const;

  raw_ptr<InputMethodFbdev> input_method_ = nullptr;
  ReserveCallback reserve_;
  SendKeyCallback send_key_;
  bool visible_ = false;
  bool symbols_ = false;
  bool shift_ = false;
  int pressed_ = -1;
  gfx::Rect bounds_;  // keyboard area on screen
  std::vector<Key> keys_;
  SkBitmap bitmap_;  // the keyboard, keyboard-local coordinates
};

// The platform's input method: InputMethodMinimal plus showing and hiding
// the on-screen keyboard as text fields gain and lose focus.
class InputMethodFbdev : public InputMethodMinimal {
 public:
  explicit InputMethodFbdev(ImeKeyEventDispatcher* dispatcher);
  InputMethodFbdev(const InputMethodFbdev&) = delete;
  InputMethodFbdev& operator=(const InputMethodFbdev&) = delete;
  ~InputMethodFbdev() override;

  // InputMethod:
  void OnFocus() override;
  void OnBlur() override;
  void OnTextInputTypeChanged(TextInputClient* client) override;
  void SetVirtualKeyboardVisibilityIfEnabled(bool should_show) override;

 protected:
  // InputMethodBase:
  void OnDidChangeFocusedClient(TextInputClient* focused_before,
                                TextInputClient* focused) override;

 private:
  void UpdateKeyboard();
};

}  // namespace ui

#endif  // UI_OZONE_PLATFORM_FBDEV_FBDEV_KEYBOARD_H_
