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
#ifndef MINIBAR_WAKE_H_
#define MINIBAR_WAKE_H_

#include <stdint.h>

/// @file
/// @brief Timed wake-ups of the main loop.
///
/// The main loop sleeps until there is an event (see base/fd_watch.h). Code that needs to run at a
/// certain time, without an event, asks for it with wake_at() whenever it is run: the main loop
/// then sleeps no longer than to the earliest requested time. The requests only apply to the next
/// sleep, so there is nothing to cancel, and a wake-up must be requested again as long as it is
/// needed.
///
/// None of these functions are thread-safe; they must be called from the main loop thread.

/// @brief Request that the main loop wakes up no later than at a certain time.
/// @param deadline_ms The monotonic time in milliseconds (see time_now_ms()). A time that has
/// passed means as soon as possible.
void wake_at(uint64_t deadline_ms);

/// @brief Get the timeout for the next sleep of the main loop, and forget all requests.
/// @param now_ms The current monotonic time in milliseconds (see time_now_ms()).
/// @returns the time until the earliest requested wake-up in milliseconds (0 if it has passed), or
/// -1 if no wake-up has been requested (i.e. a poll() timeout).
int wake_take_timeout_ms(uint64_t now_ms);

#endif  // MINIBAR_WAKE_H_
