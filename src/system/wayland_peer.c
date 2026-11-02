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

#include <system/wayland_peer.h>

#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#include <system/sys_utils.h>

#define LOG_MODULE "wayland_peer"
#define LOG_ENABLE_DBG 0
#include <base/log.h>

//-------------------------------------------------------------------------------------------------
// Public API.
//-------------------------------------------------------------------------------------------------

char* wayland_socket_path(const char* display, const char* runtime_dir) {
  if (display == NULL || display[0] == 0) {
    display = "wayland-0";
  }
  if (display[0] == '/') {
    return strdup(display);
  }
  if (runtime_dir == NULL || runtime_dir[0] == 0) {
    return NULL;
  }
  return sys_join_path(runtime_dir, display);
}

bool wayland_compositor_pid(pid_t* out_pid) {
  if (out_pid == NULL) {
    return false;
  }

  char* path = wayland_socket_path(getenv("WAYLAND_DISPLAY"), getenv("XDG_RUNTIME_DIR"));
  if (path == NULL) {
    LOG_WARN("unable to resolve the Wayland socket path");
    return false;
  }

  struct sockaddr_un addr = {.sun_family = AF_UNIX};
  if (strlen(path) >= sizeof(addr.sun_path)) {
    LOG_WARN("Wayland socket path too long: %s", path);
    free(path);
    return false;
  }
  strcpy(addr.sun_path, path);  // NOLINT(clang-analyzer-security.insecureAPI.strcpy)

  int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
  if (fd < 0) {
    LOG_WARN("socket() failed");
    free(path);
    return false;
  }

  bool success = false;
  if (connect(fd, (const struct sockaddr*)&addr, sizeof(addr)) == 0) {
    struct ucred cred;
    socklen_t len = sizeof(cred);
    if (getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &cred, &len) == 0 && len == sizeof(cred)) {
      if (cred.uid == getuid() && cred.pid > 0) {
        *out_pid = cred.pid;
        success = true;
      } else {
        LOG_WARN("Wayland compositor (pid %d) is not owned by the current user", (int)cred.pid);
      }
    } else {
      LOG_WARN("unable to get peer credentials for %s", path);
    }
  } else {
    LOG_WARN("unable to connect to %s", path);
  }

  close(fd);
  free(path);
  return success;
}
