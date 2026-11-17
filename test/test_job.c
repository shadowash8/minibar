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

#include <base/job.h>

#include <minitest.h>
#include <poll.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <threads.h>
#include <unistd.h>

#include <base/fd_watch.h>

#define MAX_JOBS 8

// What happened, in order (job tags).
static int s_work_order[MAX_JOBS];
static atomic_int s_num_work;
static int s_done_order[MAX_JOBS];
static int s_num_done;

typedef struct {
  int tag;
  int gate_fd;     // If >= 0, the work blocks until this pipe is readable.
  int started_fd;  // If >= 0, the work writes to this pipe when it starts.
  thrd_t main_thread;
  bool work_on_main_thread;
  bool done_on_main_thread;
  bool work_called;
  int done_calls;
  bool cancelled;
  job_id_t cancel_in_done;  // A job to cancel from the completion function (0 = none).
  bool shutdown_in_done;
} test_job_t;

static test_job_t make_job(int tag) {
  return (test_job_t){
      .tag = tag,
      .gate_fd = -1,
      .started_fd = -1,
      .main_thread = thrd_current(),
  };
}

static void work(void* data) {
  test_job_t* job = (test_job_t*)data;
  job->work_called = true;
  job->work_on_main_thread = thrd_equal(thrd_current(), job->main_thread) != 0;
  s_work_order[atomic_fetch_add(&s_num_work, 1)] = job->tag;

  char c = 0;
  if (job->started_fd >= 0) {
    (void)!write(job->started_fd, &c, 1);
  }
  if (job->gate_fd >= 0) {
    (void)!read(job->gate_fd, &c, 1);
  }
}

static void done(void* data, bool cancelled) {
  test_job_t* job = (test_job_t*)data;
  ++job->done_calls;
  job->cancelled = cancelled;
  job->done_on_main_thread = thrd_equal(thrd_current(), job->main_thread) != 0;
  s_done_order[s_num_done++] = job->tag;

  if (job->cancel_in_done != 0) {
    job_cancel(job->cancel_in_done);
  }
  if (job->shutdown_in_done) {
    job_shutdown();
  }
}

static void reset(void) {
  atomic_store(&s_num_work, 0);
  s_num_done = 0;
}

// Run the main loop (as the application does) until a number of jobs have been completed.
static bool run_until_done(int num_done) {
  for (int k = 0; k < 100 && s_num_done < num_done; ++k) {
    struct pollfd fds[FD_WATCH_MAX];
    const int count = fd_watch_fill(fds, FD_WATCH_MAX);
    (void)poll(fds, (nfds_t)count, 100);
    fd_watch_dispatch(fds, count);
  }
  return s_num_done >= num_done;
}

static void wait_for(int fd) {
  char c = 0;
  (void)!read(fd, &c, 1);
}

static void release(int fd) {
  (void)!write(fd, "x", 1);
}

TEST_MAIN("job") {
  TEST_CASE("invalid jobs are rejected") {
    test_job_t a = make_job(1);
    CHECK_EQ_UINT(job_submit(NULL, done, &a), 0);
    CHECK_EQ_UINT(job_submit(work, NULL, &a), 0);
    CHECK_EQ_INT(a.done_calls, 0);

    // Nothing to cancel or shut down yet.
    job_cancel(0);
    job_cancel(1234);
    job_shutdown();
  }

  TEST_CASE("the work runs on the worker thread and the completion on the main thread") {
    reset();
    test_job_t a = make_job(1);
    CHECK(job_submit(work, done, &a) != 0);
    CHECK_EQ_INT(a.done_calls, 0);

    CHECK_EQ_BOOL(run_until_done(1), true);
    CHECK_EQ_BOOL(a.work_called, true);
    CHECK_EQ_BOOL(a.work_on_main_thread, false);
    CHECK_EQ_INT(a.done_calls, 1);
    CHECK_EQ_BOOL(a.done_on_main_thread, true);
    CHECK_EQ_BOOL(a.cancelled, false);

    // The completion is only called once.
    CHECK_EQ_BOOL(run_until_done(2), false);
    CHECK_EQ_INT(a.done_calls, 1);
  }

  TEST_CASE("jobs are run and completed in the order that they were submitted") {
    reset();
    test_job_t jobs[4];
    job_id_t ids[4];
    for (int i = 0; i < 4; ++i) {
      jobs[i] = make_job(10 + i);
      ids[i] = job_submit(work, done, &jobs[i]);
      CHECK(ids[i] != 0);
    }
    CHECK(ids[0] != ids[1]);

    CHECK_EQ_BOOL(run_until_done(4), true);
    for (int i = 0; i < 4; ++i) {
      CHECK_EQ_INT(s_work_order[i], 10 + i);
      CHECK_EQ_INT(s_done_order[i], 10 + i);
      CHECK_EQ_BOOL(jobs[i].cancelled, false);
    }
  }

  TEST_CASE("a job that is cancelled before it starts is not run") {
    reset();
    int gate[2];
    int started[2];
    CHECK_EQ_INT(pipe(gate), 0);
    CHECK_EQ_INT(pipe(started), 0);

    // The first job keeps the worker busy while the second job is cancelled.
    test_job_t a = make_job(1);
    a.gate_fd = gate[0];
    a.started_fd = started[1];
    test_job_t b = make_job(2);
    test_job_t c = make_job(3);
    CHECK(job_submit(work, done, &a) != 0);
    const job_id_t b_id = job_submit(work, done, &b);
    CHECK(job_submit(work, done, &c) != 0);
    wait_for(started[0]);
    job_cancel(b_id);
    release(gate[1]);

    CHECK_EQ_BOOL(run_until_done(3), true);
    CHECK_EQ_BOOL(a.cancelled, false);
    CHECK_EQ_BOOL(b.work_called, false);
    CHECK_EQ_INT(b.done_calls, 1);
    CHECK_EQ_BOOL(b.cancelled, true);
    CHECK_EQ_BOOL(c.work_called, true);
    CHECK_EQ_BOOL(c.cancelled, false);

    // The completions are still called in order.
    CHECK_EQ_INT(s_done_order[0], 1);
    CHECK_EQ_INT(s_done_order[1], 2);
    CHECK_EQ_INT(s_done_order[2], 3);

    // Cancelling a completed job does nothing.
    job_cancel(b_id);

    close(gate[0]);
    close(gate[1]);
    close(started[0]);
    close(started[1]);
  }

  TEST_CASE("a job that is cancelled while it runs is completed as cancelled") {
    reset();
    int gate[2];
    int started[2];
    CHECK_EQ_INT(pipe(gate), 0);
    CHECK_EQ_INT(pipe(started), 0);

    test_job_t a = make_job(1);
    a.gate_fd = gate[0];
    a.started_fd = started[1];
    const job_id_t a_id = job_submit(work, done, &a);
    wait_for(started[0]);
    job_cancel(a_id);
    release(gate[1]);

    CHECK_EQ_BOOL(run_until_done(1), true);
    CHECK_EQ_BOOL(a.work_called, true);
    CHECK_EQ_INT(a.done_calls, 1);
    CHECK_EQ_BOOL(a.cancelled, true);

    close(gate[0]);
    close(gate[1]);
    close(started[0]);
    close(started[1]);
  }

  TEST_CASE("a completion function can cancel a later job") {
    reset();
    test_job_t a = make_job(1);
    test_job_t b = make_job(2);
    CHECK(job_submit(work, done, &a) != 0);
    a.cancel_in_done = job_submit(work, done, &b);

    // Whether or not the work of the second job has run by now, its result is not delivered.
    CHECK_EQ_BOOL(run_until_done(2), true);
    CHECK_EQ_BOOL(a.cancelled, false);
    CHECK_EQ_INT(b.done_calls, 1);
    CHECK_EQ_BOOL(b.cancelled, true);
  }

  TEST_CASE("shutdown completes all remaining jobs as cancelled") {
    reset();
    int gate[2];
    int started[2];
    CHECK_EQ_INT(pipe(gate), 0);
    CHECK_EQ_INT(pipe(started), 0);

    test_job_t a = make_job(1);
    a.gate_fd = gate[0];
    a.started_fd = started[1];
    test_job_t b = make_job(2);
    test_job_t c = make_job(3);
    CHECK(job_submit(work, done, &a) != 0);
    CHECK(job_submit(work, done, &b) != 0);
    CHECK(job_submit(work, done, &c) != 0);
    wait_for(started[0]);

    // Let the running job finish, so that the shutdown does not wait forever for it.
    release(gate[1]);
    job_shutdown();

    CHECK_EQ_INT(s_num_done, 3);
    CHECK_EQ_INT(a.done_calls, 1);
    CHECK_EQ_INT(b.done_calls, 1);
    CHECK_EQ_INT(c.done_calls, 1);
    CHECK_EQ_BOOL(a.cancelled, true);
    CHECK_EQ_BOOL(b.cancelled, true);
    CHECK_EQ_BOOL(c.cancelled, true);

    // The event source of the worker is gone.
    struct pollfd fds[FD_WATCH_MAX];
    CHECK_EQ_INT(fd_watch_fill(fds, FD_WATCH_MAX), 0);

    close(gate[0]);
    close(gate[1]);
    close(started[0]);
    close(started[1]);
  }

  TEST_CASE("jobs can be submitted again after a shutdown") {
    reset();
    test_job_t a = make_job(1);
    CHECK(job_submit(work, done, &a) != 0);
    CHECK_EQ_BOOL(run_until_done(1), true);
    CHECK_EQ_BOOL(a.work_called, true);
    CHECK_EQ_BOOL(a.cancelled, false);
  }

  TEST_CASE("a completion function can shut down") {
    reset();
    test_job_t a = make_job(1);
    test_job_t b = make_job(2);
    a.shutdown_in_done = true;
    CHECK(job_submit(work, done, &a) != 0);
    CHECK(job_submit(work, done, &b) != 0);

    CHECK_EQ_BOOL(run_until_done(2), true);
    CHECK_EQ_BOOL(a.cancelled, false);
    CHECK_EQ_INT(b.done_calls, 1);
    CHECK_EQ_BOOL(b.cancelled, true);

    job_shutdown();
  }
}
