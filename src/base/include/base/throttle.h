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

#ifndef MINIBAR_THROTTLE_H_
#define MINIBAR_THROTTLE_H_

#include <stdbool.h>
#include <stdint.h>

/// @brief A minimum-interval throttle for periodic work (polling, refreshes, retries).
///
/// A zero-initialized throttle is due immediately. All times are monotonic milliseconds, as
/// returned by time_now_ms() (see base/time_utils.h).
typedef struct {
  uint64_t next_ms;      ///< Earliest time at which the throttle is due (0 = due now).
  uint32_t interval_ms;  ///< Minimum time between two due events.
} throttle_t;

/// @brief Initialize a throttle.
///
/// The throttle is due on the first call to throttle_ready().
/// @param self The throttle.
/// @param interval_ms The minimum time between two due events, in milliseconds.
static inline void throttle_init(throttle_t* self, uint32_t interval_ms) {
  self->next_ms = 0;
  self->interval_ms = interval_ms;
}

/// @brief Check whether the throttle is due, and re-arm it if so.
///
/// The next due time is @p now_ms + interval, so a late call does not cause a burst of catch-up
/// events.
/// @param self The throttle.
/// @param now_ms The current time in milliseconds.
/// @returns true if at least the interval has passed since the last due event (or if the throttle
/// has never been due).
static inline bool throttle_ready(throttle_t* self, uint64_t now_ms) {
  if (now_ms < self->next_ms) {
    return false;
  }
  self->next_ms = now_ms + self->interval_ms;
  return true;
}

/// @brief Make the throttle due on the next call to throttle_ready().
/// @param self The throttle.
static inline void throttle_force(throttle_t* self) {
  self->next_ms = 0;
}

/// @brief Re-arm the throttle so that it is not due until @p now_ms + interval.
///
/// Use this when the throttled work was done out of band (e.g. triggered by user input) to defer
/// the next periodic run.
/// @param self The throttle.
/// @param now_ms The current time in milliseconds.
static inline void throttle_restart(throttle_t* self, uint64_t now_ms) {
  self->next_ms = now_ms + self->interval_ms;
}

#endif  // MINIBAR_THROTTLE_H_
