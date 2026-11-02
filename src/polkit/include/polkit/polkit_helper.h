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

#ifndef MINIBAR_POLKIT_HELPER_H_
#define MINIBAR_POLKIT_HELPER_H_

#include <stdbool.h>

/// @brief Opaque type for a connection to a polkit-agent-helper-1 session.
///
/// The helper runs PAM on behalf of the authentication agent and reports the result directly to
/// the polkit authority. The agent only relays PAM prompts to the user and the user's responses
/// back to the helper.
typedef struct polkit_helper_s polkit_helper_t;

/// @brief Kind of event received from the helper.
enum polkit_helper_event_kind_t {
  POLKIT_HELPER_EVENT_PROMPT_ECHO_OFF = 0,  ///< Secret prompt (e.g. a password).
  POLKIT_HELPER_EVENT_PROMPT_ECHO_ON,       ///< Visible prompt (e.g. a user name).
  POLKIT_HELPER_EVENT_ERROR_MSG,            ///< Error message to show to the user.
  POLKIT_HELPER_EVENT_TEXT_INFO,            ///< Informational message to show to the user.
  POLKIT_HELPER_EVENT_SUCCESS,              ///< Authentication succeeded (final event).
  POLKIT_HELPER_EVENT_FAILURE,              ///< Authentication failed (final event).
};

/// @brief An event received from the helper.
typedef struct {
  enum polkit_helper_event_kind_t kind;  ///< The event kind.
  const char* text;  ///< Unescaped message/prompt text (empty for final events).
} polkit_helper_event_t;

/// @brief Start a new helper session.
///
/// Connects to the socket activated helper (/run/polkit/agent-helper.socket) if available, and
/// falls back to spawning the setuid polkit-agent-helper-1 binary otherwise.
///
/// @param username The name of the user to authenticate as.
/// @param cookie The polkit authentication cookie.
/// @returns A new helper session, or NULL on failure.
polkit_helper_t* polkit_helper_start(const char* username, const char* cookie);

/// @brief Create a helper session from an already connected socket.
///
/// Mainly useful for testing. The session takes ownership of @p fd.
///
/// @param fd A connected stream socket.
/// @returns A new helper session, or NULL on failure (in which case @p fd is closed).
polkit_helper_t* polkit_helper_create_for_fd(int fd);

/// @brief Destroy a helper session and close the connection.
/// @param self The helper session (may be NULL).
void polkit_helper_destroy(polkit_helper_t* self);

/// @brief Get the file descriptor to poll for incoming data.
/// @param self The helper session.
/// @returns The file descriptor, or -1 if @p self is NULL.
int polkit_helper_get_fd(const polkit_helper_t* self);

/// @brief Read all currently available data from the helper (non-blocking).
///
/// Call this when the file descriptor is readable (or has hung up), then drain the events with
/// polkit_helper_next_event().
///
/// @param self The helper session.
void polkit_helper_read(polkit_helper_t* self);

/// @brief Get the next buffered event.
///
/// When the connection is closed without a final event, a POLKIT_HELPER_EVENT_FAILURE event is
/// generated. No events are returned after a final event.
///
/// @param self The helper session.
/// @param[out] event The event. The text is valid until the next call to this function.
/// @returns true if an event was returned.
bool polkit_helper_next_event(polkit_helper_t* self, polkit_helper_event_t* event);

/// @brief Send a response to the latest prompt.
/// @param self The helper session.
/// @param response The response (must not contain newlines).
/// @returns true on success.
bool polkit_helper_respond(polkit_helper_t* self, const char* response);

/// @brief Parse one line (without the trailing newline) from the helper.
///
/// The text part is unescaped in place (the helper escapes it with g_strescape()). Unknown lines
/// are reported as POLKIT_HELPER_EVENT_FAILURE.
///
/// @param line The line to parse. Modified in place.
/// @param[out] event The parsed event. The text points into @p line.
void polkit_helper_parse_line(char* line, polkit_helper_event_t* event);

#endif  // MINIBAR_POLKIT_HELPER_H_
