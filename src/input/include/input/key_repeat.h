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

#ifndef MINIBAR_KEY_REPEAT_H_
#define MINIBAR_KEY_REPEAT_H_

#include <stdbool.h>
#include <stdint.h>

struct key_repeat_s;
typedef struct key_repeat_s key_repeat_t;

/// @brief Create a key repeat timer.
///
/// The timer is backed by a file descriptor that becomes readable whenever a repeat is due (see
/// key_repeat_get_fd()). Until key_repeat_set_info() is called, a default rate and delay is used.
/// @returns A new key repeat object, or NULL on failure.
key_repeat_t* key_repeat_create(void);

/// @brief Destroy a key repeat timer.
/// @param self The key repeat object (may be NULL).
void key_repeat_destroy(key_repeat_t* self);

/// @brief Get the timer file descriptor, to be polled for POLLIN.
/// @param self The key repeat object.
/// @returns The file descriptor, or -1 if @p self is NULL.
int key_repeat_get_fd(const key_repeat_t* self);

/// @brief Set the repeat rate and delay (e.g. from wl_keyboard.repeat_info).
///
/// Any pending repeat is cancelled.
/// @param self The key repeat object.
/// @param rate The repeat rate in characters per second. A value <= 0 disables repeats.
/// @param delay The delay in milliseconds before the first repeat.
void key_repeat_set_info(key_repeat_t* self, int32_t rate, int32_t delay);

/// @brief Start repeating a key.
///
/// Replaces any currently repeating key. Does nothing if repeats are disabled.
/// @param self The key repeat object.
/// @param keycode The key code to repeat.
void key_repeat_start(key_repeat_t* self, uint32_t keycode);

/// @brief Cancel any pending repeat.
/// @param self The key repeat object (may be NULL).
void key_repeat_stop(key_repeat_t* self);

/// @brief Notify that a key was released.
///
/// Cancels the pending repeat if @p keycode is the currently repeating key.
/// @param self The key repeat object.
/// @param keycode The released key code.
void key_repeat_release(key_repeat_t* self, uint32_t keycode);

/// @brief Handle a readable timer file descriptor.
///
/// Consumes all pending timer expirations. Several expirations are coalesced into a single repeat.
/// @param self The key repeat object.
/// @param[out] keycode The key code to repeat.
/// @returns true if a repeat is due for @p keycode.
bool key_repeat_dispatch(key_repeat_t* self, uint32_t* keycode);

#endif  // MINIBAR_KEY_REPEAT_H_
