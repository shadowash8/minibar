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

#include <base/throttle.h>

#define LOG_MODULE "performance_profile"
#define LOG_ENABLE_DBG 0
#include <base/log.h>

static const char* PPD_BUS_NAME = "net.hadess.PowerProfiles";
static const char* PPD_OBJECT_PATH = "/net/hadess/PowerProfiles";
static const char* PPD_IFACE = "net.hadess.PowerProfiles";

#define POLL_INTERVAL_MS 250    // Time between performance profile polls when idle.
#define RETRY_INTERVAL_MS 5000  // Time between attempts to connect and query the daemon.

// The D-Bus profile names, indexed by performance_profile_level_t.
static const char* const PROFILE_NAMES[PERFORMANCE_PROFILE_COUNT] = {
    [PERFORMANCE_PROFILE_PERFORMANCE] = "performance",
    [PERFORMANCE_PROFILE_BALANCED] = "balanced",
    [PERFORMANCE_PROFILE_POWER_SAVER] = "power-saver",
};

struct performance_profile_s {
  int ref_count;

  DBusConnection* conn;
  throttle_t retry;
  throttle_t poll;
  throttle_t pump;
  bool query_pending;        // A GetAll call is waiting for a reply.
  uint64_t active_until_ms;  // The connection is checked on every update until this time.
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

static void request_query(performance_profile_t* self, uint64_t now_ms) {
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
      self->query_pending = true;
      self->active_until_ms = now_ms + POLL_INTERVAL_MS;
    }
    dbus_pending_call_unref(pending);
  }
  dbus_message_unref(msg);
}

static void disconnect_bus(performance_profile_t* self) {
  if (self->conn == NULL) {
    return;
  }
  dbus_connection_close(self->conn);
  dbus_connection_unref(self->conn);
  self->conn = NULL;
  self->query_pending = false;
  self->active_until_ms = 0;
  self->state = (performance_profile_state_t){0};
}

static void connect_bus(performance_profile_t* self, uint64_t now_ms) {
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

  request_query(self, now_ms);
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
    throttle_init(&s_instance->poll, POLL_INTERVAL_MS);
    throttle_init(&s_instance->pump, POLL_INTERVAL_MS);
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

  // Profile changes are rare, so the daemon is only polled a few times per second. While we are
  // waiting for a reply the connection is checked on every update, so that the state is refreshed
  // quickly.
  if (self->query_pending) {
    self->active_until_ms = now_ms + POLL_INTERVAL_MS;
  }
  if (now_ms >= self->active_until_ms && !throttle_ready(&self->pump, now_ms)) {
    return;
  }

  if (self->conn == NULL) {
    if (throttle_ready(&self->retry, now_ms)) {
      connect_bus(self, now_ms);
    }
  } else if (!dbus_connection_read_write(self->conn, 0)) {
    LOG_WARN("disconnected from the system bus");
    disconnect_bus(self);
    throttle_restart(&self->retry, now_ms);
  } else {
    while (dbus_connection_dispatch(self->conn) == DBUS_DISPATCH_DATA_REMAINS) {
    }
  }

  if (self->conn == NULL || self->query_pending) {
    return;
  }

  if (self->state.available) {
    if (throttle_ready(&self->poll, now_ms)) {
      request_query(self, now_ms);
    }
  } else if (throttle_ready(&self->retry, now_ms)) {
    request_query(self, now_ms);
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
    // Update the cached state optimistically. The next poll confirms the change.
    self->state.active = level;
  }
  return ok;
}
