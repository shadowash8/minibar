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

#ifndef MINIBAR_BATTERY_H_
#define MINIBAR_BATTERY_H_

#include <stdbool.h>
#include <stdint.h>

/// @brief The state of the system battery.
typedef struct {
  bool present;   ///< True if a battery is present.
  bool charging;  ///< True when the battery is charging or full (i.e. on external power).
  int percent;    ///< The charge level, 0-100 (only valid when present is true).
} battery_status_t;

typedef struct battery_s battery_t;

/// @brief Create a battery monitor.
///
/// The monitor tracks the first battery of the system. All monitors share a single instance, so it
/// is cheap to create several of them. On systems without battery support the status never reports
/// a present battery.
///
/// @returns a battery monitor instance, or NULL on failure.
battery_t* battery_create(void);

/// @brief Destroy a battery monitor.
/// @param self The battery monitor instance (may be NULL).
void battery_destroy(battery_t* self);

/// @brief Handle what is driven by time.
///
/// Non-blocking and cheap: call it whenever the main loop has been woken up. The status is
/// refreshed when the kernel reports a power supply event (on a socket that is registered as an
/// event source of the main loop, see base/fd_watch.h), e.g. when the external power is connected
/// or disconnected, and now and then as a fallback for changes that the kernel does not report.
/// This function handles the fallback refresh and requests a wake-up of the main loop for the next
/// time that it needs to be called (see base/wake.h).
/// @param self The battery monitor instance.
/// @param now_ms The current monotonic time in milliseconds (see time_now_ms()).
void battery_update(battery_t* self, uint64_t now_ms);

/// @brief Get the most recently known battery status.
///
/// Returns the cached status (see battery_update()) and never reads from the system.
/// @param self The battery monitor instance.
/// @returns the current status. The pointer is valid until the monitor is destroyed, and the
/// contents may change in the next call to battery_update().
const battery_status_t* battery_get_status(const battery_t* self);

#endif  // MINIBAR_BATTERY_H_
