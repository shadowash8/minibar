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

#ifndef MINIBAR_NOTIFY_SERVER_H_
#define MINIBAR_NOTIFY_SERVER_H_

struct notify_store_s;
typedef struct notify_store_s notify_store_t;

/// @brief Opaque type for a desktop notification server.
///
/// The server implements the org.freedesktop.Notifications D-Bus interface on the session bus,
/// and adds received notifications to its notification store. Notifications that are removed
/// from the store and actions that are invoked by the user are reported to the clients (the
/// NotificationClosed and ActionInvoked signals).
typedef struct notify_server_s notify_server_t;

/// @brief Create a notification server.
/// @returns A new server, or NULL if the server could not be started (e.g. because another
/// notification daemon owns the org.freedesktop.Notifications name).
notify_server_t* notify_server_create(void);

/// @brief Destroy the server (release the bus name, and destroy the notification store).
/// @param self The server (may be NULL).
void notify_server_destroy(notify_server_t* self);

/// @brief Get the notification store of the server.
/// @param self The server (may be NULL).
/// @returns The store (owned by the server; valid until the server is destroyed), or NULL if
/// @p self is NULL.
notify_store_t* notify_server_get_store(const notify_server_t* self);

/// @brief Get the D-Bus connection file descriptor to poll for input.
/// @param self The server (may be NULL).
/// @returns The file descriptor, or -1 if not connected.
int notify_server_get_fd(const notify_server_t* self);

/// @brief Handle messages that have already been received (call before polling).
/// @param self The server (may be NULL).
void notify_server_process(notify_server_t* self);

/// @brief Read and handle incoming messages (call when the file descriptor is readable).
/// @param self The server (may be NULL).
void notify_server_dispatch(notify_server_t* self);

#endif  // MINIBAR_NOTIFY_SERVER_H_
