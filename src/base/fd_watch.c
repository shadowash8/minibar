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

#include <base/fd_watch.h>

#include <poll.h>
#include <stdint.h>
#include <stdlib.h>

#define LOG_MODULE "fd_watch"
#define LOG_ENABLE_DBG 0
#include <base/log.h>

typedef struct {
  int fd;
  fd_watch_fn_t fn;
  void* user_data;
  uint64_t serial;  // When the watch was added (see s_serial).
} watch_t;

static watch_t s_watches[FD_WATCH_MAX];
static int s_count;
static uint64_t s_serial;         // Bumped for every added watch.
static uint64_t s_filled_serial;  // The value of s_serial at the last fd_watch_fill().

static watch_t* find_watch(int fd) {
  for (int i = 0; i < s_count; ++i) {
    if (s_watches[i].fd == fd) {
      return &s_watches[i];
    }
  }
  return NULL;
}

void fd_watch_add(int fd, fd_watch_fn_t fn, void* user_data) {
  if (fd < 0 || fn == NULL) {
    LOG_ERR("invalid watch (fd %d)", fd);
    abort();
  }
  if (find_watch(fd) != NULL) {
    LOG_ERR("fd %d is already watched", fd);
    abort();
  }
  if (s_count >= FD_WATCH_MAX) {
    LOG_ERR("too many watches (increase FD_WATCH_MAX)");
    abort();
  }

  s_watches[s_count++] = (watch_t){
      .fd = fd,
      .fn = fn,
      .user_data = user_data,
      .serial = ++s_serial,
  };
}

void fd_watch_remove(int fd) {
  watch_t* watch = find_watch(fd);
  if (watch != NULL) {
    // Keep the order of the remaining watches (the table is small).
    for (watch_t* w = watch; w + 1 < &s_watches[s_count]; ++w) {
      *w = *(w + 1);
    }
    --s_count;
  }
}

int fd_watch_fill(struct pollfd* fds, int max_count) {
  const int count = s_count < max_count ? s_count : max_count;
  for (int i = 0; i < count; ++i) {
    fds[i] = (struct pollfd){.fd = s_watches[i].fd, .events = POLLIN};
  }
  s_filled_serial = s_serial;
  return count;
}

void fd_watch_dispatch(const struct pollfd* fds, int count) {
  for (int i = 0; i < count; ++i) {
    if ((fds[i].revents & (POLLIN | POLLHUP | POLLERR | POLLNVAL)) == 0) {
      continue;
    }

    // A callback may have removed the watch, and the file descriptor number may even have been
    // reused for a new watch. A watch that was added after the poll has nothing to report yet.
    const watch_t* watch = find_watch(fds[i].fd);
    if (watch != NULL && watch->serial <= s_filled_serial) {
      watch->fn(watch->user_data);
    }
  }
}
