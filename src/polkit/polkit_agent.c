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

#include <polkit/polkit_agent.h>

#include <dbus/dbus.h>
#include <locale.h>
#include <pwd.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <unistd.h>

#include <base/fd_watch.h>
#include <base/i18n.h>
#include <polkit/polkit_helper.h>

#define LOG_MODULE "polkit_agent"
#define LOG_ENABLE_DBG 0
#include <base/log.h>

static const char* POLKIT_BUS_NAME = "org.freedesktop.PolicyKit1";
static const char* POLKIT_AUTHORITY_PATH = "/org/freedesktop/PolicyKit1/Authority";
static const char* POLKIT_AUTHORITY_IFACE = "org.freedesktop.PolicyKit1.Authority";
static const char* AGENT_IFACE = "org.freedesktop.PolicyKit1.AuthenticationAgent";
static const char* AGENT_PATH = "/org/minibar/PolicyKit1/AuthenticationAgent";
static const char* ERROR_CANCELLED = "org.freedesktop.PolicyKit1.Error.Cancelled";
static const char* ERROR_FAILED = "org.freedesktop.PolicyKit1.Error.Failed";

// Timeout for blocking D-Bus calls (milliseconds).
static const int DBUS_CALL_TIMEOUT = 5000;

// Number of authentication attempts before giving up.
static const int MAX_ATTEMPTS = 3;

typedef struct request_s {
  struct request_s* next;
  DBusMessage* msg;  // The BeginAuthentication call (replied to when the request is finished).
  char* cookie;
  char* message;
  char* username;
} request_t;

enum request_result_t {
  REQUEST_SUCCESS,
  REQUEST_CANCELLED,
  REQUEST_FAILED,
};

struct polkit_agent_s {
  DBusConnection* conn;
  char* session_id;
  char* authority_owner;  // Unique bus name of the polkit authority.

  polkit_agent_callbacks_t cb;
  void* user_data;

  request_t* queue;  // FIFO; the head is the active request when `active` is true.
  bool active;
  polkit_helper_t* helper;
  int attempts;

  int dbus_watch_fd;    // The watched D-Bus connection file descriptor (-1 if none).
  int helper_watch_fd;  // The watched helper file descriptor (-1 if none).
};

static void agent_dispatch_dbus(polkit_agent_t* self);
static void agent_dispatch_helper(polkit_agent_t* self);

//-------------------------------------------------------------------------------------------------
// Event sources (see base/fd_watch.h).
//-------------------------------------------------------------------------------------------------

static void on_dbus_readable(void* user_data) {
  agent_dispatch_dbus((polkit_agent_t*)user_data);
}

static void on_helper_readable(void* user_data) {
  agent_dispatch_helper((polkit_agent_t*)user_data);
}

static void agent_watch_dbus(polkit_agent_t* self) {
  int fd = -1;
  if (dbus_connection_get_unix_fd(self->conn, &fd) && fd >= 0) {
    fd_watch_add(fd, on_dbus_readable, self);
    self->dbus_watch_fd = fd;
  }
}

// Close the D-Bus connection (if any).
static void agent_disconnect(polkit_agent_t* self) {
  if (self->dbus_watch_fd >= 0) {
    fd_watch_remove(self->dbus_watch_fd);
    self->dbus_watch_fd = -1;
  }
  if (self->conn != NULL) {
    dbus_connection_close(self->conn);
    dbus_connection_unref(self->conn);
    self->conn = NULL;
  }
}

static void agent_destroy_helper(polkit_agent_t* self) {
  if (self->helper_watch_fd >= 0) {
    fd_watch_remove(self->helper_watch_fd);
    self->helper_watch_fd = -1;
  }
  polkit_helper_destroy(self->helper);
  self->helper = NULL;
}

//-------------------------------------------------------------------------------------------------
// D-Bus helpers.
//-------------------------------------------------------------------------------------------------

static DBusMessage* call_blocking(DBusConnection* conn, DBusMessage* msg) {
  DBusError err;
  dbus_error_init(&err);
  DBusMessage* reply =
      dbus_connection_send_with_reply_and_block(conn, msg, DBUS_CALL_TIMEOUT, &err);
  if (dbus_error_is_set(&err)) {
    LOG_WARN("D-Bus call failed: %s", err.message);
    dbus_error_free(&err);
    reply = NULL;
  }
  dbus_message_unref(msg);
  return reply;
}

static char* get_name_owner(DBusConnection* conn, const char* name) {
  DBusMessage* msg = dbus_message_new_method_call(
      "org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus", "GetNameOwner");
  if (msg == NULL) {
    return NULL;
  }
  if (!dbus_message_append_args(msg, DBUS_TYPE_STRING, &name, DBUS_TYPE_INVALID)) {
    dbus_message_unref(msg);
    return NULL;
  }

  DBusMessage* reply = call_blocking(conn, msg);
  if (reply == NULL) {
    return NULL;
  }

  char* result = NULL;
  const char* owner = NULL;
  if (dbus_message_get_args(reply, NULL, DBUS_TYPE_STRING, &owner, DBUS_TYPE_INVALID)) {
    result = strdup(owner);
  }
  dbus_message_unref(reply);
  return result;
}

// Read a string property via org.freedesktop.DBus.Properties.Get.
static char* get_string_property(DBusConnection* conn,
                                 const char* dest,
                                 const char* path,
                                 const char* iface,
                                 const char* prop) {
  DBusMessage* msg =
      dbus_message_new_method_call(dest, path, "org.freedesktop.DBus.Properties", "Get");
  if (msg == NULL) {
    return NULL;
  }
  if (!dbus_message_append_args(
          msg, DBUS_TYPE_STRING, &iface, DBUS_TYPE_STRING, &prop, DBUS_TYPE_INVALID)) {
    dbus_message_unref(msg);
    return NULL;
  }

  DBusMessage* reply = call_blocking(conn, msg);
  if (reply == NULL) {
    return NULL;
  }

  char* result = NULL;
  DBusMessageIter iter;
  DBusMessageIter variant;
  if (dbus_message_iter_init(reply, &iter) &&
      dbus_message_iter_get_arg_type(&iter) == DBUS_TYPE_VARIANT) {
    dbus_message_iter_recurse(&iter, &variant);
    if (dbus_message_iter_get_arg_type(&variant) == DBUS_TYPE_STRING) {
      const char* value = NULL;
      dbus_message_iter_get_basic(&variant, (void*)&value);
      result = strdup(value);
    }
  }
  dbus_message_unref(reply);
  return result;
}

// Determine the logind session ID that the agent should be registered for.
static char* get_session_id(DBusConnection* conn) {
  // The "auto" session is the session of the caller, or the user's display session if the caller
  // does not belong to a session (e.g. when started from a systemd user service). This matches
  // how polkit resolves the session of a process.
  DBusMessage* msg = dbus_message_new_method_call("org.freedesktop.login1",
                                                  "/org/freedesktop/login1",
                                                  "org.freedesktop.login1.Manager",
                                                  "GetSession");
  if (msg != NULL) {
    const char* session = "auto";
    if (dbus_message_append_args(msg, DBUS_TYPE_STRING, &session, DBUS_TYPE_INVALID)) {
      DBusMessage* reply = call_blocking(conn, msg);
      if (reply != NULL) {
        const char* path = NULL;
        char* session_id = NULL;
        if (dbus_message_get_args(reply, NULL, DBUS_TYPE_OBJECT_PATH, &path, DBUS_TYPE_INVALID)) {
          session_id = get_string_property(
              conn, "org.freedesktop.login1", path, "org.freedesktop.login1.Session", "Id");
        }
        dbus_message_unref(reply);
        if (session_id != NULL) {
          return session_id;
        }
      }
    } else {
      dbus_message_unref(msg);
    }
  }

  const char* env = getenv("XDG_SESSION_ID");
  if (env != NULL && env[0] != 0) {
    return strdup(env);
  }

  return NULL;
}

// Append a polkit subject of the form ("unix-session", {"session-id": <session_id>}).
static bool append_session_subject(DBusMessageIter* args, const char* session_id) {
  const char* kind = "unix-session";
  const char* key = "session-id";

  DBusMessageIter subject;
  DBusMessageIter dict;
  DBusMessageIter entry;
  DBusMessageIter variant;
  return dbus_message_iter_open_container(args, DBUS_TYPE_STRUCT, NULL, &subject) &&
         dbus_message_iter_append_basic(&subject, DBUS_TYPE_STRING, (const void*)&kind) &&
         dbus_message_iter_open_container(&subject, DBUS_TYPE_ARRAY, "{sv}", &dict) &&
         dbus_message_iter_open_container(&dict, DBUS_TYPE_DICT_ENTRY, NULL, &entry) &&
         dbus_message_iter_append_basic(&entry, DBUS_TYPE_STRING, (const void*)&key) &&
         dbus_message_iter_open_container(&entry, DBUS_TYPE_VARIANT, "s", &variant) &&
         dbus_message_iter_append_basic(&variant, DBUS_TYPE_STRING, (const void*)&session_id) &&
         dbus_message_iter_close_container(&entry, &variant) &&
         dbus_message_iter_close_container(&dict, &entry) &&
         dbus_message_iter_close_container(&subject, &dict) &&
         dbus_message_iter_close_container(args, &subject);
}

static bool register_agent(DBusConnection* conn, const char* session_id) {
  DBusMessage* msg = dbus_message_new_method_call(POLKIT_BUS_NAME,
                                                  POLKIT_AUTHORITY_PATH,
                                                  POLKIT_AUTHORITY_IFACE,
                                                  "RegisterAuthenticationAgent");
  if (msg == NULL) {
    return false;
  }

  const char* locale = setlocale(LC_MESSAGES, NULL);
  if (locale == NULL) {
    locale = "C";
  }

  DBusMessageIter args;
  dbus_message_iter_init_append(msg, &args);
  if (!append_session_subject(&args, session_id) ||
      !dbus_message_iter_append_basic(&args, DBUS_TYPE_STRING, (const void*)&locale) ||
      !dbus_message_iter_append_basic(&args, DBUS_TYPE_STRING, (const void*)&AGENT_PATH)) {
    dbus_message_unref(msg);
    return false;
  }

  DBusMessage* reply = call_blocking(conn, msg);
  if (reply == NULL) {
    return false;
  }
  dbus_message_unref(reply);
  return true;
}

static void unregister_agent(DBusConnection* conn, const char* session_id) {
  DBusMessage* msg = dbus_message_new_method_call(POLKIT_BUS_NAME,
                                                  POLKIT_AUTHORITY_PATH,
                                                  POLKIT_AUTHORITY_IFACE,
                                                  "UnregisterAuthenticationAgent");
  if (msg == NULL) {
    return;
  }

  DBusMessageIter args;
  dbus_message_iter_init_append(msg, &args);
  if (!append_session_subject(&args, session_id) ||
      !dbus_message_iter_append_basic(&args, DBUS_TYPE_STRING, (const void*)&AGENT_PATH)) {
    dbus_message_unref(msg);
    return;
  }

  DBusMessage* reply = call_blocking(conn, msg);
  if (reply != NULL) {
    dbus_message_unref(reply);
  }
}

static void send_reply(DBusConnection* conn, DBusMessage* reply) {
  if (reply == NULL) {
    return;
  }
  if (!dbus_connection_send(conn, reply, NULL)) {
    LOG_ERR("failed to send D-Bus reply");
  }
  dbus_message_unref(reply);
  dbus_connection_flush(conn);
}

static void reply_empty(DBusConnection* conn, DBusMessage* msg) {
  send_reply(conn, dbus_message_new_method_return(msg));
}

static void reply_error(DBusConnection* conn,
                        DBusMessage* msg,
                        const char* name,
                        const char* message) {
  send_reply(conn, dbus_message_new_error(msg, name, message));
}

static void reply_failed(DBusConnection* conn, DBusMessage* msg) {
  reply_error(conn, msg, ERROR_FAILED, "Authentication failed");
}

//-------------------------------------------------------------------------------------------------
// Request handling.
//-------------------------------------------------------------------------------------------------

static void request_free(request_t* req) {
  if (req == NULL) {
    return;
  }
  if (req->msg != NULL) {
    dbus_message_unref(req->msg);
  }
  free(req->cookie);
  free(req->message);
  free(req->username);
  free(req);
}

static void request_reply(polkit_agent_t* self, request_t* req, enum request_result_t result) {
  switch (result) {
    case REQUEST_SUCCESS:
      reply_empty(self->conn, req->msg);
      break;
    case REQUEST_CANCELLED:
      reply_error(self->conn, req->msg, ERROR_CANCELLED, "Authentication was cancelled");
      break;
    case REQUEST_FAILED:
    default:
      reply_failed(self->conn, req->msg);
      break;
  }
}

// Finish the active request: reply to polkit, close the dialog and pop the request.
static void agent_finish_active(polkit_agent_t* self, enum request_result_t result) {
  if (!self->active || self->queue == NULL) {
    return;
  }

  request_t* req = self->queue;
  self->queue = req->next;
  self->active = false;

  agent_destroy_helper(self);

  LOG_DBG("request finished (%d)", (int)result);
  request_reply(self, req, result);
  request_free(req);

  // Note: The request is no longer active, so a re-entrant polkit_agent_cancel() is a no-op.
  self->cb.close(self->user_data);
}

static bool agent_start_helper(polkit_agent_t* self) {
  request_t* req = self->queue;
  self->helper = polkit_helper_start(req->username, req->cookie);
  if (self->helper == NULL) {
    return false;
  }
  self->helper_watch_fd = polkit_helper_get_fd(self->helper);
  fd_watch_add(self->helper_watch_fd, on_helper_readable, self);
  return true;
}

// Start the next queued request, if no request is active.
static void agent_start_next(polkit_agent_t* self) {
  while (!self->active && self->queue != NULL) {
    request_t* req = self->queue;
    self->active = true;
    self->attempts = 0;

    if (!self->cb.show(self->user_data, req->message, req->username)) {
      LOG_WARN("unable to show the authentication dialog");
      agent_finish_active(self, REQUEST_FAILED);
      continue;
    }

    if (!agent_start_helper(self)) {
      LOG_ERR("unable to start the polkit authentication helper");
      agent_finish_active(self, REQUEST_FAILED);
    }
  }
}

// Parse the identities argument (a(sa{sv})) and pick the uid to authenticate as.
static bool pick_identity(DBusMessageIter* identities, uid_t* uid_out) {
  const uid_t my_uid = getuid();
  bool found = false;
  uid_t first_uid = 0;

  DBusMessageIter array;
  dbus_message_iter_recurse(identities, &array);
  while (dbus_message_iter_get_arg_type(&array) == DBUS_TYPE_STRUCT) {
    DBusMessageIter identity;
    dbus_message_iter_recurse(&array, &identity);

    const char* kind = NULL;
    dbus_message_iter_get_basic(&identity, (void*)&kind);
    dbus_message_iter_next(&identity);

    if (kind != NULL && strcmp(kind, "unix-user") == 0 &&
        dbus_message_iter_get_arg_type(&identity) == DBUS_TYPE_ARRAY) {
      DBusMessageIter dict;
      dbus_message_iter_recurse(&identity, &dict);
      while (dbus_message_iter_get_arg_type(&dict) == DBUS_TYPE_DICT_ENTRY) {
        DBusMessageIter entry;
        dbus_message_iter_recurse(&dict, &entry);
        const char* key = NULL;
        dbus_message_iter_get_basic(&entry, (void*)&key);
        dbus_message_iter_next(&entry);

        DBusMessageIter variant;
        dbus_message_iter_recurse(&entry, &variant);
        if (key != NULL && strcmp(key, "uid") == 0 &&
            dbus_message_iter_get_arg_type(&variant) == DBUS_TYPE_UINT32) {
          uint32_t uid = 0;
          dbus_message_iter_get_basic(&variant, &uid);
          if ((uid_t)uid == my_uid) {
            *uid_out = my_uid;
            return true;
          }
          if (!found) {
            found = true;
            first_uid = (uid_t)uid;
          }
        }
        dbus_message_iter_next(&dict);
      }
    }

    dbus_message_iter_next(&array);
  }

  if (found) {
    *uid_out = first_uid;
  }
  return found;
}

static void handle_begin_authentication(polkit_agent_t* self, DBusMessage* msg) {
  if (!dbus_message_has_signature(msg, "sssa{ss}sa(sa{sv})")) {
    reply_failed(self->conn, msg);
    return;
  }

  DBusMessageIter iter;
  dbus_message_iter_init(msg, &iter);

  const char* action_id = NULL;
  const char* message = NULL;
  const char* cookie = NULL;
  dbus_message_iter_get_basic(&iter, (void*)&action_id);
  dbus_message_iter_next(&iter);
  dbus_message_iter_get_basic(&iter, (void*)&message);
  dbus_message_iter_next(&iter);
  dbus_message_iter_next(&iter);  // Icon name (unused).
  dbus_message_iter_next(&iter);  // Details (unused).
  dbus_message_iter_get_basic(&iter, (void*)&cookie);
  dbus_message_iter_next(&iter);

  LOG_INFO("authentication requested for %s", action_id);

  uid_t uid = 0;
  if (!pick_identity(&iter, &uid)) {
    reply_failed(self->conn, msg);
    return;
  }

  const struct passwd* pw = getpwuid(uid);
  if (pw == NULL || pw->pw_name == NULL) {
    reply_failed(self->conn, msg);
    return;
  }

  request_t* req = (request_t*)calloc(1, sizeof(request_t));
  if (req == NULL) {
    reply_failed(self->conn, msg);
    return;
  }
  req->cookie = strdup(cookie);
  req->message = strdup(message);
  req->username = strdup(pw->pw_name);
  if (req->cookie == NULL || req->message == NULL || req->username == NULL) {
    request_free(req);
    reply_failed(self->conn, msg);
    return;
  }
  req->msg = dbus_message_ref(msg);

  // Append to the queue.
  request_t** tail = &self->queue;
  while (*tail != NULL) {
    tail = &(*tail)->next;
  }
  *tail = req;

  agent_start_next(self);
}

static void handle_cancel_authentication(polkit_agent_t* self, DBusMessage* msg) {
  const char* cookie = NULL;
  if (!dbus_message_get_args(msg, NULL, DBUS_TYPE_STRING, &cookie, DBUS_TYPE_INVALID)) {
    reply_failed(self->conn, msg);
    return;
  }
  reply_empty(self->conn, msg);

  LOG_DBG("authentication cancelled by polkit");

  for (request_t** it = &self->queue; *it != NULL; it = &(*it)->next) {
    request_t* req = *it;
    if (strcmp(req->cookie, cookie) != 0) {
      continue;
    }
    if (self->active && req == self->queue) {
      agent_finish_active(self, REQUEST_CANCELLED);
      agent_start_next(self);
    } else {
      // A queued (not yet started) request.
      *it = req->next;
      request_reply(self, req, REQUEST_CANCELLED);
      request_free(req);
    }
    return;
  }
}

static DBusHandlerResult agent_handle_message(DBusConnection* conn,
                                              DBusMessage* msg,
                                              void* user_data) {
  (void)conn;
  polkit_agent_t* self = (polkit_agent_t*)user_data;

  const bool is_begin = dbus_message_is_method_call(msg, AGENT_IFACE, "BeginAuthentication");
  const bool is_cancel = dbus_message_is_method_call(msg, AGENT_IFACE, "CancelAuthentication");
  if (!is_begin && !is_cancel) {
    return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
  }

  // Only accept requests from the polkit authority that the agent is registered with (if the
  // authority is restarted, the registration is lost anyway).
  const char* sender = dbus_message_get_sender(msg);
  if (sender == NULL || self->authority_owner == NULL ||
      strcmp(sender, self->authority_owner) != 0) {
    LOG_WARN("rejecting polkit agent request from %s", sender != NULL ? sender : "(unknown)");
    reply_error(self->conn, msg, DBUS_ERROR_ACCESS_DENIED, "Access denied");
    return DBUS_HANDLER_RESULT_HANDLED;
  }

  if (is_begin) {
    handle_begin_authentication(self, msg);
  } else {
    handle_cancel_authentication(self, msg);
  }
  return DBUS_HANDLER_RESULT_HANDLED;
}

static const DBusObjectPathVTable AGENT_VTABLE = {
    .message_function = &agent_handle_message,
};

static void agent_dispatch_pending(polkit_agent_t* self) {
  while (self->conn != NULL && dbus_connection_dispatch(self->conn) == DBUS_DISPATCH_DATA_REMAINS) {
  }
}

// Drop all requests, optionally replying "cancelled" to polkit.
static void agent_drop_requests(polkit_agent_t* self, bool reply) {
  agent_destroy_helper(self);
  while (self->queue != NULL) {
    request_t* req = self->queue;
    self->queue = req->next;
    if (reply) {
      request_reply(self, req, REQUEST_CANCELLED);
    }
    request_free(req);
  }
  self->active = false;
}

//-------------------------------------------------------------------------------------------------
// Public API.
//-------------------------------------------------------------------------------------------------

polkit_agent_t* polkit_agent_create(const polkit_agent_callbacks_t* callbacks, void* user_data) {
  if (callbacks == NULL || callbacks->show == NULL || callbacks->prompt == NULL ||
      callbacks->status == NULL || callbacks->close == NULL) {
    return NULL;
  }

  polkit_agent_t* self = (polkit_agent_t*)calloc(1, sizeof(polkit_agent_t));
  if (self == NULL) {
    return NULL;
  }
  self->cb = *callbacks;
  self->user_data = user_data;
  self->dbus_watch_fd = -1;
  self->helper_watch_fd = -1;

  // Use a private connection, so that other users of the shared system bus connection (which
  // use blocking calls) never dispatch messages that are meant for the agent.
  DBusError err;
  dbus_error_init(&err);
  self->conn = dbus_bus_get_private(DBUS_BUS_SYSTEM, &err);
  if (self->conn == NULL) {
    LOG_WARN("failed to connect to the system bus: %s", err.message);
    dbus_error_free(&err);
    free(self);
    return NULL;
  }
  dbus_connection_set_exit_on_disconnect(self->conn, FALSE);

  self->session_id = get_session_id(self->conn);
  if (self->session_id == NULL) {
    LOG_WARN("unable to determine the login session; polkit agent disabled");
    polkit_agent_destroy(self);
    return NULL;
  }

  if (!dbus_connection_register_object_path(self->conn, AGENT_PATH, &AGENT_VTABLE, self)) {
    LOG_ERR("failed to register the polkit agent object");
    polkit_agent_destroy(self);
    return NULL;
  }

  if (!register_agent(self->conn, self->session_id)) {
    LOG_WARN("failed to register as polkit authentication agent for session %s", self->session_id);
    free(self->session_id);
    self->session_id = NULL;  // Do not unregister.
    polkit_agent_destroy(self);
    return NULL;
  }

  self->authority_owner = get_name_owner(self->conn, POLKIT_BUS_NAME);

  LOG_INFO("registered as polkit authentication agent for session %s", self->session_id);

  agent_watch_dbus(self);

  // Requests may have been queued during the blocking calls.
  agent_dispatch_pending(self);

  return self;
}

void polkit_agent_destroy(polkit_agent_t* self) {
  if (self == NULL) {
    return;
  }

  agent_drop_requests(self, self->conn != NULL);

  if (self->conn != NULL) {
    if (self->session_id != NULL) {
      unregister_agent(self->conn, self->session_id);
    }
    dbus_connection_unregister_object_path(self->conn, AGENT_PATH);
  }
  agent_disconnect(self);

  free(self->session_id);
  free(self->authority_owner);
  free(self);
}

static void agent_dispatch_dbus(polkit_agent_t* self) {
  if (self->conn == NULL) {
    return;
  }

  if (!dbus_connection_read_write(self->conn, 0)) {
    LOG_WARN("disconnected from the system bus; polkit agent disabled");
    // Drop all requests (they can not be replied to anyway).
    const bool was_active = self->active;
    agent_drop_requests(self, false);
    agent_disconnect(self);
    if (was_active) {
      self->cb.close(self->user_data);
    }
    return;
  }

  agent_dispatch_pending(self);
}

static void agent_dispatch_helper(polkit_agent_t* self) {
  if (self->helper == NULL) {
    return;
  }

  polkit_helper_read(self->helper);

  polkit_helper_event_t event;
  while (self->helper != NULL && polkit_helper_next_event(self->helper, &event)) {
    switch (event.kind) {
      case POLKIT_HELPER_EVENT_PROMPT_ECHO_OFF:
      case POLKIT_HELPER_EVENT_PROMPT_ECHO_ON:
        self->cb.prompt(
            self->user_data, event.text, event.kind == POLKIT_HELPER_EVENT_PROMPT_ECHO_ON);
        break;

      case POLKIT_HELPER_EVENT_ERROR_MSG:
      case POLKIT_HELPER_EVENT_TEXT_INFO:
        self->cb.status(self->user_data, event.text, event.kind == POLKIT_HELPER_EVENT_ERROR_MSG);
        break;

      case POLKIT_HELPER_EVENT_SUCCESS:
        agent_finish_active(self, REQUEST_SUCCESS);
        agent_start_next(self);
        return;

      case POLKIT_HELPER_EVENT_FAILURE:
      default:
        agent_destroy_helper(self);
        ++self->attempts;
        if (self->attempts < MAX_ATTEMPTS && agent_start_helper(self)) {
          self->cb.status(self->user_data, _("Authentication failed, please try again."), true);
        } else {
          agent_finish_active(self, REQUEST_FAILED);
          agent_start_next(self);
        }
        return;
    }
  }
}

void polkit_agent_respond(polkit_agent_t* self, const char* response) {
  if (self == NULL || !self->active || self->helper == NULL || response == NULL) {
    return;
  }
  if (!polkit_helper_respond(self->helper, response)) {
    LOG_WARN("failed to send the response to the helper");
  }
}

void polkit_agent_cancel(polkit_agent_t* self) {
  if (self == NULL || !self->active) {
    return;
  }
  LOG_INFO("authentication cancelled by the user");

  // The next queued request is started by polkit_agent_process(), since this function is
  // typically called while the dialog is being closed.
  agent_finish_active(self, REQUEST_CANCELLED);
}

void polkit_agent_process(polkit_agent_t* self) {
  if (self == NULL) {
    return;
  }
  agent_start_next(self);
  agent_dispatch_pending(self);
}
