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

#ifndef MINIBAR_BRIGHTNESS_H_
#define MINIBAR_BRIGHTNESS_H_

#include <stdbool.h>
#include <stdint.h>

/// @brief The state of the system backlight.
typedef struct {
  bool available;     ///< True if the system has a backlight with a readable brightness attribute.
  bool controllable;  ///< True if the brightness can be changed (via logind or a writable sysfs
                      ///< attribute).
  int percent;        ///< The brightness level, 0-100 (only valid when available is true).
} brightness_state_t;

typedef struct brightness_s brightness_t;

/// @brief Create a brightness monitor.
///
/// The monitor tracks the first backlight device of the system (e.g. the display of a laptop). All
/// monitors share a single instance, so it is cheap to create several of them. On systems without
/// a backlight the state reports no available device until one appears.
///
/// @returns a brightness monitor instance, or NULL on failure.
brightness_t* brightness_create(void);

/// @brief Destroy a brightness monitor.
/// @param self The brightness monitor instance (may be NULL).
void brightness_destroy(brightness_t* self);

/// @brief Handle what is driven by time.
///
/// Non-blocking and cheap: call it whenever the main loop has been woken up. The state is refreshed
/// when the kernel reports a backlight event (on a socket that is registered as an event source of
/// the main loop, see base/fd_watch.h), e.g. when the brightness keys are used, and after a change
/// that was made with brightness_set_percent() has had time to take effect. Only if the kernel
/// events are unavailable, the state is refreshed periodically instead.
/// @param self The brightness monitor instance.
/// @param now_ms The current monotonic time in milliseconds (see time_now_ms()).
void brightness_update(brightness_t* self, uint64_t now_ms);

/// @brief Get the most recently known brightness state.
///
/// Returns the cached state (see brightness_update()) and never reads from the system.
/// @param self The brightness monitor instance.
/// @returns the current state. The pointer is valid until the monitor is destroyed, and the
/// contents may change in the next call to brightness_update().
const brightness_state_t* brightness_get_state(const brightness_t* self);

/// @brief Set the brightness of the backlight.
///
/// The request is sent to logind (see system/logind.h), which sets the brightness with the
/// privileges of the session. If logind can not be reached (e.g. without D-Bus), the sysfs
/// attribute of the backlight is written instead, which requires write access to it. The new value
/// is reported immediately, and is then replaced by the value that the system reports (so a
/// request that was rejected is undone). Check controllable in brightness_state_t before offering
/// this operation.
/// @param self The brightness monitor instance.
/// @param percent The new brightness level, 0-100 (clamped to the allowed range).
/// @returns true if the request was issued.
bool brightness_set_percent(brightness_t* self, int percent);

#endif  // MINIBAR_BRIGHTNESS_H_
