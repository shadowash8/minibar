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

#ifndef MINIBAR_PERFORMANCE_PROFILE_H_
#define MINIBAR_PERFORMANCE_PROFILE_H_

#include <stdbool.h>
#include <stdint.h>

/// @brief The CPU performance profile levels that minibar can control.
typedef enum {
  PERFORMANCE_PROFILE_UNKNOWN = 0,  ///< No known profile (e.g. before the state is known).
  PERFORMANCE_PROFILE_PERFORMANCE,  ///< Highest performance.
  PERFORMANCE_PROFILE_BALANCED,     ///< A balance between performance and power use.
  PERFORMANCE_PROFILE_POWER_SAVER,  ///< Lowest power use.
  PERFORMANCE_PROFILE_COUNT,        ///< Number of profile levels (including UNKNOWN).
} performance_profile_level_t;

/// @brief The state of the system performance profile.
typedef struct {
  bool available;  ///< True if a performance profile daemon and its interface are available.
  performance_profile_level_t active;  ///< The active profile (UNKNOWN if unavailable).
  /// Which profile levels that the daemon reports as supported.
  bool supported[PERFORMANCE_PROFILE_COUNT];
} performance_profile_state_t;

typedef struct performance_profile_s performance_profile_t;

/// @brief Create a performance profile controller.
///
/// The controller tracks the system performance profile through the backend. It connects to the
/// backend asynchronously: the state becomes available through performance_profile_update() /
/// performance_profile_get_state() once the backend has reported it.
///
/// All controllers share a single backend connection, so it is cheap to create several of them. If
/// minibar was built without a performance profile backend, the state never reports an available
/// profile.
///
/// @returns a performance profile controller instance, or NULL on failure.
performance_profile_t* performance_profile_create(void);

/// @brief Destroy a performance profile controller.
/// @param self The performance profile controller instance (may be NULL).
void performance_profile_destroy(performance_profile_t* self);

/// @brief Handle what is driven by time.
///
/// Non-blocking and cheap: call it whenever the main loop has been woken up. The backend tracks the
/// daemon through D-Bus signals on a connection that is registered as an event source of the main
/// loop (see base/fd_watch.h), so a state change shows up right away and the daemon is never
/// polled. This function handles timed work (reconnection and requests that are never answered),
/// and requests a wake-up of the main loop for the next time that it needs to be called (see
/// base/wake.h).
/// @param self The performance profile controller instance.
/// @param now_ms The current monotonic time in milliseconds (see time_now_ms()).
void performance_profile_update(performance_profile_t* self, uint64_t now_ms);

/// @brief Get the most recently known performance profile state.
///
/// Returns the cached state (see performance_profile_update()) and never talks to the backend.
/// @param self The performance profile controller instance.
/// @returns the current state. The pointer is valid until the controller is destroyed, and the
/// contents may change in the next call to performance_profile_update().
const performance_profile_state_t* performance_profile_get_state(const performance_profile_t* self);

/// @brief Set the active performance profile.
///
/// The request is issued asynchronously. The cached state is updated optimistically right away and
/// later confirmed (or corrected) by the backend.
/// @param self The performance profile controller instance.
/// @param level The profile level to activate.
/// @returns true if the request was issued (false e.g. if the profile is not supported).
bool performance_profile_set_active(performance_profile_t* self, performance_profile_level_t level);

#endif  // MINIBAR_PERFORMANCE_PROFILE_H_
