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

#ifndef MINIBAR_INPUT_H_
#define MINIBAR_INPUT_H_

#include <stdbool.h>
#include <stdint.h>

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
typedef struct {
  enum key_t key;  ///< The special key, or KEY_CODE_NONE.
  char text[32];   ///< UTF-8 text produced by the key, or an empty string.
  bool ctrl;       ///< Ctrl is active.
  bool alt;        ///< Alt is active.
  bool shift;      ///< Shift is active.
  bool super;      ///< Super/Logo is active.
} key_event_t;

struct input_s;
typedef struct input_s input_t;

/// @brief Create an input translator.
/// @returns A new input object, or NULL on failure.
input_t* input_create(void);

/// @brief Destroy an input translator.
/// @param self The input object.
void input_destroy(input_t* self);

/// @brief Install a new XKB keymap from a compositor-provided file descriptor.
///
/// Takes ownership of @p fd and closes it. The fd is expected to contain an XKB v1 keymap.
/// @param self The input object.
/// @param fd The keymap file descriptor.
/// @param size The size of the keymap in bytes.
void input_handle_keymap(input_t* self, int fd, uint32_t size);

/// @brief Update the active modifier state.
/// @param self The input object.
/// @param depressed Depressed modifier mask.
/// @param latched Latched modifier mask.
/// @param locked Locked modifier mask.
/// @param group The active keyboard layout group.
void input_handle_modifiers(input_t* self,
                            uint32_t depressed,
                            uint32_t latched,
                            uint32_t locked,
                            uint32_t group);

/// @brief Translate a Wayland keyboard key code into a key event.
/// @param self The input object.
/// @param keycode The Wayland evdev key code.
/// @param[out] out The translated event. Initialized even when translation fails.
/// @returns true if the key is a recognized special key or produces text.
bool input_translate_key(input_t* self, uint32_t keycode, key_event_t* out);

/// @brief Check whether a key should auto-repeat when held, according to the keymap.
///
/// Modifier keys, for instance, typically do not repeat. Without a keymap, all keys are reported
/// as repeating.
/// @param self The input object.
/// @param keycode The Wayland evdev key code.
/// @returns true if the key repeats.
bool input_key_repeats(input_t* self, uint32_t keycode);

#endif  // MINIBAR_INPUT_H_
