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

#include <stdlib.h>
#include <sys/eventfd.h>
#include <threads.h>
#include <unistd.h>

#include <base/fd_watch.h>

#define LOG_MODULE "job"
#define LOG_ENABLE_DBG 0
#include <base/log.h>

typedef struct job_s {
  job_id_t id;
  job_work_fn_t work;
  job_done_fn_t done;
  void* data;
  bool cancelled;
  struct job_s* next;
} job_t;

// A FIFO of jobs.
typedef struct {
  job_t* head;
  job_t* tail;
} job_queue_t;

static bool s_started;  // The worker thread and the things below exist.
static thrd_t s_thread;
static int s_event_fd = -1;  // Signalled by the worker when there are completed jobs.
static job_id_t s_last_id;   // Only used by the main loop thread.

// Protected by the mutex.
static mtx_t s_mtx;
static cnd_t s_cnd;              // Signalled when there are pending jobs, and on termination.
static job_queue_t s_pending;    // Jobs that are waiting to be run.
static job_t* s_running;         // The job that is being run by the worker (if any).
static job_queue_t s_completed;  // Jobs that are waiting for their completion to be called.
static bool s_terminate;

static void queue_push(job_queue_t* queue, job_t* job) {
  job->next = NULL;
  if (queue->tail != NULL) {
    queue->tail->next = job;
  } else {
    queue->head = job;
  }
  queue->tail = job;
}

static job_t* queue_pop(job_queue_t* queue) {
  job_t* job = queue->head;
  if (job != NULL) {
    queue->head = job->next;
    if (queue->head == NULL) {
      queue->tail = NULL;
    }
    job->next = NULL;
  }
  return job;
}

static job_t* queue_find(const job_queue_t* queue, job_id_t id) {
  for (job_t* job = queue->head; job != NULL; job = job->next) {
    if (job->id == id) {
      return job;
    }
  }
  return NULL;
}

static int worker_thread(void* arg) {
  (void)arg;

  mtx_lock(&s_mtx);
  while (true) {
    while (s_pending.head == NULL && !s_terminate) {
      cnd_wait(&s_cnd, &s_mtx);
    }
    if (s_terminate) {
      break;
    }

    job_t* job = queue_pop(&s_pending);
    const bool cancelled = job->cancelled;
    s_running = job;
    mtx_unlock(&s_mtx);

    if (!cancelled) {
      job->work(job->data);
    }

    mtx_lock(&s_mtx);
    s_running = NULL;
    queue_push(&s_completed, job);
    mtx_unlock(&s_mtx);

    // Wake up the main loop.
    const uint64_t value = 1;
    (void)!write(s_event_fd, &value, sizeof(value));

    mtx_lock(&s_mtx);
  }
  mtx_unlock(&s_mtx);

  return 0;
}

// Call the completion of a job, and release the job.
static void complete(job_t* job, bool cancelled) {
  job->done(job->data, cancelled);
  free(job);
}

// Called by the main loop when the worker has completed jobs.
static void on_jobs_completed(void* user_data) {
  (void)user_data;

  uint64_t value;
  (void)!read(s_event_fd, &value, sizeof(value));

  // The jobs are taken one at a time, since a completion function may cancel other jobs (also ones
  // that are waiting here), or even shut down.
  while (s_started) {
    mtx_lock(&s_mtx);
    job_t* job = queue_pop(&s_completed);
    const bool cancelled = job != NULL && job->cancelled;
    mtx_unlock(&s_mtx);
    if (job == NULL) {
      break;
    }
    complete(job, cancelled);
  }
}

static bool start(void) {
  s_event_fd = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
  if (s_event_fd < 0) {
    LOG_ERRNO("eventfd");
    return false;
  }
  if (mtx_init(&s_mtx, mtx_plain) != thrd_success) {
    close(s_event_fd);
    s_event_fd = -1;
    return false;
  }
  if (cnd_init(&s_cnd) != thrd_success) {
    mtx_destroy(&s_mtx);
    close(s_event_fd);
    s_event_fd = -1;
    return false;
  }
  s_terminate = false;
  if (thrd_create(&s_thread, worker_thread, NULL) != thrd_success) {
    LOG_WARN("failed to create the worker thread");
    cnd_destroy(&s_cnd);
    mtx_destroy(&s_mtx);
    close(s_event_fd);
    s_event_fd = -1;
    return false;
  }

  fd_watch_add(s_event_fd, on_jobs_completed, NULL);
  s_started = true;
  return true;
}

job_id_t job_submit(job_work_fn_t work, job_done_fn_t done, void* data) {
  if (work == NULL || done == NULL) {
    return 0;
  }
  if (!s_started && !start()) {
    return 0;
  }

  job_t* job = (job_t*)malloc(sizeof(job_t));
  if (job == NULL) {
    return 0;
  }
  if (++s_last_id == 0) {
    ++s_last_id;
  }
  *job = (job_t){
      .id = s_last_id,
      .work = work,
      .done = done,
      .data = data,
  };

  mtx_lock(&s_mtx);
  queue_push(&s_pending, job);
  cnd_signal(&s_cnd);
  mtx_unlock(&s_mtx);

  return s_last_id;
}

void job_cancel(job_id_t id) {
  if (id == 0 || !s_started) {
    return;
  }

  mtx_lock(&s_mtx);
  job_t* job = queue_find(&s_pending, id);
  if (job == NULL && s_running != NULL && s_running->id == id) {
    job = s_running;
  }
  if (job == NULL) {
    job = queue_find(&s_completed, id);
  }
  if (job != NULL) {
    job->cancelled = true;
  }
  mtx_unlock(&s_mtx);
}

void job_shutdown(void) {
  if (!s_started) {
    return;
  }

  mtx_lock(&s_mtx);
  s_terminate = true;
  cnd_signal(&s_cnd);
  mtx_unlock(&s_mtx);
  thrd_join(s_thread, NULL);

  // There is no worker any more, so everything is ours. Reset the state before calling the
  // completion functions, so that they see a consistent state (and can submit new jobs).
  job_queue_t completed = s_completed;
  job_queue_t pending = s_pending;
  s_completed = (job_queue_t){0};
  s_pending = (job_queue_t){0};

  fd_watch_remove(s_event_fd);
  close(s_event_fd);
  s_event_fd = -1;
  cnd_destroy(&s_cnd);
  mtx_destroy(&s_mtx);
  s_started = false;

  for (job_t* job = queue_pop(&completed); job != NULL; job = queue_pop(&completed)) {
    complete(job, true);
  }
  for (job_t* job = queue_pop(&pending); job != NULL; job = queue_pop(&pending)) {
    complete(job, true);
  }
}
