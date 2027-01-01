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

#include <system/sys_utils.h>

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/prctl.h>
#include <sys/types.h>
#include <unistd.h>

#include <base/deferred.h>
#include <base/time_utils.h>

#define LOG_MODULE "sys_utils"
#define LOG_ENABLE_DBG 0
#include <base/log.h>

//-------------------------------------------------------------------------------------------------
// Private.
//-------------------------------------------------------------------------------------------------

#define MAX_SYS_ARGS 8

typedef struct {
  char* cmd;
  char* path;
  char* work_dir;
  bool quiet;
} deferred_launch_t;

static void deferred_launch_run(void* data) {
  deferred_launch_t* launch = data;
  if (launch->path != NULL) {
    sys_open_file(launch->path);
  } else {
    sys_launch_program(launch->cmd, launch->work_dir, launch->quiet);
  }
  free(launch->cmd);
  free(launch->path);
  free(launch->work_dir);
  free(launch);
}

// Change to the working directory of a launched program (called in the child process).
static void change_to_work_dir(const char* work_dir) {
  if (work_dir != NULL && work_dir[0] != 0 && chdir(work_dir) == 0) {
    return;
  }
  const char* home = getenv("HOME");
  if (home != NULL && home[0] != 0 && chdir(home) == 0) {
    return;
  }
  if (chdir("/") != 0) {
    _exit(1);
  }
}

static bool launch_argv(char* const argv[], const char* work_dir, bool quiet) {
  if (argv == NULL || argv[0] == NULL || argv[0][0] == 0) {
    return false;
  }

  pid_t pid = fork();
  if (pid == 0) {
    // Child process: do not pass on our signal setup, and detach from our session (so that e.g.
    // Ctrl+C in the terminal that started us does not terminate the program).
    signal(SIGCHLD, SIG_DFL);
    sigset_t mask;
    sigemptyset(&mask);
    sigprocmask(SIG_SETMASK, &mask, NULL);
    (void)setsid();
    change_to_work_dir(work_dir);

    if (quiet) {
      int fd = open("/dev/null", O_WRONLY);
      if (fd >= 0) {
        dup2(fd, STDOUT_FILENO);
        dup2(fd, STDERR_FILENO);
        close(fd);
      }
    }

    execvp(argv[0], argv);
    _exit(1);
  }

  if (pid < 0) {
    LOG_ERRNO("fork");
    return false;
  }

  return true;
}

//-------------------------------------------------------------------------------------------------
// Public API.
//-------------------------------------------------------------------------------------------------

char* sys_join_path(const char* dir, const char* name) {
  if (dir == NULL || name == NULL) {
    return NULL;
  }

  // Allocate memory for the result path. 1 byte for '/', 1 byte for the terminating NUL.
  const size_t dir_len = strlen(dir);
  const size_t name_len = strlen(name);
  const size_t path_size = dir_len + name_len + 2;
  char* path = (char*)malloc(path_size);
  if (path == NULL) {
    return NULL;
  }

  // Construct the path.
  const int written = snprintf(path, path_size, "%s/%s", dir, name);
  if (written < 0 || (size_t)written >= path_size) {
    free(path);
    return NULL;
  }

  return path;
}

bool sys_find_on_path(const char* name) {
  if (name == NULL || name[0] == 0) {
    return false;
  }
  if (strchr(name, '/') != NULL) {
    return access(name, X_OK) == 0;
  }

  const char* path = getenv("PATH");
  if (path == NULL || path[0] == 0) {
    return false;
  }

  char full[4096];

  const char* cur = path;
  while (cur != NULL && *cur != 0) {
    const char* next = strchr(cur, ':');
    size_t dir_len = next ? (size_t)(next - cur) : strlen(cur);

    if (dir_len > 0 && dir_len < sizeof(full)) {
      const int n = snprintf(full, sizeof(full), "%.*s/%s", (int)dir_len, cur, name);
      if (n > 0 && (size_t)n < sizeof(full) && access(full, X_OK) == 0) {
        return true;
      }
    }
    cur = (next != NULL) ? next + 1 : NULL;
  }
  return false;
}

char* sys_find_tool(const char* configured, const char* const* candidates) {
  // A user-configured tool takes precedence.
  if (configured != NULL && configured[0] != 0) {
    return strdup(configured);
  }

  // Otherwise, use the first candidate whose program (the first token) exists on PATH.
  for (int i = 0; candidates != NULL && candidates[i] != NULL; i++) {
    const char* cmd = candidates[i];
    const size_t name_len = strcspn(cmd, " ");
    char name[256];
    if (name_len > 0 && name_len < sizeof(name)) {
      memcpy(name, cmd, name_len);
      name[name_len] = 0;
      if (sys_find_on_path(name)) {
        return strdup(cmd);
      }
    }
  }

  return NULL;
}

int sys_parse_command(char* cmd, char** argv, int max_args) {
  if (cmd == NULL || cmd[0] == 0) {
    return 0;
  }
  int argc = 0;
  char* p = cmd;
  while (*p && argc < max_args - 1) {
    while (*p == ' ' || *p == '\t') {
      p++;
    }
    if (!*p) {
      break;
    }
    argv[argc++] = p;
    while (*p && *p != ' ' && *p != '\t') {
      p++;
    }
    if (*p) {
      *p++ = 0;
    }
  }
  argv[argc] = NULL;
  return argc;
}

void sys_launch_program(const char* cmd, const char* work_dir, bool quiet) {
  if (cmd == NULL || cmd[0] == 0) {
    return;
  }

  char cmd_buf[512];
  strncpy(cmd_buf, cmd, sizeof(cmd_buf) - 1);
  cmd_buf[sizeof(cmd_buf) - 1] = 0;

  char* argv[MAX_SYS_ARGS];
  int argc = sys_parse_command(cmd_buf, argv, MAX_SYS_ARGS);
  if (argc > 0 && launch_argv(argv, work_dir, quiet)) {
    // Parent: nothing to do — SIGCHLD is ignored so children are auto-reaped.
    LOG_INFO("launched \"%s\"", cmd);
  }
}

void sys_launch_program_deferred(const char* cmd, const char* work_dir, bool quiet) {
  if (cmd == NULL || cmd[0] == 0) {
    return;
  }

  deferred_launch_t* launch = malloc(sizeof(*launch));
  if (launch == NULL) {
    sys_launch_program(cmd, work_dir, quiet);
    return;
  }

  *launch = (deferred_launch_t){
      .cmd = strdup(cmd),
      .path = NULL,
      .work_dir = work_dir != NULL ? strdup(work_dir) : NULL,
      .quiet = quiet,
  };

  if (launch->cmd == NULL || (work_dir != NULL && launch->work_dir == NULL) ||
      !deferred_post(&deferred_launch_run, launch)) {
    free(launch->cmd);
    free(launch->work_dir);
    free(launch);
    // Out of memory: launch directly rather than dropping the request.
    LOG_WARN("failed to defer launch; launching immediately");
    sys_launch_program(cmd, work_dir, quiet);
  }
}

void sys_open_file(const char* path) {
  if (path == NULL || path[0] == 0) {
    return;
  }

  // Copy to satisfy execvp()'s non-const argv signature without casting away const.
  char* path_copy = strdup(path);
  if (path_copy == NULL) {
    return;
  }

  bool launched = false;
  if (sys_find_on_path("xdg-open")) {
    char opener[] = "xdg-open";
    char* const argv[] = {opener, path_copy, NULL};
    launched = launch_argv(argv, NULL, true);
  } else if (sys_find_on_path("gio")) {
    char opener[] = "gio";
    char subcmd[] = "open";
    char* const argv[] = {opener, subcmd, path_copy, NULL};
    launched = launch_argv(argv, NULL, true);
  } else {
    LOG_WARN("no file opener found (xdg-open or gio)");
  }

  if (launched) {
    LOG_INFO("opened \"%s\"", path);
  }
  free(path_copy);
}

void sys_open_file_deferred(const char* path) {
  if (path == NULL || path[0] == 0) {
    return;
  }

  deferred_launch_t* launch = malloc(sizeof(*launch));
  if (launch == NULL) {
    sys_open_file(path);
    return;
  }

  *launch = (deferred_launch_t){
      .cmd = NULL,
      .path = strdup(path),
      .work_dir = NULL,
      .quiet = true,
  };

  if (launch->path == NULL || !deferred_post(&deferred_launch_run, launch)) {
    free(launch->path);
    free(launch);
    LOG_WARN("failed to defer file open; opening immediately");
    sys_open_file(path);
  }
}

int sys_spawn_capture(const char* cmd, pid_t* pid) {
  if (cmd == NULL || cmd[0] == 0 || pid == NULL) {
    return -1;
  }

  int fds[2];
  if (pipe2(fds, O_CLOEXEC) != 0) {
    LOG_ERRNO("pipe");
    return -1;
  }

  *pid = fork();
  if (*pid == 0) {
    // Child process: reset the signal setup, send stdout to the pipe and discard stderr.
    signal(SIGCHLD, SIG_DFL);
    sigset_t mask;
    sigemptyset(&mask);
    sigprocmask(SIG_SETMASK, &mask, NULL);

    // Don't outlive the (thread of the) parent.
    (void)prctl(PR_SET_PDEATHSIG, SIGTERM);

    dup2(fds[1], STDOUT_FILENO);
    int null_fd = open("/dev/null", O_WRONLY);
    if (null_fd >= 0) {
      dup2(null_fd, STDERR_FILENO);
      close(null_fd);
    }

    // Make sure that the output is not localized.
    setenv("LC_ALL", "C", 1);

    char cmd_buf[512];
    strncpy(cmd_buf, cmd, sizeof(cmd_buf) - 1);
    cmd_buf[sizeof(cmd_buf) - 1] = 0;

    char* argv[MAX_SYS_ARGS];
    int argc = sys_parse_command(cmd_buf, argv, MAX_SYS_ARGS);
    if (argc > 0) {
      execvp(argv[0], argv);
    }
    _exit(1);
  }

  close(fds[1]);
  if (*pid < 0) {
    LOG_ERRNO("fork");
    close(fds[0]);
    return -1;
  }
  return fds[0];
}

bool sys_run_capture(const char* cmd, char* buf, size_t size, int timeout_ms) {
  if (buf == NULL || size == 0) {
    return false;
  }
  buf[0] = 0;

  pid_t pid = -1;
  int fd = sys_spawn_capture(cmd, &pid);
  if (fd < 0) {
    return false;
  }

  // Read the output until the child closes its end of the pipe, the buffer is full or we time out.
  bool done = false;
  size_t len = 0;
  uint64_t deadline = time_now_ms() + (uint64_t)(timeout_ms > 0 ? timeout_ms : 0);
  while (len < size - 1) {
    uint64_t now = time_now_ms();
    int remaining = (now < deadline) ? (int)(deadline - now) : 0;
    struct pollfd pfd = {.fd = fd, .events = POLLIN};
    int ret = poll(&pfd, 1, remaining);
    if (ret < 0 && errno == EINTR) {
      continue;
    }
    if (ret <= 0) {
      break;
    }

    ssize_t n = read(fd, &buf[len], size - 1 - len);
    if (n < 0 && errno == EINTR) {
      continue;
    }
    if (n <= 0) {
      done = (n == 0);
      break;
    }
    len += (size_t)n;
  }
  buf[len] = 0;
  close(fd);

  if (len >= size - 1) {
    // The buffer is full: we have all the output we can use.
    done = true;
  }
  if (!done) {
    // Make sure that the child does not linger (SIGCHLD is ignored so it is reaped automatically).
    LOG_WARN("\"%s\" timed out", cmd);
    kill(pid, SIGKILL);
  }

  return done;
}
