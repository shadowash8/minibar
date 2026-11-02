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

#ifndef MINIBAR_WAYLAND_PEER_H_
#define MINIBAR_WAYLAND_PEER_H_

#include <stdbool.h>
#include <sys/types.h>

/// @brief Resolve the path of the Wayland compositor socket.
///
/// Follows the same rules as libwayland: if @p display is an absolute path it is used as is,
/// otherwise the path is "<runtime_dir>/<display>". A NULL or empty @p display means "wayland-0".
///
/// @param display The value of WAYLAND_DISPLAY (may be NULL).
/// @param runtime_dir The value of XDG_RUNTIME_DIR (may be NULL).
/// @returns a newly allocated path string that the caller must free, or NULL if the path can not
/// be resolved (e.g. a relative @p display and no @p runtime_dir) or on allocation failure.
char* wayland_socket_path(const char* display, const char* runtime_dir);

/// @brief Get the process ID of the Wayland compositor.
///
/// Opens a short-lived connection to the compositor socket (given by the WAYLAND_DISPLAY and
/// XDG_RUNTIME_DIR environment variables) and queries the peer credentials of the socket.
///
/// @param[out] out_pid The compositor process ID.
/// @returns true on success, or false if the PID could not be determined, or if the compositor is
/// not owned by the current user.
bool wayland_compositor_pid(pid_t* out_pid);

#endif  // MINIBAR_WAYLAND_PEER_H_
