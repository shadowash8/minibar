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
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <unistd.h>

#include <base/fd_watch.h>
#include <base/i18n.h>
#include <base/time_utils.h>
#include <polkit/polkit_helper.h>
#include <system/dbus_source.h>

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

// Timeout for D-Bus method calls (milliseconds).
static const int DBUS_CALL_TIMEOUT = 5000;

// Time between attempts to connect to the system bus (milliseconds).
static const uint32_t RECONNECT_INTERVAL_MS = 5000;

// Number of authentication attempts before giving up.
static const int MAX_ATTEMPTS = 3;

// The longest logind session object path that is kept during the setup.
#define SESSION_PATH_SIZE 256

// The steps of the asynchronous setup (see start_init()).
typedef enum {
  INIT_NONE,
  INIT_SESSION,
  INIT_SESSION_ID,
  INIT_REGISTER,
  INIT_OWNER,
} init_step_t;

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
  dbus_source_t bus;
  char* session_id;
  char* authority_owner;  // Unique bus name of the polkit authority.
  bool registered;        // The agent is registered with the authority.
  init_step_t init_step;  // The setup call that is pending.
  char session_path[SESSION_PATH_SIZE];

  polkit_agent_callbacks_t cb;
  void* user_data;

  request_t* queue;  // FIFO; the head is the active request when `active` is true.
  bool active;
  polkit_helper_t* helper;
  int attempts;

  bool destroying;
  int helper_watch_fd;  // The watched helper file descriptor (-1 if none).
};

static void agent_dispatch_helper(polkit_agent_t* self);
static void agent_drop_requests(polkit_agent_t* self, bool reply);

static DBusHandlerResult agent_handle_message(DBusConnection* conn,
                                              DBusMessage* msg,
                                              void* user_data);

static const DBusObjectPathVTable AGENT_VTABLE = {
    .message_function = &agent_handle_message,
};

//-------------------------------------------------------------------------------------------------
// Event sources (see base/fd_watch.h).
//-------------------------------------------------------------------------------------------------

static void on_helper_readable(void* user_data) {
  agent_dispatch_helper((polkit_agent_t*)user_data);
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

// Parse a string that is wrapped in a variant (e.g. a Properties.Get reply).
static char* parse_string_variant(DBusMessage* reply) {
  DBusMessageIter iter;
  DBusMessageIter variant;
  if (!dbus_message_iter_init(reply, &iter) ||
      dbus_message_iter_get_arg_type(&iter) != DBUS_TYPE_VARIANT) {
    return NULL;
  }
  dbus_message_iter_recurse(&iter, &variant);
  const char* value = NULL;
  if (!dbus_source_variant_get_string(&variant, &value)) {
    return NULL;
  }
  return strdup(value);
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

static void on_init_reply(DBusPendingCall* pending, void* user_data);

// Register the agent once the session is known.
static bool send_register_agent(polkit_agent_t* self) {
  if (self->session_id == NULL) {
    return false;
  }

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
  if (!append_session_subject(&args, self->session_id) ||
      !dbus_message_iter_append_basic(&args, DBUS_TYPE_STRING, (const void*)&locale) ||
      !dbus_message_iter_append_basic(&args, DBUS_TYPE_STRING, (const void*)&AGENT_PATH)) {
    dbus_message_unref(msg);
    return false;
  }

  self->init_step = INIT_REGISTER;
  return dbus_source_call(&self->bus, msg, DBUS_CALL_TIMEOUT, on_init_reply, self, NULL);
}

static bool send_get_name_owner(polkit_agent_t* self) {
  DBusMessage* msg = dbus_message_new_method_call(
      "org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus", "GetNameOwner");
  if (msg == NULL) {
    return false;
  }

  const char* name = POLKIT_BUS_NAME;
  if (!dbus_message_append_args(msg, DBUS_TYPE_STRING, &name, DBUS_TYPE_INVALID)) {
    dbus_message_unref(msg);
    return false;
  }

  self->init_step = INIT_OWNER;
  return dbus_source_call(&self->bus, msg, DBUS_CALL_TIMEOUT, on_init_reply, self, NULL);
}

static bool send_get_session_id(polkit_agent_t* self) {
  DBusMessage* msg = dbus_source_properties_get("org.freedesktop.login1",
                                                self->session_path,
                                                "org.freedesktop.login1.Session",
                                                "Id");
  if (msg == NULL) {
    return false;
  }

  self->init_step = INIT_SESSION_ID;
  return dbus_source_call(&self->bus, msg, DBUS_CALL_TIMEOUT, on_init_reply, self, NULL);
}

// Determine the logind session ID that the agent should be registered for.
static bool send_get_session(polkit_agent_t* self) {
  // The "auto" session is the session of the caller, or the user's display session if the caller
  // does not belong to a session (e.g. when started from a systemd user service). This matches
  // how polkit resolves the session of a process.
  DBusMessage* msg = dbus_message_new_method_call("org.freedesktop.login1",
                                                  "/org/freedesktop/login1",
                                                  "org.freedesktop.login1.Manager",
                                                  "GetSession");
  if (msg == NULL) {
    return false;
  }

  const char* session = "auto";
  if (!dbus_message_append_args(msg, DBUS_TYPE_STRING, &session, DBUS_TYPE_INVALID)) {
    dbus_message_unref(msg);
    return false;
  }

  self->init_step = INIT_SESSION;
  return dbus_source_call(&self->bus, msg, DBUS_CALL_TIMEOUT, on_init_reply, self, NULL);
}

// Fall back to the session that is in the environment when logind can not tell us.
static bool use_env_session(polkit_agent_t* self) {
  const char* env = getenv("XDG_SESSION_ID");
  if (env == NULL || env[0] == '\0') {
    return false;
  }

  char* session_id = strdup(env);
  if (session_id == NULL) {
    return false;
  }

  free(self->session_id);
  self->session_id = session_id;
  return send_register_agent(self);
}

static void on_init_reply(DBusPendingCall* pending, void* user_data) {
  polkit_agent_t* self = (polkit_agent_t*)user_data;
  DBusMessage* reply = pending != NULL ? dbus_pending_call_steal_reply(pending) : NULL;
  const init_step_t step = self->init_step;
  self->init_step = INIT_NONE;

  if (self->bus.conn == NULL) {
    // The connection was closed. The setup is restarted on the next connection.
  } else if (reply == NULL || dbus_message_get_type(reply) == DBUS_MESSAGE_TYPE_ERROR) {
    dbus_source_log_reply_error(reply, "polkit agent setup");
    if (step == INIT_SESSION || step == INIT_SESSION_ID) {
      if (!use_env_session(self)) {
        LOG_WARN("unable to determine the login session; polkit agent disabled");
      }
    } else if (step == INIT_REGISTER) {
      LOG_WARN("failed to register as polkit authentication agent for session %s",
               self->session_id != NULL ? self->session_id : "(unknown)");
      free(self->session_id);
      self->session_id = NULL;  // Do not unregister.
    } else if (step == INIT_OWNER) {
      LOG_WARN("unable to determine the polkit authority owner");
    }
  } else if (step == INIT_SESSION) {
    const char* path = NULL;
    if (dbus_message_get_args(reply, NULL, DBUS_TYPE_OBJECT_PATH, &path, DBUS_TYPE_INVALID) &&
        path != NULL && strlen(path) < sizeof(self->session_path)) {
      snprintf(self->session_path, sizeof(self->session_path), "%s", path);
      // Note: A send failure runs on_init_reply() for INIT_SESSION_ID synchronously, which may
      // already have started the fallback.
      if (!send_get_session_id(self) && self->init_step == INIT_NONE &&
          !use_env_session(self)) {
        LOG_WARN("unable to determine the login session; polkit agent disabled");
      }
    } else if (!use_env_session(self)) {
      LOG_WARN("unable to determine the login session; polkit agent disabled");
    }
  } else if (step == INIT_SESSION_ID) {
    char* session_id = parse_string_variant(reply);
    if (session_id != NULL) {
      free(self->session_id);
      self->session_id = session_id;
      if (!send_register_agent(self)) {
        LOG_WARN("failed to register as polkit authentication agent for session %s",
                 self->session_id != NULL ? self->session_id : "(unknown)");
      }
    } else if (!use_env_session(self)) {
      LOG_WARN("unable to determine the login session; polkit agent disabled");
    }
  } else if (step == INIT_REGISTER) {
    self->registered = true;
    LOG_INFO("registered as polkit authentication agent for session %s", self->session_id);
    if (!send_get_name_owner(self)) {
      LOG_WARN("unable to determine the polkit authority owner");
    }
  } else if (step == INIT_OWNER) {
    const char* owner = NULL;
    if (dbus_message_get_args(reply, NULL, DBUS_TYPE_STRING, &owner, DBUS_TYPE_INVALID) &&
        owner != NULL) {
      free(self->authority_owner);
      self->authority_owner = strdup(owner);
      if (self->authority_owner == NULL) {
        LOG_WARN("unable to determine the polkit authority owner");
      }
    } else {
      LOG_WARN("unable to determine the polkit authority owner");
    }
  }

  if (reply != NULL) {
    dbus_message_unref(reply);
  }
}

static void start_init(polkit_agent_t* self) {
  self->init_step = INIT_NONE;
  self->registered = false;
  free(self->authority_owner);
  self->authority_owner = NULL;
  free(self->session_id);
  self->session_id = NULL;
  self->session_path[0] = '\0';

  if (!send_get_session(self)) {
    LOG_WARN("unable to start the polkit agent setup");
  }
}

static void send_unregister_agent(polkit_agent_t* self) {
  DBusMessage* msg = dbus_message_new_method_call(POLKIT_BUS_NAME,
                                                  POLKIT_AUTHORITY_PATH,
                                                  POLKIT_AUTHORITY_IFACE,
                                                  "UnregisterAuthenticationAgent");
  if (msg == NULL) {
    return;
  }

  DBusMessageIter args;
  dbus_message_iter_init_append(msg, &args);
  if (!append_session_subject(&args, self->session_id) ||
      !dbus_message_iter_append_basic(&args, DBUS_TYPE_STRING, (const void*)&AGENT_PATH)) {
    dbus_message_unref(msg);
    return;
  }

  if (!dbus_source_send(&self->bus, msg)) {
    LOG_WARN("failed to unregister as polkit authentication agent");
  }
}

static void send_reply(DBusConnection* conn, DBusMessage* reply) {
  if (reply == NULL) {
    return;
  }
  if (conn == NULL) {
    dbus_message_unref(reply);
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
      reply_empty(self->bus.conn, req->msg);
      break;
    case REQUEST_CANCELLED:
      reply_error(self->bus.conn, req->msg, ERROR_CANCELLED, "Authentication was cancelled");
      break;
    case REQUEST_FAILED:
    default:
      reply_failed(self->bus.conn, req->msg);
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
    reply_failed(self->bus.conn, msg);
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
    reply_failed(self->bus.conn, msg);
    return;
  }

  const struct passwd* pw = getpwuid(uid);
  if (pw == NULL || pw->pw_name == NULL) {
    reply_failed(self->bus.conn, msg);
    return;
  }

  request_t* req = (request_t*)calloc(1, sizeof(request_t));
  if (req == NULL) {
    reply_failed(self->bus.conn, msg);
    return;
  }
  req->cookie = strdup(cookie);
  req->message = strdup(message);
  req->username = strdup(pw->pw_name);
  if (req->cookie == NULL || req->message == NULL || req->username == NULL) {
    request_free(req);
    reply_failed(self->bus.conn, msg);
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
    reply_failed(self->bus.conn, msg);
    return;
  }
  reply_empty(self->bus.conn, msg);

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
    reply_error(self->bus.conn, msg, DBUS_ERROR_ACCESS_DENIED, "Access denied");
    return DBUS_HANDLER_RESULT_HANDLED;
  }

  if (is_begin) {
    handle_begin_authentication(self, msg);
  } else {
    handle_cancel_authentication(self, msg);
  }
  return DBUS_HANDLER_RESULT_HANDLED;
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
// Connection handling (see system/dbus_source.h).
//-------------------------------------------------------------------------------------------------

// The agent only handles the method calls that are sent to its object path.
static DBusHandlerResult on_message(DBusConnection* conn, DBusMessage* msg, void* user_data) {
  (void)conn;
  (void)msg;
  (void)user_data;
  return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
}

static void on_connected(void* user_data) {
  polkit_agent_t* self = (polkit_agent_t*)user_data;

  if (!dbus_connection_register_object_path(self->bus.conn, AGENT_PATH, &AGENT_VTABLE, self)) {
    LOG_ERR("failed to register the polkit agent object");
    return;
  }

  // The session and the authority are resolved asynchronously.
  start_init(self);
}

static void on_disconnected(void* user_data) {
  polkit_agent_t* self = (polkit_agent_t*)user_data;

  if (!self->destroying) {
    LOG_WARN("disconnected from the system bus; polkit agent disabled");
  }

  // Drop all requests (they can not be replied to anyway).
  const bool was_active = self->active;
  agent_drop_requests(self, false);
  self->registered = false;
  self->init_step = INIT_NONE;
  free(self->session_id);
  self->session_id = NULL;
  free(self->authority_owner);
  self->authority_owner = NULL;
  if (was_active) {
    self->cb.close(self->user_data);
  }
}

static const dbus_source_desc_t BUS_DESC = {
    .bus_type = DBUS_BUS_SYSTEM,
    .filter = on_message,
    .on_connected = on_connected,
    .on_disconnected = on_disconnected,
    .retry_interval_ms = RECONNECT_INTERVAL_MS,
};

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
  self->helper_watch_fd = -1;
  dbus_source_init(&self->bus, &BUS_DESC, self);

  // Connect now, so that a missing system bus is reported to the caller. The rest of the setup
  // runs asynchronously once the main loop is running.
  dbus_source_update(&self->bus, time_now_ms());
  if (self->bus.conn == NULL) {
    LOG_WARN("failed to connect to the system bus");
    polkit_agent_destroy(self);
    return NULL;
  }

  return self;
}

void polkit_agent_destroy(polkit_agent_t* self) {
  if (self == NULL) {
    return;
  }

  agent_drop_requests(self, self->bus.conn != NULL);

  if (self->bus.conn != NULL && self->registered && self->session_id != NULL) {
    send_unregister_agent(self);
  }

  // The object path registration is owned by the connection.
  self->destroying = true;
  dbus_source_close(&self->bus);

  free(self->session_id);
  free(self->authority_owner);
  free(self);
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
  dbus_source_update(&self->bus, time_now_ms());
  agent_start_next(self);
}
