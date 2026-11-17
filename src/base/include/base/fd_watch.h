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
#ifndef MINIBAR_FD_WATCH_H_
#define MINIBAR_FD_WATCH_H_

struct pollfd;

/// @file
/// @brief Event sources for the main loop.
///
/// The main loop sleeps in a single poll(). A service that waits for something (a socket, a pipe, a
/// timer or an event file descriptor) registers the file descriptor here, and gets a callback from
/// the main loop when it is readable.
///
/// Only process-wide (singleton) services may register watches, so that the number of watches is
/// known at compile time. Exceeding FD_WATCH_MAX is a programming error.
///
/// None of these functions are thread-safe; they must be called from the main loop thread.

/// @brief The maximum number of watched file descriptors.
#define FD_WATCH_MAX 32

/// @brief Callback for a watched file descriptor.
///
/// Called from the main loop when the file descriptor is readable, or has been hung up or has an
/// error. The callback must consume the pending data (or remove the watch), since the main loop
/// would otherwise wake up immediately again. It may add and remove watches.
/// @param user_data The user data given to fd_watch_add().
typedef void (*fd_watch_fn_t)(void* user_data);

/// @brief Start watching a file descriptor.
///
/// The process is aborted if @p fd is invalid or already watched, if @p fn is NULL, or if
/// FD_WATCH_MAX file descriptors are already watched.
/// @param fd The file descriptor to watch for readability.
/// @param fn The function to call when @p fd is readable.
/// @param user_data Data passed to @p fn (may be NULL).
void fd_watch_add(int fd, fd_watch_fn_t fn, void* user_data);

/// @brief Stop watching a file descriptor.
///
/// Must be called before the file descriptor is closed. Does nothing if @p fd is not watched.
/// @param fd The file descriptor.
void fd_watch_remove(int fd);

/// @brief Get the watched file descriptors, for the main loop to poll.
/// @param[out] fds The poll entries to fill in (requesting POLLIN).
/// @param max_count The size of @p fds (FD_WATCH_MAX is always enough).
/// @returns the number of entries that were filled in.
int fd_watch_fill(struct pollfd* fds, int max_count);

/// @brief Call the callbacks of the file descriptors that are ready.
/// @param fds The poll entries from fd_watch_fill(), after poll() has returned.
/// @param count The number of entries in @p fds.
void fd_watch_dispatch(const struct pollfd* fds, int count);

#endif  // MINIBAR_FD_WATCH_H_
