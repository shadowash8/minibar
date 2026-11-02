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

#include <polkit/polkit_helper.h>

#include <errno.h>
#include <signal.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/uio.h>
#include <sys/un.h>
#include <unistd.h>

#define LOG_MODULE "polkit_helper"
#define LOG_ENABLE_DBG 0
#include <base/log.h>

// Socket of the socket activated helper (polkit >= 126).
static const char* HELPER_SOCKET_PATH = "/run/polkit/agent-helper.socket";

// Possible locations of the setuid helper binary (differs between distributions).
static const char* const HELPER_PATHS[] = {
    "/usr/lib/polkit-1/polkit-agent-helper-1",
    "/usr/libexec/polkit-agent-helper-1",
    "/usr/libexec/polkit-1/polkit-agent-helper-1",
    "/usr/lib/policykit-1/polkit-agent-helper-1",
};

#define HELPER_BUF_SIZE 4096

struct polkit_helper_s {
  int fd;
  char buf[HELPER_BUF_SIZE];
  size_t len;
  char line[HELPER_BUF_SIZE];
  bool eof;
  bool done;
};

//-------------------------------------------------------------------------------------------------
// Private.
//-------------------------------------------------------------------------------------------------

static bool starts_with(const char* str, const char* prefix) {
  return strncmp(str, prefix, strlen(prefix)) == 0;
}

// Unescape a string in place, using the same rules as g_strcompress().
static void unescape(char* str) {
  const char* src = str;
  char* dst = str;
  while (*src != 0) {
    if (*src != '\\') {
      *dst++ = *src++;
      continue;
    }
    ++src;
    switch (*src) {
      case 0:
        // Trailing backslash: drop it.
        break;
      case 'b':
        *dst++ = '\b';
        ++src;
        break;
      case 'f':
        *dst++ = '\f';
        ++src;
        break;
      case 'n':
        *dst++ = '\n';
        ++src;
        break;
      case 'r':
        *dst++ = '\r';
        ++src;
        break;
      case 't':
        *dst++ = '\t';
        ++src;
        break;
      case 'v':
        *dst++ = '\v';
        ++src;
        break;
      default:
        if (*src >= '0' && *src <= '7') {
          unsigned value = 0;
          for (int i = 0; i < 3 && *src >= '0' && *src <= '7'; ++i) {
            value = (value * 8U) + (unsigned)(*src - '0');
            ++src;
          }
          *dst++ = (char)(unsigned char)value;
        } else {
          *dst++ = *src++;
        }
        break;
    }
  }
  *dst = 0;
}

static bool write_all(int fd, const struct iovec* iov_in, int iov_count) {
  struct iovec iov[2];
  if (iov_count > 2) {
    return false;
  }
  memcpy(iov, iov_in, sizeof(iov[0]) * (size_t)iov_count);

  struct iovec* cur = iov;
  int remaining = iov_count;
  while (remaining > 0) {
    struct msghdr msg = {.msg_iov = cur, .msg_iovlen = (size_t)remaining};
    ssize_t count = sendmsg(fd, &msg, MSG_NOSIGNAL);
    if (count < 0) {
      if (errno == EINTR) {
        continue;
      }
      return false;
    }
    size_t written = (size_t)count;
    while (remaining > 0 && written >= cur->iov_len) {
      written -= cur->iov_len;
      ++cur;
      --remaining;
    }
    if (remaining > 0) {
      cur->iov_base = (char*)cur->iov_base + written;
      cur->iov_len -= written;
    }
  }
  return true;
}

static bool write_line(int fd, const char* str) {
  struct iovec iov[2] = {
      {.iov_base = (void*)str, .iov_len = strlen(str)},
      {.iov_base = (void*)"\n", .iov_len = 1},
  };
  return write_all(fd, iov, 2);
}

static int connect_helper_socket(void) {
  if (access(HELPER_SOCKET_PATH, F_OK) != 0) {
    return -1;
  }

  int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
  if (fd < 0) {
    LOG_ERRNO("failed to create socket");
    return -1;
  }

  struct sockaddr_un addr = {.sun_family = AF_UNIX};
  strncpy(addr.sun_path, HELPER_SOCKET_PATH, sizeof(addr.sun_path) - 1);
  if (connect(fd, (struct sockaddr*)&addr, sizeof(addr)) != 0) {
    LOG_WARN("failed to connect to %s: %s", HELPER_SOCKET_PATH, strerror(errno));
    close(fd);
    return -1;
  }

  LOG_DBG("connected to %s", HELPER_SOCKET_PATH);
  return fd;
}

static const char* find_helper_binary(void) {
  for (size_t i = 0; i < sizeof(HELPER_PATHS) / sizeof(HELPER_PATHS[0]); ++i) {
    if (access(HELPER_PATHS[i], X_OK) == 0) {
      return HELPER_PATHS[i];
    }
  }
  return NULL;
}

static int spawn_helper(const char* username) {
  const char* path = find_helper_binary();
  if (path == NULL) {
    LOG_ERR("polkit-agent-helper-1 not found");
    return -1;
  }

  int sv[2];
  if (socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, sv) != 0) {
    LOG_ERRNO("failed to create socket pair");
    return -1;
  }

  pid_t pid = fork();
  if (pid < 0) {
    LOG_ERRNO("fork");
    close(sv[0]);
    close(sv[1]);
    return -1;
  }

  if (pid == 0) {
    // Child process: stdin and stdout are connected to the agent.
    if (dup2(sv[1], STDIN_FILENO) < 0 || dup2(sv[1], STDOUT_FILENO) < 0) {
      _exit(1);
    }

    // Restore the default signal disposition and mask (PAM modules may wait for children).
    signal(SIGCHLD, SIG_DFL);
    sigset_t mask;
    sigemptyset(&mask);
    sigprocmask(SIG_SETMASK, &mask, NULL);

    char* const argv[] = {(char*)path, (char*)username, NULL};
    execv(path, argv);
    _exit(1);
  }

  // Parent process (SIGCHLD is ignored, so the child is reaped automatically).
  close(sv[1]);
  LOG_DBG("spawned %s", path);
  return sv[0];
}

//-------------------------------------------------------------------------------------------------
// Public API.
//-------------------------------------------------------------------------------------------------

void polkit_helper_parse_line(char* line, polkit_helper_event_t* event) {
  static const struct {
    const char* prefix;
    enum polkit_helper_event_kind_t kind;
  } PREFIXES[] = {
      {"PAM_PROMPT_ECHO_OFF ", POLKIT_HELPER_EVENT_PROMPT_ECHO_OFF},
      {"PAM_PROMPT_ECHO_ON ", POLKIT_HELPER_EVENT_PROMPT_ECHO_ON},
      {"PAM_ERROR_MSG ", POLKIT_HELPER_EVENT_ERROR_MSG},
      {"PAM_TEXT_INFO ", POLKIT_HELPER_EVENT_TEXT_INFO},
  };

  for (size_t i = 0; i < sizeof(PREFIXES) / sizeof(PREFIXES[0]); ++i) {
    if (starts_with(line, PREFIXES[i].prefix)) {
      char* text = line + strlen(PREFIXES[i].prefix);
      unescape(text);
      event->kind = PREFIXES[i].kind;
      event->text = text;
      return;
    }
  }

  event->text = "";
  if (starts_with(line, "SUCCESS")) {
    event->kind = POLKIT_HELPER_EVENT_SUCCESS;
  } else {
    if (!starts_with(line, "FAILURE")) {
      LOG_WARN("unknown line from helper: %s", line);
    }
    event->kind = POLKIT_HELPER_EVENT_FAILURE;
  }
}

polkit_helper_t* polkit_helper_create_for_fd(int fd) {
  if (fd < 0) {
    return NULL;
  }

  polkit_helper_t* self = (polkit_helper_t*)calloc(1, sizeof(polkit_helper_t));
  if (self == NULL) {
    close(fd);
    return NULL;
  }
  self->fd = fd;
  return self;
}

polkit_helper_t* polkit_helper_start(const char* username, const char* cookie) {
  if (username == NULL || cookie == NULL || strchr(username, '\n') != NULL ||
      strchr(cookie, '\n') != NULL) {
    return NULL;
  }

  // Prefer the socket activated helper, which is the only option when the helper binary is not
  // installed setuid.
  int fd = connect_helper_socket();
  if (fd >= 0) {
    if (!write_line(fd, username)) {
      LOG_ERRNO("failed to write to the helper");
      close(fd);
      fd = -1;
    }
  }
  if (fd < 0) {
    fd = spawn_helper(username);
  }
  if (fd < 0) {
    return NULL;
  }

  // Send the cookie (never on the command line, where other processes could see it).
  if (!write_line(fd, cookie)) {
    LOG_ERRNO("failed to write to the helper");
    close(fd);
    return NULL;
  }

  return polkit_helper_create_for_fd(fd);
}

void polkit_helper_destroy(polkit_helper_t* self) {
  if (self == NULL) {
    return;
  }
  if (self->fd >= 0) {
    close(self->fd);
  }
  explicit_bzero(self, sizeof(*self));
  free(self);
}

int polkit_helper_get_fd(const polkit_helper_t* self) {
  return self != NULL ? self->fd : -1;
}

void polkit_helper_read(polkit_helper_t* self) {
  if (self == NULL || self->eof) {
    return;
  }

  while (self->len < sizeof(self->buf)) {
    ssize_t count =
        recv(self->fd, &self->buf[self->len], sizeof(self->buf) - self->len, MSG_DONTWAIT);
    if (count > 0) {
      self->len += (size_t)count;
      continue;
    }
    if (count < 0 && errno == EINTR) {
      continue;
    }
    if (count < 0 && errno == EAGAIN) {
      return;
    }
    if (count < 0) {
      LOG_ERRNO("failed to read from the helper");
    }
    self->eof = true;
    return;
  }
}

bool polkit_helper_next_event(polkit_helper_t* self, polkit_helper_event_t* event) {
  if (self == NULL || event == NULL || self->done) {
    return false;
  }

  char* newline = (char*)memchr(self->buf, '\n', self->len);
  if (newline != NULL) {
    const size_t line_len = (size_t)(newline - self->buf);
    memcpy(self->line, self->buf, line_len);
    self->line[line_len] = 0;
    self->len -= line_len + 1;
    memmove(self->buf, newline + 1, self->len);

    polkit_helper_parse_line(self->line, event);
    if (event->kind == POLKIT_HELPER_EVENT_SUCCESS || event->kind == POLKIT_HELPER_EVENT_FAILURE) {
      self->done = true;
    }
    return true;
  }

  // A full buffer without a newline is a protocol error.
  if (self->eof || self->len == sizeof(self->buf)) {
    LOG_DBG("helper closed the connection without a result");
    self->done = true;
    event->kind = POLKIT_HELPER_EVENT_FAILURE;
    event->text = "";
    return true;
  }

  return false;
}

bool polkit_helper_respond(polkit_helper_t* self, const char* response) {
  if (self == NULL || response == NULL || self->done || strchr(response, '\n') != NULL) {
    return false;
  }
  if (!write_line(self->fd, response)) {
    LOG_ERRNO("failed to write to the helper");
    return false;
  }
  return true;
}
