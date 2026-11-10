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

#ifndef MINIBAR_DEFERRED_H_
#define MINIBAR_DEFERRED_H_

#include <stdbool.h>

/// @brief Callback for deferred work.
/// @param data The data given to deferred_post().
typedef void (*deferred_fn_t)(void* data);

/// @brief Barrier callback, run after pending work has been detached from the queue.
///
/// It is called once per deferred_run(), before any of the detached callbacks run. Use it to let
/// pending work finish before deferred actions have external side effects (for example, to let the
/// compositor process UI changes before launching a program).
///
/// @param context The context given to deferred_run().
typedef void (*deferred_barrier_t)(void* context);

/// @brief Queue work to be run from the main loop.
///
/// The work is not run immediately. It runs on a later call to deferred_run(), after the barrier
/// callback has returned. Work queued while the barrier or a deferred callback runs is postponed
/// to the next call.
///
/// This function is not thread-safe; it must be called from the main loop thread.
///
/// @param fn The function to call (may not be NULL).
/// @param data Data passed to @p fn (may be NULL).
/// @returns true on success, or false on allocation failure.
bool deferred_post(deferred_fn_t fn, void* data);

/// @brief Check whether there is queued work.
/// @returns true if at least one deferred callback is waiting to run.
bool deferred_has_pending(void);

/// @brief Run all work that was queued before this call.
///
/// The current queue is detached first, then @p barrier is called (if not NULL), and finally the
/// detached callbacks are run in FIFO order. Work queued during the barrier or during a callback
/// is left for the next call.
///
/// @param barrier Called after the queue has been detached and before callbacks run (may be NULL).
/// @param context Context passed to @p barrier.
void deferred_run(deferred_barrier_t barrier, void* context);

#endif  // MINIBAR_DEFERRED_H_
