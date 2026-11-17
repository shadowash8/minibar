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

#include <system/performance_profile.h>

#include <dbus/dbus.h>
#include <stdlib.h>
#include <string.h>

#include <base/fd_watch.h>
#include <base/throttle.h>
#include <base/time_utils.h>
#include <base/wake.h>

#define LOG_MODULE "performance_profile"
#define LOG_ENABLE_DBG 0
#include <base/log.h>

static const char* PPD_BUS_NAME = "net.hadess.PowerProfiles";
static const char* PPD_OBJECT_PATH = "/net/hadess/PowerProfiles";
static const char* PPD_IFACE = "net.hadess.PowerProfiles";

// Signals that are needed for tracking the state of the daemon.
static const char* const MATCH_RULES[] = {
    "type='signal',sender='net.hadess.PowerProfiles',path='/net/hadess/PowerProfiles',"
    "interface='org.freedesktop.DBus.Properties',member='PropertiesChanged'",
    "type='signal',sender='org.freedesktop.DBus',interface='org.freedesktop.DBus',"
    "member='NameOwnerChanged',arg0='net.hadess.PowerProfiles'",
};
#define NUM_MATCH_RULES ((int)(sizeof(MATCH_RULES) / sizeof(MATCH_RULES[0])))

#define PENDING_CHECK_MS 250    // Time between checks of the connection while a call is pending.
#define RETRY_INTERVAL_MS 5000  // Time between attempts to connect to the system bus.

// The D-Bus profile names, indexed by performance_profile_level_t.
static const char* const PROFILE_NAMES[PERFORMANCE_PROFILE_COUNT] = {
    [PERFORMANCE_PROFILE_PERFORMANCE] = "performance",
    [PERFORMANCE_PROFILE_BALANCED] = "balanced",
    [PERFORMANCE_PROFILE_POWER_SAVER] = "power-saver",
};

struct performance_profile_s {
  int ref_count;

  DBusConnection* conn;
  int watch_fd;  // The watched connection file descriptor (-1 if none).
  throttle_t retry;
  bool query_needed;   // The state has changed and must be queried (with GetAll).
  bool query_pending;  // A GetAll call is waiting for a reply.
  int num_pending;     // Number of method calls that are waiting for a reply.
  performance_profile_state_t state;
};

// All controllers share a single instance (and thus a single D-Bus connection).
static performance_profile_t* s_instance;

static void on_query_reply(DBusPendingCall* pending, void* user_data);

//-------------------------------------------------------------------------------------------------
// D-Bus message parsing.
//-------------------------------------------------------------------------------------------------

static performance_profile_level_t profile_from_name(const char* name) {
  for (int level = PERFORMANCE_PROFILE_PERFORMANCE; level < PERFORMANCE_PROFILE_COUNT; ++level) {
    if (PROFILE_NAMES[level] != NULL && strcmp(name, PROFILE_NAMES[level]) == 0) {
      return (performance_profile_level_t)level;
    }
  }
  return PERFORMANCE_PROFILE_UNKNOWN;
}

// Parse the Profiles property, aa{sv}. The iterator shall point at the outer array.
static void parse_profiles(DBusMessageIter* array, performance_profile_state_t* state) {
  if (dbus_message_iter_get_arg_type(array) != DBUS_TYPE_ARRAY) {
    return;
  }

  DBusMessageIter profiles;
  dbus_message_iter_recurse(array, &profiles);
  for (; dbus_message_iter_get_arg_type(&profiles) == DBUS_TYPE_ARRAY;
       dbus_message_iter_next(&profiles)) {
    DBusMessageIter dict;
    dbus_message_iter_recurse(&profiles, &dict);
    for (; dbus_message_iter_get_arg_type(&dict) == DBUS_TYPE_DICT_ENTRY;
         dbus_message_iter_next(&dict)) {
      DBusMessageIter entry;
      dbus_message_iter_recurse(&dict, &entry);
      if (dbus_message_iter_get_arg_type(&entry) != DBUS_TYPE_STRING) {
        continue;
      }
      const char* key = NULL;
      dbus_message_iter_get_basic(&entry, (void*)&key);
      if (!dbus_message_iter_next(&entry) ||
          dbus_message_iter_get_arg_type(&entry) != DBUS_TYPE_VARIANT) {
        continue;
      }
      DBusMessageIter value;
      dbus_message_iter_recurse(&entry, &value);
      if (strcmp(key, "Profile") == 0 &&
          dbus_message_iter_get_arg_type(&value) == DBUS_TYPE_STRING) {
        const char* name = NULL;
        dbus_message_iter_get_basic(&value, (void*)&name);
        const performance_profile_level_t level = profile_from_name(name);
        if (level != PERFORMANCE_PROFILE_UNKNOWN) {
          state->supported[level] = true;
        }
      }
    }
  }
}

// Parse the reply of GetAll, a{sv}. Returns true if the properties were found.
static bool parse_state(DBusMessage* reply, performance_profile_state_t* state) {
  if (!dbus_message_has_signature(reply, "a{sv}")) {
    return false;
  }

  DBusMessageIter args;
  if (!dbus_message_iter_init(reply, &args) ||
      dbus_message_iter_get_arg_type(&args) != DBUS_TYPE_ARRAY) {
    return false;
  }

  performance_profile_state_t new_state = {.available = true,
                                           .active = PERFORMANCE_PROFILE_UNKNOWN};
  bool have_active = false;
  bool have_profiles = false;

  DBusMessageIter dict;
  dbus_message_iter_recurse(&args, &dict);
  for (; dbus_message_iter_get_arg_type(&dict) == DBUS_TYPE_DICT_ENTRY;
       dbus_message_iter_next(&dict)) {
    DBusMessageIter entry;
    dbus_message_iter_recurse(&dict, &entry);
    if (dbus_message_iter_get_arg_type(&entry) != DBUS_TYPE_STRING) {
      continue;
    }
    const char* key = NULL;
    dbus_message_iter_get_basic(&entry, (void*)&key);
    if (!dbus_message_iter_next(&entry) ||
        dbus_message_iter_get_arg_type(&entry) != DBUS_TYPE_VARIANT) {
      continue;
    }
    DBusMessageIter value;
    dbus_message_iter_recurse(&entry, &value);
    const int type = dbus_message_iter_get_arg_type(&value);

    if (strcmp(key, "ActiveProfile") == 0 && type == DBUS_TYPE_STRING) {
      const char* name = NULL;
      dbus_message_iter_get_basic(&value, (void*)&name);
      new_state.active = profile_from_name(name);
      have_active = true;
    } else if (strcmp(key, "Profiles") == 0 && type == DBUS_TYPE_ARRAY) {
      parse_profiles(&value, &new_state);
      have_profiles = true;
    }
  }

  if (!have_active || !have_profiles) {
    return false;
  }

  *state = new_state;
  return true;
}

//-------------------------------------------------------------------------------------------------
// Connection handling.
//-------------------------------------------------------------------------------------------------

static void request_query(performance_profile_t* self) {
  if (self->conn == NULL || self->query_pending) {
    return;
  }

  DBusMessage* msg = dbus_message_new_method_call(
      PPD_BUS_NAME, PPD_OBJECT_PATH, DBUS_INTERFACE_PROPERTIES, "GetAll");
  if (msg == NULL) {
    return;
  }

  const char* iface = PPD_IFACE;
  DBusMessageIter args;
  dbus_message_iter_init_append(msg, &args);
  if (!dbus_message_iter_append_basic(&args, DBUS_TYPE_STRING, (const void*)&iface)) {
    dbus_message_unref(msg);
    return;
  }

  DBusPendingCall* pending = NULL;
  dbus_message_set_auto_start(msg, FALSE);
  if (dbus_connection_send_with_reply(self->conn, msg, &pending, DBUS_TIMEOUT_USE_DEFAULT) &&
      pending != NULL) {
    if (dbus_pending_call_set_notify(pending, on_query_reply, NULL, NULL) != FALSE) {
      self->query_needed = false;
      self->query_pending = true;
      ++self->num_pending;
      // Send the call right away (the connection is only serviced when there is something to
      // read).
      dbus_connection_flush(self->conn);
    }
    dbus_pending_call_unref(pending);
  }
  dbus_message_unref(msg);
}

static void disconnect_bus(performance_profile_t* self) {
  if (self->watch_fd >= 0) {
    fd_watch_remove(self->watch_fd);
    self->watch_fd = -1;
  }
  if (self->conn == NULL) {
    return;
  }
  // Note: The message filter is removed when the connection is finalized.
  dbus_connection_close(self->conn);
  dbus_connection_unref(self->conn);
  self->conn = NULL;
  self->query_needed = false;
  self->query_pending = false;
  self->num_pending = 0;
  self->state = (performance_profile_state_t){0};
}

// Receive and handle incoming messages without blocking, and query the state if it has changed.
static void service_connection(performance_profile_t* self, uint64_t now_ms) {
  if (self->conn == NULL) {
    return;
  }
  if (!dbus_connection_read_write(self->conn, 0)) {
    LOG_WARN("disconnected from the system bus");
    disconnect_bus(self);
    throttle_restart(&self->retry, now_ms);
    return;
  }
  while (dbus_connection_dispatch(self->conn) == DBUS_DISPATCH_DATA_REMAINS) {
  }

  // The daemon is never polled: The state is only queried when a signal says that it has changed.
  if (self->query_needed && !self->query_pending) {
    request_query(self);
  }
}

// Called by the main loop when the connection is readable.
static void on_bus_readable(void* user_data) {
  service_connection((performance_profile_t*)user_data, time_now_ms());
}

// Called for every message that is received. The state is queried again when the daemon reports
// that a property has changed, and when the daemon appears or disappears.
static DBusHandlerResult on_message(DBusConnection* conn, DBusMessage* msg, void* user_data) {
  (void)conn;
  performance_profile_t* self = (performance_profile_t*)user_data;
  if (dbus_message_is_signal(msg, DBUS_INTERFACE_PROPERTIES, "PropertiesChanged") ||
      dbus_message_is_signal(msg, DBUS_INTERFACE_DBUS, "NameOwnerChanged")) {
    self->query_needed = true;
  }
  return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
}

static void connect_bus(performance_profile_t* self) {
  // Use a private connection, so that other users of the shared system bus connection are not
  // affected by our message dispatch.
  DBusError err;
  dbus_error_init(&err);
  self->conn = dbus_bus_get_private(DBUS_BUS_SYSTEM, &err);
  if (self->conn == NULL) {
    LOG_DBG("failed to connect to the system bus: %s", err.message);
    dbus_error_free(&err);
    return;
  }
  dbus_connection_set_exit_on_disconnect(self->conn, FALSE);

  if (!dbus_connection_add_filter(self->conn, on_message, self, NULL)) {
    disconnect_bus(self);
    return;
  }
  for (int i = 0; i < NUM_MATCH_RULES; ++i) {
    // No error is requested, so that the call does not block.
    dbus_bus_add_match(self->conn, MATCH_RULES[i], NULL);
  }

  // Let the main loop call us when there are incoming messages.
  int fd = -1;
  if (dbus_connection_get_unix_fd(self->conn, &fd) && fd >= 0) {
    fd_watch_add(fd, on_bus_readable, self);
    self->watch_fd = fd;
  }

  // Get the initial state. After this the state is only queried when the daemon signals a change.
  request_query(self);
}

//-------------------------------------------------------------------------------------------------
// Replies.
//-------------------------------------------------------------------------------------------------

static void on_query_reply(DBusPendingCall* pending, void* user_data) {
  (void)user_data;
  performance_profile_t* self = s_instance;
  DBusMessage* reply = dbus_pending_call_steal_reply(pending);
  if (self != NULL) {
    self->query_pending = false;
    if (self->num_pending > 0) {
      --self->num_pending;
    }
    performance_profile_state_t state;
    if (reply != NULL && parse_state(reply, &state)) {
      self->state = state;
    } else {
      LOG_DBG("failed to query the performance profile");
      self->state = (performance_profile_state_t){0};
    }
  }
  if (reply != NULL) {
    dbus_message_unref(reply);
  }
}

static void on_set_reply(DBusPendingCall* pending, void* user_data) {
  (void)user_data;
  if (s_instance != NULL && s_instance->num_pending > 0) {
    --s_instance->num_pending;
  }
  DBusMessage* reply = dbus_pending_call_steal_reply(pending);
  if (reply != NULL) {
    if (dbus_message_get_type(reply) == DBUS_MESSAGE_TYPE_ERROR) {
      LOG_WARN("failed to set the performance profile: %s", dbus_message_get_error_name(reply));
    }
    dbus_message_unref(reply);
  }
}

//-------------------------------------------------------------------------------------------------
// Public API.
//-------------------------------------------------------------------------------------------------

performance_profile_t* performance_profile_create(void) {
  if (s_instance == NULL) {
    s_instance = (performance_profile_t*)calloc(1, sizeof(performance_profile_t));
    if (s_instance == NULL) {
      return NULL;
    }
    throttle_init(&s_instance->retry, RETRY_INTERVAL_MS);
    s_instance->watch_fd = -1;
  }
  ++s_instance->ref_count;
  return s_instance;
}

void performance_profile_destroy(performance_profile_t* self) {
  if (self == NULL || --self->ref_count > 0) {
    return;
  }
  // Pending calls may complete (as failed) when the connection is closed.
  s_instance = NULL;
  disconnect_bus(self);
  free(self);
}

void performance_profile_update(performance_profile_t* self, uint64_t now_ms) {
  if (self == NULL) {
    return;
  }

  // Incoming messages are handled when the connection is readable (see on_bus_readable()). Here we
  // only handle what is driven by time, and ask to be called again when the next thing is due.
  if (self->conn == NULL) {
    if (throttle_ready(&self->retry, now_ms)) {
      connect_bus(self);
    }
    if (self->conn == NULL) {
      wake_at(self->retry.next_ms);
    }
  } else if (self->num_pending > 0) {
    // A call that is never answered only times out when the connection is serviced.
    service_connection(self, now_ms);
    wake_at(now_ms + PENDING_CHECK_MS);
  }
}

const performance_profile_state_t* performance_profile_get_state(
    const performance_profile_t* self) {
  return &self->state;
}

bool performance_profile_set_active(performance_profile_t* self,
                                    performance_profile_level_t level) {
  if (self == NULL || !self->state.available || level <= PERFORMANCE_PROFILE_UNKNOWN ||
      level >= PERFORMANCE_PROFILE_COUNT || !self->state.supported[level] ||
      PROFILE_NAMES[level] == NULL || self->conn == NULL) {
    return false;
  }

  DBusMessage* msg =
      dbus_message_new_method_call(PPD_BUS_NAME, PPD_OBJECT_PATH, DBUS_INTERFACE_PROPERTIES, "Set");
  if (msg == NULL) {
    return false;
  }

  const char* iface = PPD_IFACE;
  const char* prop = "ActiveProfile";
  const char* value = PROFILE_NAMES[level];
  DBusMessageIter args;
  DBusMessageIter variant;
  dbus_message_iter_init_append(msg, &args);
  if (!dbus_message_iter_append_basic(&args, DBUS_TYPE_STRING, (const void*)&iface) ||
      !dbus_message_iter_append_basic(&args, DBUS_TYPE_STRING, (const void*)&prop) ||
      !dbus_message_iter_open_container(&args, DBUS_TYPE_VARIANT, "s", &variant) ||
      !dbus_message_iter_append_basic(&variant, DBUS_TYPE_STRING, (const void*)&value) ||
      !dbus_message_iter_close_container(&args, &variant)) {
    dbus_message_unref(msg);
    return false;
  }

  DBusPendingCall* pending = NULL;
  dbus_message_set_auto_start(msg, FALSE);
  bool ok = false;
  if (dbus_connection_send_with_reply(self->conn, msg, &pending, DBUS_TIMEOUT_USE_DEFAULT) &&
      pending != NULL) {
    ok = dbus_pending_call_set_notify(pending, on_set_reply, NULL, NULL) != FALSE;
    dbus_pending_call_unref(pending);
  }
  dbus_message_unref(msg);

  if (ok) {
    ++self->num_pending;
    dbus_connection_flush(self->conn);

    // Update the cached state optimistically. The daemon confirms the change with a signal.
    self->state.active = level;
  }
  return ok;
}
