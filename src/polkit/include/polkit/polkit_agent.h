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

#ifndef MINIBAR_POLKIT_AGENT_H_
#define MINIBAR_POLKIT_AGENT_H_

#include <stdbool.h>

/// @brief Opaque type for a polkit authentication agent.
///
/// The agent registers itself with the polkit authority on the system bus for the current login
/// session, and services authentication requests (e.g. from pkexec). Requests are handled one at
/// a time; concurrent requests are queued.
typedef struct polkit_agent_s polkit_agent_t;

/// @brief Callbacks used by the agent to interact with the user (all are required).
///
/// The callbacks are invoked from polkit_agent_dispatch_dbus() and
/// polkit_agent_dispatch_helper(). It is safe to call polkit_agent_respond() and
/// polkit_agent_cancel() from within the callbacks.
typedef struct {
  /// @brief Show an authentication dialog.
  /// @param user_data The user data passed to polkit_agent_create().
  /// @param message The message describing the action that requires authentication.
  /// @param username The name of the user that is authenticating.
  /// @returns true if the dialog was shown, false to fail the request.
  bool (*show)(void* user_data, const char* message, const char* username);

  /// @brief Ask the user for input (the dialog should accept input until the next response).
  /// @param user_data The user data passed to polkit_agent_create().
  /// @param prompt The prompt text (e.g. "Password: ").
  /// @param echo true if the input may be shown, false if it is secret.
  void (*prompt)(void* user_data, const char* prompt, bool echo);

  /// @brief Show an informational or error message.
  /// @param user_data The user data passed to polkit_agent_create().
  /// @param text The message.
  /// @param is_error true if the message is an error.
  void (*status)(void* user_data, const char* text, bool is_error);

  /// @brief Close the authentication dialog (the request is finished).
  /// @param user_data The user data passed to polkit_agent_create().
  void (*close)(void* user_data);
} polkit_agent_callbacks_t;

/// @brief Create a polkit authentication agent and register it with the polkit authority.
/// @param callbacks The user interaction callbacks (copied). All callbacks must be set.
/// @param user_data User data passed to the callbacks.
/// @returns A new agent, or NULL if the agent could not be registered (e.g. because another
/// agent is already registered for the session).
polkit_agent_t* polkit_agent_create(const polkit_agent_callbacks_t* callbacks, void* user_data);

/// @brief Unregister and destroy the agent.
///
/// Any pending requests are cancelled. The close callback is not invoked.
/// @param self The agent (may be NULL).
void polkit_agent_destroy(polkit_agent_t* self);

/// @brief Get the D-Bus connection file descriptor to poll for input.
/// @param self The agent.
/// @returns The file descriptor, or -1 if not connected.
int polkit_agent_get_dbus_fd(const polkit_agent_t* self);

/// @brief Get the helper file descriptor to poll for input.
/// @param self The agent.
/// @returns The file descriptor, or -1 if no authentication is in progress.
int polkit_agent_get_helper_fd(const polkit_agent_t* self);

/// @brief Process incoming D-Bus messages. Call when the D-Bus fd is readable.
/// @param self The agent.
void polkit_agent_dispatch_dbus(polkit_agent_t* self);

/// @brief Process incoming helper data. Call when the helper fd is readable.
/// @param self The agent.
void polkit_agent_dispatch_helper(polkit_agent_t* self);

/// @brief Send the user's response to the latest prompt.
/// @param self The agent.
/// @param response The response (e.g. a password). The agent does not keep a copy.
void polkit_agent_respond(polkit_agent_t* self, const char* response);

/// @brief Cancel the active authentication request (e.g. the user dismissed the dialog).
///
/// The close callback is invoked. Does nothing if no request is active. The next queued request
/// (if any) is started by polkit_agent_process().
/// @param self The agent.
void polkit_agent_cancel(polkit_agent_t* self);

/// @brief Start queued requests and dispatch buffered D-Bus messages.
///
/// Call once per main loop iteration, before polling (messages may have been buffered by
/// libdbus without the file descriptor becoming readable).
/// @param self The agent (may be NULL).
void polkit_agent_process(polkit_agent_t* self);

#endif  // MINIBAR_POLKIT_AGENT_H_
