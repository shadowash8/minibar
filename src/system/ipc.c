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

#include <system/ipc.h>

#include <errno.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

#define LOG_MODULE "ipc"
#define LOG_ENABLE_DBG 0
#include <base/log.h>

// Maximum length of the session socket path (sockaddr_un::sun_path is typically 108 bytes).
#define SOCK_PATH_MAX 108

// How long to wait for a client to deliver its command after connecting (milliseconds). Clients
// send immediately after connecting, so this normally returns without delay; the timeout only
// guards against a client that connects and then stalls.
#define READ_TIMEOUT_MS 200

// IPC protocol version. Bump this whenever the set or format of commands changes incompatibly, so
// that a client from a different minibar version is detected by a running instance.
#define IPC_PROTOCOL_VERSION 1

// Every command line starts with this prefix, followed by the protocol version and a space.
#define IPC_PREFIX "minibar-ipc/"

// The socket path is stored here so that ipc_shutdown() can unlink it without recomputing it.
static char s_sock_path[SOCK_PATH_MAX];
static bool s_have_path;

// Build the session socket path in dst. Returns true on success.
static bool build_socket_path(char* dst, size_t dst_size) {
  const char* runtime_dir = getenv("XDG_RUNTIME_DIR");
  if (runtime_dir == NULL || runtime_dir[0] == '\0') {
    LOG_WARN("XDG_RUNTIME_DIR is not set; single-instance enforcement is disabled");
    return false;
  }

  // Scope the socket by the Wayland display, so that multiple graphical sessions for the same user
  // get separate instances.
  const char* display = getenv("WAYLAND_DISPLAY");
  char token[64] = "default";
  if (display != NULL && display[0] != '\0') {
    // If WAYLAND_DISPLAY is a path, use only its last component.
    const char* base = strrchr(display, '/');
    base = (base != NULL) ? base + 1 : display;

    size_t j = 0;
    for (size_t i = 0; base[i] != '\0' && j + 1 < sizeof(token); ++i) {
      const char c = base[i];
      const bool ok = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
                      c == '.' || c == '_' || c == '-';
      token[j++] = (char)(ok ? c : '_');
    }
    token[j] = '\0';
    if (token[0] == '\0') {
      snprintf(token, sizeof(token), "default");
    }
  }

  const int n = snprintf(dst, dst_size, "%s/minibar-%s.sock", runtime_dir, token);
  if (n < 0 || (size_t)n >= dst_size) {
    LOG_ERR("session socket path is too long");
    return false;
  }
  return true;
}

// Validate the protocol version prefix of a received command line and strip it in place. A command
// with a missing or incompatible version is cleared.
static void strip_version_prefix(char* cmd) {
  if (cmd[0] == '\0') {
    return;
  }

  const size_t prefix_len = sizeof(IPC_PREFIX) - 1;
  int version = -1;
  size_t payload = 0;
  if (strncmp(cmd, IPC_PREFIX, prefix_len) == 0) {
    char* end = NULL;
    const long v = strtol(cmd + prefix_len, &end, 10);
    if (end != cmd + prefix_len && *end == ' ' && v >= 0 && v <= 0xffff) {
      version = (int)v;
      payload = (size_t)(end + 1 - cmd);
    }
  }

  if (version != IPC_PROTOCOL_VERSION) {
    if (version < 0) {
      LOG_WARN(
          "ignoring session command without IPC protocol version (expected %d); restart "
          "minibar after upgrading",
          IPC_PROTOCOL_VERSION);
    } else {
      LOG_WARN(
          "ignoring session command with IPC protocol version %d (expected %d); restart "
          "minibar after upgrading",
          version,
          IPC_PROTOCOL_VERSION);
    }
    cmd[0] = '\0';
    return;
  }

  memmove(cmd, cmd + payload, strlen(cmd + payload) + 1);
}

// Create and bind a listening socket for path. Returns the fd, or -1 (errno preserved on failure).
static int create_listening_socket(const char* path) {
  int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
  if (fd < 0) {
    LOG_ERRNO("failed to create session socket");
    return -1;
  }

  struct sockaddr_un addr = {.sun_family = AF_UNIX};
  snprintf(addr.sun_path, sizeof(addr.sun_path), "%s", path);

  if (bind(fd, (const struct sockaddr*)&addr, sizeof(addr)) != 0) {
    const int bind_errno = errno;
    if (bind_errno != EADDRINUSE) {
      LOG_ERRNO("failed to bind session socket");
    }
    close(fd);
    errno = bind_errno;
    return -1;
  }

  // Only the owner should be able to talk to us.
  if (chmod(path, S_IRUSR | S_IWUSR) != 0) {
    LOG_ERRNO("failed to set session socket permissions");
  }

  if (listen(fd, 16) != 0) {
    const int listen_errno = errno;
    LOG_ERRNO("failed to listen on session socket");
    close(fd);
    unlink(path);
    errno = listen_errno;
    return -1;
  }

  return fd;
}

// Return true if a live process is accepting connections on path.
static bool socket_is_live(const char* path) {
  int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
  if (fd < 0) {
    return false;
  }

  struct sockaddr_un addr = {.sun_family = AF_UNIX};
  snprintf(addr.sun_path, sizeof(addr.sun_path), "%s", path);

  bool live;
  if (connect(fd, (const struct sockaddr*)&addr, sizeof(addr)) == 0) {
    live = true;
  } else {
    // ECONNREFUSED/ENOENT means the socket file is stale (nobody is listening). Any other error is
    // treated conservatively as a live instance.
    live = (errno != ECONNREFUSED) && (errno != ENOENT);
  }

  close(fd);
  return live;
}

//-------------------------------------------------------------------------------------------------
// Public API.
//-------------------------------------------------------------------------------------------------

int ipc_listen(bool* already_running) {
  if (already_running != NULL) {
    *already_running = false;
  }

  char path[SOCK_PATH_MAX];
  if (!build_socket_path(path, sizeof(path))) {
    return -1;
  }

  int fd = create_listening_socket(path);
  if (fd < 0 && errno == EADDRINUSE) {
    if (socket_is_live(path)) {
      if (already_running != NULL) {
        *already_running = true;
      }
      return -1;
    }

    // Stale socket left behind by a crashed instance; replace it.
    LOG_INFO("removing stale session socket: %s", path);
    unlink(path);
    fd = create_listening_socket(path);
  }

  if (fd < 0) {
    return -1;
  }

  snprintf(s_sock_path, sizeof(s_sock_path), "%s", path);
  s_have_path = true;
  LOG_DBG("listening on session socket: %s", path);
  return fd;
}

int ipc_accept_command(int listen_fd, char* out, size_t out_size) {
  if (out != NULL && out_size > 0) {
    out[0] = '\0';
  }

  int client_fd = accept4(listen_fd, NULL, NULL, SOCK_NONBLOCK | SOCK_CLOEXEC);
  if (client_fd < 0) {
    if (errno == EAGAIN) {
      return 0;
    }
    LOG_ERRNO("failed to accept session connection");
    return -1;
  }

  if (out != NULL && out_size > 0) {
    // Wait briefly for the client to deliver its command.
    struct pollfd pfd = {.fd = client_fd, .events = POLLIN};
    const int pret = poll(&pfd, 1, READ_TIMEOUT_MS);
    if (pret > 0 && (pfd.revents & POLLIN)) {
      ssize_t count = read(client_fd, out, out_size - 1);
      if (count < 0) {
        if (errno != EAGAIN) {
          LOG_ERRNO("failed to read session command");
        }
        count = 0;
      }
      out[count] = '\0';

      // Strip any trailing newline/carriage return.
      size_t len = (size_t)count;
      while (len > 0 && (out[len - 1] == '\n' || out[len - 1] == '\r')) {
        out[--len] = '\0';
      }

      strip_version_prefix(out);
    }
  }

  close(client_fd);
  return 1;
}

int ipc_send_command(const char* command) {
  if (command == NULL) {
    return -1;
  }

  char path[SOCK_PATH_MAX];
  if (!build_socket_path(path, sizeof(path))) {
    return -1;
  }

  int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
  if (fd < 0) {
    LOG_ERRNO("failed to create session socket");
    return -1;
  }

  struct sockaddr_un addr = {.sun_family = AF_UNIX};
  snprintf(addr.sun_path, sizeof(addr.sun_path), "%s", path);

  if (connect(fd, (const struct sockaddr*)&addr, sizeof(addr)) != 0) {
    // ENOENT/ECONNREFUSED simply means no instance is running; not worth logging.
    close(fd);
    return -1;
  }

  // Send the versioned command followed by a newline (the line-delimited protocol).
  char buf[256];
  const int n = snprintf(buf, sizeof(buf), IPC_PREFIX "%d %s\n", IPC_PROTOCOL_VERSION, command);
  if (n < 0 || (size_t)n >= sizeof(buf)) {
    LOG_ERR("session command is too long");
    close(fd);
    return -1;
  }

  size_t sent = 0;
  while (sent < (size_t)n) {
    const ssize_t count = send(fd, buf + sent, (size_t)n - sent, MSG_NOSIGNAL);
    if (count < 0) {
      if (errno == EINTR) {
        continue;
      }
      LOG_ERRNO("failed to send session command");
      close(fd);
      return -1;
    }
    sent += (size_t)count;
  }

  close(fd);
  return 0;
}

void ipc_shutdown(int listen_fd) {
  if (listen_fd >= 0) {
    close(listen_fd);
  }

  if (s_have_path) {
    unlink(s_sock_path);
    s_have_path = false;
    s_sock_path[0] = '\0';
  }
}
