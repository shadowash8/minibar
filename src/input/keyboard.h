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

#ifndef MINIBAR_KEYBOARD_H_
#define MINIBAR_KEYBOARD_H_

#include <stdbool.h>
#include <stdint.h>

#include "input/events.h"

/// @brief The result of translating a keyboard key.
enum key_result_t {
  KEY_RESULT_NONE = 0,  ///< The key was not handled.
  KEY_RESULT_EVENT,     ///< A key event was produced.
  KEY_RESULT_CONSUMED,  ///< The key was consumed by a compose sequence.
};

struct keyboard_s;
typedef struct keyboard_s keyboard_t;

/// @brief Create an keyboard translator.
/// @returns A new keyboard object, or NULL on failure.
keyboard_t* keyboard_create(void);

/// @brief Destroy an keyboard translator.
/// @param self The keyboard object.
void keyboard_destroy(keyboard_t* self);

/// @brief Install a new XKB keymap from a compositor-provided file descriptor.
///
/// Takes ownership of @p fd and closes it. The fd is expected to contain an XKB v1 keymap.
/// @param self The keyboard object.
/// @param fd The keymap file descriptor.
/// @param size The size of the keymap in bytes.
void keyboard_install_keymap(keyboard_t* self, int fd, uint32_t size);

/// @brief Update the active modifier state.
/// @param self The keyboard object.
/// @param depressed Depressed modifier mask.
/// @param latched Latched modifier mask.
/// @param locked Locked modifier mask.
/// @param group The active keyboard layout group.
void keyboard_update_modifiers(keyboard_t* self,
                               uint32_t depressed,
                               uint32_t latched,
                               uint32_t locked,
                               uint32_t group);

/// @brief Translate a Wayland keyboard key code into a key event.
///
/// Dead keys and compose sequences are handled here. A key that is part of an incomplete compose
/// sequence is consumed and must not be dispatched.
/// @param self The keyboard object.
/// @param keycode The Wayland evdev key code.
/// @param[out] out The translated event. Initialized even when translation fails.
/// @returns The translation result.
enum key_result_t keyboard_translate_key(keyboard_t* self, uint32_t keycode, key_event_t* out);

/// @brief Cancel any pending compose sequence.
/// @param self The keyboard object.
void keyboard_reset_compose(keyboard_t* self);

/// @brief Check whether a key should auto-repeat when held, according to the keymap.
///
/// Modifier keys, for instance, typically do not repeat. Without a keymap, all keys are reported
/// as repeating.
/// @param self The keyboard object.
/// @param keycode The Wayland evdev key code.
/// @returns true if the key repeats.
bool keyboard_key_repeats(keyboard_t* self, uint32_t keycode);

#endif  // MINIBAR_KEYBOARD_H_
