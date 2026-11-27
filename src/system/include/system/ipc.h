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

#ifndef MINIBAR_IPC_H_
#define MINIBAR_IPC_H_

#include <stdbool.h>
#include <stddef.h>

/// @brief Start listening for inter-process commands from this graphical session.
///
/// The listening socket is placed in $XDG_RUNTIME_DIR and its name is scoped by $WAYLAND_DISPLAY,
/// so that a single instance is enforced per user and graphical session. A lock file next to the
/// socket is held for the lifetime of the instance, which serializes concurrently starting
/// instances. A stale socket left behind by a crashed instance is detected and replaced. Nothing is
/// done unless $XDG_RUNTIME_DIR is a directory owned by the current user and inaccessible to
/// others.
///
/// @param already_running Set to true if another instance already owns the session lock or socket.
/// @returns The file descriptor of the (datagram) socket that receives the commands, or -1 on error
/// or if another instance is running.
int ipc_listen(bool* already_running);

/// @brief Receive a single pending command from the session socket.
///
/// Each command is a single datagram, so the call never waits: it returns 0 at once if no command
/// is pending. A received command is NUL-terminated and any trailing newline is stripped. Commands
/// that do not fit in @p out_size - 1 bytes are dropped. Non-printable and non-ASCII bytes are
/// replaced with '?', so the command is safe to log. Commands from other users (according to the
/// credentials that the kernel attaches to each datagram) are rejected and yield an empty command.
///
/// Commands are sent as "minibar-ipc/<version> <command>". The version prefix is validated and
/// stripped, so @p out only holds the command itself. A command with a missing or incompatible
/// protocol version (e.g. from a client of another minibar version) is logged and returned as an
/// empty string.
///
/// @param listen_fd The socket descriptor returned by ipc_listen().
/// @param out Buffer to store the received command in.
/// @param out_size Size of @p out in bytes (at least 2).
/// @returns 1 if a command was received (it may be empty), 0 if there was nothing pending, or -1
/// on error.
int ipc_receive_command(int listen_fd, char* out, size_t out_size);

/// @brief Send a command to the instance owning this graphical session's socket.
///
/// The command is sent as a single datagram to the session socket used by ipc_listen(), prefixed
/// with the IPC protocol version ("minibar-ipc/<version> "). This is a best-effort, non-fatal
/// operation: if no instance is listening, the call simply fails.
///
/// @param command The NUL-terminated command to send.
/// @returns 0 on success, or -1 if no instance is running or on error.
int ipc_send_command(const char* command);

/// @brief Stop listening, remove the session socket and release the session lock.
/// @param listen_fd The listening socket descriptor (may be -1).
void ipc_shutdown(int listen_fd);

#endif  // MINIBAR_IPC_H_
