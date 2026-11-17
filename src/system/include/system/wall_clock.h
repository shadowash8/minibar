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
#ifndef MINIBAR_WALL_CLOCK_H_
#define MINIBAR_WALL_CLOCK_H_

#include <stdbool.h>
#include <stdint.h>
#include <time.h>

/// @file
/// @brief Helpers for showing the wall clock time without polling it.
///
/// To show the time, format it, and ask the main loop for a wake-up at the next time that the
/// formatted time changes (see wall_clock_ms_until_next() and base/wake.h). The wake-ups of the
/// main loop follow the monotonic clock, so the wall clock must also be watched for jumps (see
/// wall_clock_watch()).

/// @brief Start watching the wall clock for jumps.
///
/// The wall clock jumps when the time is set (manually or by a time synchronization service), and
/// when the system resumes after having been suspended. The watch is an event source of the main
/// loop (see base/fd_watch.h), so the main loop wakes up when the clock jumps, and
/// wall_clock_generation() then returns a new value.
///
/// The watch is shared and reference counted: every call must be matched by a call to
/// wall_clock_unwatch().
void wall_clock_watch(void);

/// @brief Stop watching the wall clock for jumps.
void wall_clock_unwatch(void);

/// @brief Get the wall clock generation.
/// @returns a number that changes every time that the wall clock jumps (while it is watched).
uint32_t wall_clock_generation(void);

/// @brief Get the time until the wall clock reaches the next second or minute.
/// @param now The current wall clock time (CLOCK_REALTIME).
/// @param minute true for the time until the next minute, false for the next second.
/// @returns the time in milliseconds, rounded up (always at least 1).
uint32_t wall_clock_ms_until_next(const struct timespec* now, bool minute);

/// @brief Check if a time format shows seconds.
/// @param format A strftime() format string.
/// @returns true if the formatted time changes every second, false if it changes at most every
/// minute.
bool wall_clock_format_has_seconds(const char* format);

#endif  // MINIBAR_WALL_CLOCK_H_
