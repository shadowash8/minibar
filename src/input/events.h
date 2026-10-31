//-------------------------------------------------------------------------------------------------
// Copyright (c) 2026 Marcus Geelnard
//
// Permission is hereby granted, free of charge, to any person obtaining a copy of this software and
// associated documentation files (the "Software"), to deal in the Software without restriction,
// including without limitation the rights to use, copy, modify, merge, publish, distribute,
// sublicense, and/or sell copies of the Software, and to permit persons to whom the Software is
// furnished to do so, subject to the following conditions:
//
// The above copyright notice and this permission notice shall be included in all copies or
// substantial portions of the Software.
//
// THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT
// NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND
// NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM,
// DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
// OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
//-------------------------------------------------------------------------------------------------

#ifndef MINIBAR_EVENTS_H_
#define MINIBAR_EVENTS_H_

#include <stdbool.h>

/// @brief Logical key codes.
enum key_t {
  KEY_CODE_NONE = 0,  ///< No special key (only text was produced).
  KEY_CODE_UP,
  KEY_CODE_DOWN,
  KEY_CODE_ENTER,
  KEY_CODE_ESCAPE,
  KEY_CODE_LEFT,
  KEY_CODE_RIGHT,
  KEY_CODE_BACKSPACE,
  KEY_CODE_DELETE,
  KEY_CODE_HOME,
  KEY_CODE_END,
};

/// @brief A translated keyboard event.
typedef struct key_event_s {
  enum key_t key;  ///< The special key, or KEY_CODE_NONE.
  char text[32];   ///< UTF-8 text produced by the key, or an empty string.
  bool ctrl;       ///< Ctrl is active.
  bool alt;        ///< Alt is active.
  bool shift;      ///< Shift is active.
  bool super;      ///< Super/Logo is active.
} key_event_t;

/// @brief A mouse button identifier.
enum mouse_button_t {
  MOUSE_BTN_LEFT = 0,
  MOUSE_BTN_RIGHT = 1,
  MOUSE_BTN_MIDDLE = 2,
  MOUSE_BTN_OTHER = 3,
};

#endif  // MINIBAR_EVENTS_H_
