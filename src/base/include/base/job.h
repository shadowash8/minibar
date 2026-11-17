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
#ifndef MINIBAR_JOB_H_
#define MINIBAR_JOB_H_

#include <stdbool.h>
#include <stdint.h>

/// @file
/// @brief Background jobs with completion on the main loop thread.
///
/// Use a job for work that would stall the main loop: work that is CPU-bound (e.g. decoding an
/// image) or that blocks in a call that can not be waited for with a file descriptor (e.g. reading
/// files or resolving a host name). Anything that waits for a file descriptor shall be an event
/// source instead (see base/fd_watch.h).
///
/// The jobs are run one at a time, in the order that they were submitted, by a single worker
/// thread that is started when the first job is submitted. A job that takes a long time delays the
/// jobs after it.
///
/// The data of a job is owned by the job from job_submit() until the completion function is
/// called: the work function is the only code that may touch the data while the job is running, so
/// no locking is needed as long as the data does not refer to anything that is shared with the
/// main loop thread.
///
/// Except for the work function, which runs on the worker thread, everything here is called from
/// the main loop thread.

/// @brief Identifies a submitted job (0 is never a valid job).
typedef uint32_t job_id_t;

/// @brief The work of a job. Runs on the worker thread.
/// @param data The data given to job_submit().
typedef void (*job_work_fn_t)(void* data);

/// @brief The completion of a job. Runs on the main loop thread.
///
/// Called exactly once for every submitted job, also when the job was cancelled. This is where the
/// result is used and the data is released.
/// @param data The data given to job_submit().
/// @param cancelled true if the job was cancelled (see job_cancel() and job_shutdown()). The work
/// function may or may not have run, and the result shall be discarded: the party that submitted
/// the job may no longer exist.
typedef void (*job_done_fn_t)(void* data, bool cancelled);

/// @brief Submit a job.
/// @param work The function that does the work (on the worker thread).
/// @param done The function that receives the result (on the main loop thread).
/// @param data Data passed to @p work and @p done (may be NULL).
/// @returns the job ID, or 0 if the job could not be submitted (@p done is then not called).
job_id_t job_submit(job_work_fn_t work, job_done_fn_t done, void* data);

/// @brief Cancel a job.
///
/// The work function is not called if it has not been started yet. If it is running it is not
/// interrupted. In both cases the completion function is called later, from the main loop, with
/// the cancelled flag set. Use this when the result is no longer wanted, e.g. before the party that
/// submitted the job is destroyed.
///
/// Does nothing if the job has already been completed (or if @p id is 0).
/// @param id The job ID.
void job_cancel(job_id_t id);

/// @brief Stop the worker thread and complete all remaining jobs as cancelled.
///
/// Waits for a job that is running to finish. The completion function is called, with the cancelled
/// flag set, for every job that has not been completed. Call this on exit, after the parties that
/// submit jobs have been destroyed.
void job_shutdown(void);

#endif  // MINIBAR_JOB_H_
