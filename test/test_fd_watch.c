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

#include <minitest.h>
#include <poll.h>
#include <unistd.h>

typedef struct {
  int fd;         // The read end of a pipe.
  int calls;      // Number of times that the callback has been called.
  int remove_fd;  // A watch to remove from the callback (-1 = none).
  int add_fd;     // A watch to add from the callback (-1 = none).
} source_t;

static void on_other(void* user_data) {
  ++*(int*)user_data;
}

static void on_readable(void* user_data) {
  source_t* source = (source_t*)user_data;
  ++source->calls;

  char c;
  (void)!read(source->fd, &c, 1);

  if (source->remove_fd >= 0) {
    fd_watch_remove(source->remove_fd);
  }
  if (source->add_fd >= 0) {
    fd_watch_add(source->add_fd, on_readable, source);
  }
}

static void make_pipe(int fds[2]) {
  if (pipe(fds) != 0) {
    fds[0] = fds[1] = -1;
  }
}

static void signal_pipe(const int fds[2]) {
  (void)!write(fds[1], "x", 1);
}

// One main loop iteration without blocking. Returns the number of polled file descriptors.
static int iterate(void) {
  struct pollfd fds[FD_WATCH_MAX];
  const int count = fd_watch_fill(fds, FD_WATCH_MAX);
  (void)poll(fds, (nfds_t)count, 0);
  fd_watch_dispatch(fds, count);
  return count;
}

TEST_MAIN("fd_watch") {
  TEST_CASE("nothing is watched initially") {
    CHECK_EQ_INT(iterate(), 0);
  }

  TEST_CASE("only readable file descriptors are dispatched") {
    int a[2];
    int b[2];
    make_pipe(a);
    make_pipe(b);
    source_t sa = {.fd = a[0], .remove_fd = -1, .add_fd = -1};
    source_t sb = {.fd = b[0], .remove_fd = -1, .add_fd = -1};
    fd_watch_add(a[0], on_readable, &sa);
    fd_watch_add(b[0], on_readable, &sb);

    CHECK_EQ_INT(iterate(), 2);
    CHECK_EQ_INT(sa.calls, 0);
    CHECK_EQ_INT(sb.calls, 0);

    signal_pipe(b);
    (void)iterate();
    CHECK_EQ_INT(sa.calls, 0);
    CHECK_EQ_INT(sb.calls, 1);

    // The data was consumed, so there is nothing more to dispatch.
    (void)iterate();
    CHECK_EQ_INT(sb.calls, 1);

    fd_watch_remove(a[0]);
    fd_watch_remove(b[0]);
    CHECK_EQ_INT(iterate(), 0);
    close(a[0]);
    close(a[1]);
    close(b[0]);
    close(b[1]);
  }

  TEST_CASE("removing an unknown file descriptor does nothing") {
    fd_watch_remove(12345);
    fd_watch_remove(-1);
    CHECK_EQ_INT(iterate(), 0);
  }

  TEST_CASE("a hang-up is dispatched") {
    int a[2];
    make_pipe(a);
    source_t sa = {.fd = a[0], .remove_fd = a[0], .add_fd = -1};
    fd_watch_add(a[0], on_readable, &sa);

    close(a[1]);
    (void)iterate();
    CHECK_EQ_INT(sa.calls, 1);
    CHECK_EQ_INT(iterate(), 0);
    close(a[0]);
  }

  TEST_CASE("a callback can remove another watch that is ready") {
    int a[2];
    int b[2];
    make_pipe(a);
    make_pipe(b);
    source_t sa = {.fd = a[0], .remove_fd = b[0], .add_fd = -1};
    source_t sb = {.fd = b[0], .remove_fd = -1, .add_fd = -1};
    fd_watch_add(a[0], on_readable, &sa);
    fd_watch_add(b[0], on_readable, &sb);

    signal_pipe(a);
    signal_pipe(b);
    (void)iterate();
    CHECK_EQ_INT(sa.calls, 1);
    CHECK_EQ_INT(sb.calls, 0);

    fd_watch_remove(a[0]);
    CHECK_EQ_INT(iterate(), 0);
    close(a[0]);
    close(a[1]);
    close(b[0]);
    close(b[1]);
  }

  TEST_CASE("a watch that is added by a callback waits for the next poll") {
    int a[2];
    int b[2];
    make_pipe(a);
    make_pipe(b);

    // After the poll, the watch of B (that is ready) is replaced by a new watch for the same file
    // descriptor, as when a connection is closed and a new one gets the same number.
    int other_calls = 0;
    source_t sa = {.fd = a[0], .remove_fd = -1, .add_fd = -1};
    source_t sb = {.fd = b[0], .remove_fd = -1, .add_fd = -1};
    fd_watch_add(a[0], on_readable, &sa);
    fd_watch_add(b[0], on_other, &other_calls);

    signal_pipe(a);
    signal_pipe(b);
    {
      struct pollfd fds[FD_WATCH_MAX];
      const int count = fd_watch_fill(fds, FD_WATCH_MAX);
      (void)poll(fds, (nfds_t)count, 0);
      fd_watch_remove(b[0]);
      fd_watch_add(b[0], on_readable, &sb);
      fd_watch_dispatch(fds, count);
    }
    CHECK_EQ_INT(sa.calls, 1);
    CHECK_EQ_INT(other_calls, 0);
    CHECK_EQ_INT(sb.calls, 0);

    // B is still readable, and is dispatched on the next iteration.
    (void)iterate();
    CHECK_EQ_INT(sb.calls, 1);

    fd_watch_remove(a[0]);
    fd_watch_remove(b[0]);
    close(a[0]);
    close(a[1]);
    close(b[0]);
    close(b[1]);
  }

  TEST_CASE("the table can be filled completely") {
    int pipes[FD_WATCH_MAX][2];
    source_t sources[FD_WATCH_MAX];
    for (int i = 0; i < FD_WATCH_MAX; ++i) {
      make_pipe(pipes[i]);
      sources[i] = (source_t){.fd = pipes[i][0], .remove_fd = -1, .add_fd = -1};
      fd_watch_add(pipes[i][0], on_readable, &sources[i]);
    }

    signal_pipe(pipes[0]);
    signal_pipe(pipes[FD_WATCH_MAX - 1]);
    CHECK_EQ_INT(iterate(), FD_WATCH_MAX);
    CHECK_EQ_INT(sources[0].calls, 1);
    CHECK_EQ_INT(sources[1].calls, 0);
    CHECK_EQ_INT(sources[FD_WATCH_MAX - 1].calls, 1);

    for (int i = 0; i < FD_WATCH_MAX; ++i) {
      fd_watch_remove(pipes[i][0]);
      close(pipes[i][0]);
      close(pipes[i][1]);
    }
    CHECK_EQ_INT(iterate(), 0);
  }
}
