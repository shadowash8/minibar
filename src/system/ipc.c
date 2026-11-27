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
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/uio.h>
#include <sys/un.h>
#include <unistd.h>

#include <base/string_utils.h>

#define LOG_MODULE "ipc"
#define LOG_ENABLE_DBG 0
#include <base/log.h>

// Maximum length of the session socket path (sockaddr_un::sun_path is typically 108 bytes).
#define SOCK_PATH_MAX 108

// Session file name suffixes, for the socket and the instance lock file.
#define SOCK_SUFFIX ".sock"
#define LOCK_SUFFIX ".lock"

// IPC protocol version. Bump this whenever the set or format of commands changes incompatibly, so
// that a client from a different minibar version is detected by a running instance. Version 2
// sends each command as a datagram (version 1 used stream connections).
#define IPC_PROTOCOL_VERSION 2

// Every command line starts with this prefix, followed by the protocol version and a space.
#define IPC_PREFIX "minibar-ipc/"

// The socket path is stored here so that ipc_shutdown() can unlink it without recomputing it.
static char s_sock_path[SOCK_PATH_MAX];
static bool s_have_path;

// The instance lock file, which is held (flock) for the lifetime of the listening instance.
static int s_lock_fd = -1;

// Return true if dir is a directory that is owned by the current user and that is not accessible
// by anyone else (as required for $XDG_RUNTIME_DIR by the XDG base directory specification).
static bool is_private_dir(const char* dir) {
  struct stat st;
  if (stat(dir, &st) != 0) {
    LOG_ERRNO("failed to stat XDG_RUNTIME_DIR %s", dir);
    return false;
  }
  if (!S_ISDIR(st.st_mode) || st.st_uid != getuid() || (st.st_mode & (S_IRWXG | S_IRWXO)) != 0) {
    LOG_WARN("XDG_RUNTIME_DIR %s is not a private directory owned by the current user", dir);
    return false;
  }
  return true;
}

// Build the session path "<XDG_RUNTIME_DIR>/minibar-<display><suffix>" in dst. Returns true on
// success.
static bool build_session_path(char* dst, size_t dst_size, const char* suffix) {
  const char* runtime_dir = getenv("XDG_RUNTIME_DIR");
  if (runtime_dir == NULL || runtime_dir[0] == '\0') {
    LOG_WARN("XDG_RUNTIME_DIR is not set; single-instance enforcement is disabled");
    return false;
  }
  if (!is_private_dir(runtime_dir)) {
    LOG_WARN("single-instance enforcement and session commands are disabled");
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

  const int n = snprintf(dst, dst_size, "%s/minibar-%s%s", runtime_dir, token, suffix);
  if (n < 0 || (size_t)n >= dst_size) {
    LOG_ERR("session socket path is too long");
    return false;
  }
  return true;
}

// Replace any non-printable or non-ASCII bytes in buf (e.g. control characters, terminal escape
// sequences or embedded NUL bytes) with '?', so that the command can be logged safely.
static void sanitize_command(char* buf, size_t len) {
  for (size_t i = 0; i < len; ++i) {
    const unsigned char c = (unsigned char)buf[i];
    if (c < 0x20U || c > 0x7eU) {
      buf[i] = '?';
    }
  }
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
    int32_t v = 0;
    if (string_to_int32(cmd + prefix_len, &v, &end) && *end == ' ' && v >= 0 && v <= 0xffff) {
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

// Create and bind the datagram socket that receives the commands for path. Returns the fd, or -1
// on failure. If the path is already in use, *in_use is set to true (and no error is logged).
static int create_listening_socket(const char* path, bool* in_use) {
  *in_use = false;

  int fd = socket(AF_UNIX, SOCK_DGRAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
  if (fd < 0) {
    LOG_ERRNO("failed to create session socket");
    return -1;
  }

  // Have the kernel attach the credentials of the sender to each received datagram, so that
  // commands from other users can be rejected.
  const int on = 1;
  if (setsockopt(fd, SOL_SOCKET, SO_PASSCRED, &on, sizeof(on)) != 0) {
    LOG_ERRNO("failed to enable credentials on session socket");
    close(fd);
    return -1;
  }

  struct sockaddr_un addr = {.sun_family = AF_UNIX};
  snprintf(addr.sun_path, sizeof(addr.sun_path), "%s", path);

  // Only the owner should be able to talk to us. The socket file gets its permissions from the
  // umask when it is created, so there is no window where it is accessible by others.
  const mode_t old_umask = umask(S_IXUSR | S_IRWXG | S_IRWXO);
  const int bind_ret = bind(fd, (const struct sockaddr*)&addr, sizeof(addr));
  const int bind_errno = errno;
  umask(old_umask);
  if (bind_ret != 0) {
    if (bind_errno == EADDRINUSE) {
      *in_use = true;
    } else {
      errno = bind_errno;
      LOG_ERRNO("failed to bind session socket");
    }
    close(fd);
    return -1;
  }

  return fd;
}

// Return true if a live process owns the socket at path.
static bool socket_is_live(const char* path) {
  int fd = socket(AF_UNIX, SOCK_DGRAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
  if (fd < 0) {
    return false;
  }

  struct sockaddr_un addr = {.sun_family = AF_UNIX};
  snprintf(addr.sun_path, sizeof(addr.sun_path), "%s", path);

  bool live;
  if (connect(fd, (const struct sockaddr*)&addr, sizeof(addr)) == 0) {
    live = true;
  } else {
    // ECONNREFUSED/ENOENT means the socket file is stale (nobody is listening). Any other error
    // (e.g. EPROTOTYPE from an older instance with a stream socket) is treated conservatively as a
    // live instance.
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
  char lock_path[SOCK_PATH_MAX];
  if (!build_session_path(path, sizeof(path), SOCK_SUFFIX) ||
      !build_session_path(lock_path, sizeof(lock_path), LOCK_SUFFIX)) {
    return -1;
  }

  // Take the instance lock, which is held until ipc_shutdown(). This serializes concurrently
  // starting instances, so that the socket below can be (re)created without races.
  const int lock_fd = open(lock_path, O_RDWR | O_CREAT | O_CLOEXEC | O_NOFOLLOW, S_IRUSR | S_IWUSR);
  if (lock_fd < 0) {
    LOG_ERRNO("failed to open session lock file %s", lock_path);
    return -1;
  }
  if (flock(lock_fd, LOCK_EX | LOCK_NB) != 0) {
    if (errno == EWOULDBLOCK) {
      if (already_running != NULL) {
        *already_running = true;
      }
    } else {
      LOG_ERRNO("failed to lock session lock file %s", lock_path);
    }
    close(lock_fd);
    return -1;
  }

  bool in_use = false;
  int fd = create_listening_socket(path, &in_use);
  if (fd < 0 && in_use) {
    // The lock is ours, but an instance that does not use the lock (e.g. an older minibar version)
    // may still own the socket.
    if (socket_is_live(path)) {
      if (already_running != NULL) {
        *already_running = true;
      }
      close(lock_fd);
      return -1;
    }

    // Stale socket left behind by a crashed instance; replace it.
    LOG_INFO("removing stale session socket: %s", path);
    unlink(path);
    fd = create_listening_socket(path, &in_use);
  }

  if (fd < 0) {
    close(lock_fd);
    return -1;
  }

  s_lock_fd = lock_fd;
  snprintf(s_sock_path, sizeof(s_sock_path), "%s", path);
  s_have_path = true;
  LOG_DBG("listening on session socket: %s", path);
  return fd;
}

int ipc_receive_command(int listen_fd, char* out, size_t out_size) {
  if (out == NULL || out_size < 2) {
    return -1;
  }
  out[0] = '\0';

  // Receive one datagram, with the credentials of the sender. The control buffer only has room
  // for the credentials, so the kernel discards any file descriptors that a client tries to pass.
  union {
    struct cmsghdr header;
    char buf[CMSG_SPACE(sizeof(struct ucred))];
  } control;
  struct iovec iov = {.iov_base = out, .iov_len = out_size - 1};
  struct msghdr msg = {
      .msg_iov = &iov,
      .msg_iovlen = 1,
      .msg_control = control.buf,
      .msg_controllen = sizeof(control.buf),
  };
  ssize_t count = recvmsg(listen_fd, &msg, MSG_DONTWAIT | MSG_CMSG_CLOEXEC);
  if (count < 0) {
    if (errno == EAGAIN || errno == EINTR) {
      return 0;
    }
    LOG_ERRNO("failed to receive session command");
    return -1;
  }

  // Only accept commands from the user that owns this instance (defense in depth, since the socket
  // is already only accessible by the owner).
  bool from_owner = false;
  for (struct cmsghdr* cmsg = CMSG_FIRSTHDR(&msg); cmsg != NULL; cmsg = CMSG_NXTHDR(&msg, cmsg)) {
    if (cmsg->cmsg_level == SOL_SOCKET && cmsg->cmsg_type == SCM_CREDENTIALS &&
        cmsg->cmsg_len == CMSG_LEN(sizeof(struct ucred))) {
      struct ucred cred;
      memcpy(&cred, CMSG_DATA(cmsg), sizeof(cred));
      from_owner = (cred.uid == getuid());
    }
  }
  if (!from_owner || (msg.msg_flags & MSG_TRUNC) != 0) {
    // The datagram has been received into out: clear it, so that it yields an empty command.
    out[0] = '\0';
    if (!from_owner) {
      LOG_WARN("rejecting session command from another user");
    } else {
      LOG_WARN("ignoring session command that is too long");
    }
    return 1;
  }
  out[count] = '\0';

  // Strip any trailing newline/carriage return.
  size_t len = (size_t)count;
  while (len > 0 && (out[len - 1] == '\n' || out[len - 1] == '\r')) {
    out[--len] = '\0';
  }

  sanitize_command(out, len);
  strip_version_prefix(out);
  return 1;
}

int ipc_send_command(const char* command) {
  if (command == NULL) {
    return -1;
  }

  char path[SOCK_PATH_MAX];
  if (!build_session_path(path, sizeof(path), SOCK_SUFFIX)) {
    return -1;
  }

  int fd = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0);
  if (fd < 0) {
    LOG_ERRNO("failed to create session socket");
    return -1;
  }

  struct sockaddr_un addr = {.sun_family = AF_UNIX};
  snprintf(addr.sun_path, sizeof(addr.sun_path), "%s", path);

  if (connect(fd, (const struct sockaddr*)&addr, sizeof(addr)) != 0) {
    // ENOENT/ECONNREFUSED simply means no instance is running; not worth logging. EPROTOTYPE means
    // that the running instance is an older minibar version, which uses a stream socket.
    if (errno == EPROTOTYPE) {
      LOG_WARN("the running minibar instance is of another version; restart it after upgrading");
    }
    close(fd);
    return -1;
  }

  // Send the versioned command as a single datagram.
  char buf[256];
  const int n = snprintf(buf, sizeof(buf), IPC_PREFIX "%d %s", IPC_PROTOCOL_VERSION, command);
  if (n < 0 || (size_t)n >= sizeof(buf)) {
    LOG_ERR("session command is too long");
    close(fd);
    return -1;
  }

  ssize_t count = -1;
  do {
    count = send(fd, buf, (size_t)n, MSG_NOSIGNAL);
  } while (count < 0 && errno == EINTR);
  if (count != (ssize_t)n) {
    LOG_ERRNO("failed to send session command");
    close(fd);
    return -1;
  }

  close(fd);
  return 0;
}

void ipc_shutdown(int listen_fd) {
  if (listen_fd >= 0) {
    close(listen_fd);
  }

  // The socket is only removed while holding the instance lock, so that the socket of another
  // instance is never removed. The lock file itself is left in place, since removing it would
  // race with an instance that is about to lock it.
  if (s_have_path) {
    unlink(s_sock_path);
    s_have_path = false;
    s_sock_path[0] = '\0';
  }

  if (s_lock_fd >= 0) {
    close(s_lock_fd);
    s_lock_fd = -1;
  }
}
