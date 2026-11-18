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

#include <notify/notify_server.h>

#include <dbus/dbus.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include <base/time_utils.h>
#include <notify/notify_store.h>
#include <system/dbus_source.h>

#define LOG_MODULE "notify_server"
#define LOG_ENABLE_DBG 0
#include <base/log.h>

#define RECONNECT_INTERVAL_MS 5000  // Time between attempts to connect to the session bus (ms).

static const char* NOTIFY_BUS_NAME = "org.freedesktop.Notifications";
static const char* NOTIFY_PATH = "/org/freedesktop/Notifications";
static const char* NOTIFY_IFACE = "org.freedesktop.Notifications";
static const char* INTROSPECTABLE_IFACE = "org.freedesktop.DBus.Introspectable";

static const char* INTROSPECTION_XML = DBUS_INTROSPECT_1_0_XML_DOCTYPE_DECL_NODE
    "<node>\n"
    " <interface name=\"org.freedesktop.Notifications\">\n"
    "  <method name=\"GetCapabilities\">\n"
    "   <arg direction=\"out\" name=\"capabilities\" type=\"as\"/>\n"
    "  </method>\n"
    "  <method name=\"Notify\">\n"
    "   <arg direction=\"in\" name=\"app_name\" type=\"s\"/>\n"
    "   <arg direction=\"in\" name=\"replaces_id\" type=\"u\"/>\n"
    "   <arg direction=\"in\" name=\"app_icon\" type=\"s\"/>\n"
    "   <arg direction=\"in\" name=\"summary\" type=\"s\"/>\n"
    "   <arg direction=\"in\" name=\"body\" type=\"s\"/>\n"
    "   <arg direction=\"in\" name=\"actions\" type=\"as\"/>\n"
    "   <arg direction=\"in\" name=\"hints\" type=\"a{sv}\"/>\n"
    "   <arg direction=\"in\" name=\"expire_timeout\" type=\"i\"/>\n"
    "   <arg direction=\"out\" name=\"id\" type=\"u\"/>\n"
    "  </method>\n"
    "  <method name=\"CloseNotification\">\n"
    "   <arg direction=\"in\" name=\"id\" type=\"u\"/>\n"
    "  </method>\n"
    "  <method name=\"GetServerInformation\">\n"
    "   <arg direction=\"out\" name=\"name\" type=\"s\"/>\n"
    "   <arg direction=\"out\" name=\"vendor\" type=\"s\"/>\n"
    "   <arg direction=\"out\" name=\"version\" type=\"s\"/>\n"
    "   <arg direction=\"out\" name=\"spec_version\" type=\"s\"/>\n"
    "  </method>\n"
    "  <signal name=\"NotificationClosed\">\n"
    "   <arg name=\"id\" type=\"u\"/>\n"
    "   <arg name=\"reason\" type=\"u\"/>\n"
    "  </signal>\n"
    "  <signal name=\"ActionInvoked\">\n"
    "   <arg name=\"id\" type=\"u\"/>\n"
    "   <arg name=\"action_key\" type=\"s\"/>\n"
    "  </signal>\n"
    " </interface>\n"
    " <interface name=\"org.freedesktop.DBus.Introspectable\">\n"
    "  <method name=\"Introspect\">\n"
    "   <arg direction=\"out\" name=\"xml_data\" type=\"s\"/>\n"
    "  </method>\n"
    " </interface>\n"
    "</node>\n";

struct notify_server_s {
  dbus_source_t bus;
  notify_store_t* store;
  bool object_registered;
  bool enabled;
  bool destroying;
};

static void send_message(notify_server_t* self, DBusMessage* msg) {
  if (msg == NULL) {
    return;
  }
  if (!dbus_source_send(&self->bus, msg)) {
    LOG_ERR("failed to send D-Bus message");
  }
}

static void reply_invalid_args(notify_server_t* self, DBusMessage* msg) {
  send_message(self, dbus_message_new_error(msg, DBUS_ERROR_INVALID_ARGS, "Invalid arguments"));
}

// Get the next string argument (the iterator must point at a string).
static const char* iter_get_string(DBusMessageIter* iter) {
  const char* str = NULL;
  dbus_message_iter_get_basic(iter, (void*)&str);
  dbus_message_iter_next(iter);
  return str;
}

// The hints of a notification that are used by the server.
typedef struct {
  enum notify_urgency_t urgency;
  const char* tag;  // Stack tag (NULL if none).
  bool transient;
  bool resident;
} hints_t;

// Get a boolean from a variant (the iterator must point at the variant).
static bool iter_get_variant_bool(DBusMessageIter* iter) {
  DBusMessageIter variant;
  dbus_message_iter_recurse(iter, &variant);
  dbus_bool_t value = FALSE;
  if (dbus_message_iter_get_arg_type(&variant) == DBUS_TYPE_BOOLEAN) {
    dbus_message_iter_get_basic(&variant, (void*)&value);
  }
  return value != FALSE;
}

// Parse the hints dictionary (the iterator must point at an a{sv} array).
static hints_t parse_hints(DBusMessageIter* iter) {
  hints_t hints = {.urgency = NOTIFY_URGENCY_NORMAL};
  DBusMessageIter dict;
  dbus_message_iter_recurse(iter, &dict);
  while (dbus_message_iter_get_arg_type(&dict) == DBUS_TYPE_DICT_ENTRY) {
    DBusMessageIter entry;
    dbus_message_iter_recurse(&dict, &entry);
    const char* key = iter_get_string(&entry);
    DBusMessageIter variant;
    dbus_message_iter_recurse(&entry, &variant);
    const int type = dbus_message_iter_get_arg_type(&variant);
    if (strcmp(key, "urgency") == 0 && type == DBUS_TYPE_BYTE) {
      uint8_t value = 0;
      dbus_message_iter_get_basic(&variant, (void*)&value);
      if (value <= NOTIFY_URGENCY_CRITICAL) {
        hints.urgency = (enum notify_urgency_t)value;
      }
    } else if (strcmp(key, "transient") == 0) {
      hints.transient = iter_get_variant_bool(&entry);
    } else if (strcmp(key, "resident") == 0) {
      hints.resident = iter_get_variant_bool(&entry);
    } else if ((strcmp(key, "x-canonical-private-synchronous") == 0 ||
                strcmp(key, "x-dunst-stack-tag") == 0) &&
               type == DBUS_TYPE_STRING) {
      hints.tag = iter_get_string(&variant);
    }
    dbus_message_iter_next(&dict);
  }
  return hints;
}

// Check whether the actions array (the iterator must point at an "as" array) has a "default"
// action. The array holds pairs of action keys and labels.
static bool has_default_action(DBusMessageIter* iter) {
  DBusMessageIter actions;
  dbus_message_iter_recurse(iter, &actions);
  while (dbus_message_iter_get_arg_type(&actions) == DBUS_TYPE_STRING) {
    const char* key = iter_get_string(&actions);
    if (strcmp(key, "default") == 0) {
      return true;
    }
    dbus_message_iter_next(&actions);  // Skip the label.
  }
  return false;
}

static void emit_notification_closed(notify_server_t* self,
                                     uint32_t id,
                                     enum notify_close_reason_t reason) {
  DBusMessage* signal = dbus_message_new_signal(NOTIFY_PATH, NOTIFY_IFACE, "NotificationClosed");
  if (signal != NULL) {
    dbus_uint32_t signal_id = id;
    dbus_uint32_t signal_reason = (dbus_uint32_t)reason;
    dbus_message_append_args(
        signal, DBUS_TYPE_UINT32, &signal_id, DBUS_TYPE_UINT32, &signal_reason, DBUS_TYPE_INVALID);
  }
  send_message(self, signal);
}

static void handle_notify(notify_server_t* self, DBusMessage* msg) {
  if (!dbus_message_has_signature(msg, "susssasa{sv}i")) {
    reply_invalid_args(self, msg);
    return;
  }

  DBusMessageIter iter;
  dbus_message_iter_init(msg, &iter);
  notify_info_t info = {.app_name = iter_get_string(&iter)};
  dbus_uint32_t replaces_id = 0;
  dbus_message_iter_get_basic(&iter, (void*)&replaces_id);
  dbus_message_iter_next(&iter);
  (void)iter_get_string(&iter);  // The application icon is not used.
  info.summary = iter_get_string(&iter);
  info.body = iter_get_string(&iter);
  info.has_default_action = has_default_action(&iter);
  dbus_message_iter_next(&iter);
  const hints_t hints = parse_hints(&iter);
  info.tag = hints.tag;
  info.urgency = hints.urgency;
  info.resident = hints.resident;

  LOG_DBG("notification from %s: %s", info.app_name, info.summary);

  // Transient notifications are not stored, since there are no popups to show them in. They are
  // reported as expired right away.
  dbus_uint32_t id = 0;
  if (hints.transient) {
    id = replaces_id != 0 ? replaces_id : notify_store_new_id(self->store);
  } else {
    id = notify_store_add(self->store, replaces_id, &info);
  }
  if (id == 0) {
    send_message(self, dbus_message_new_error(msg, DBUS_ERROR_NO_MEMORY, "Out of memory"));
    return;
  }

  DBusMessage* reply = dbus_message_new_method_return(msg);
  if (reply != NULL) {
    dbus_message_append_args(reply, DBUS_TYPE_UINT32, &id, DBUS_TYPE_INVALID);
  }
  send_message(self, reply);

  if (hints.transient && !notify_store_remove(self->store, id, NOTIFY_CLOSE_EXPIRED)) {
    emit_notification_closed(self, id, NOTIFY_CLOSE_EXPIRED);
  }
}

static void handle_close_notification(notify_server_t* self, DBusMessage* msg) {
  dbus_uint32_t id = 0;
  if (!dbus_message_get_args(msg, NULL, DBUS_TYPE_UINT32, &id, DBUS_TYPE_INVALID)) {
    reply_invalid_args(self, msg);
    return;
  }
  (void)notify_store_remove(self->store, id, NOTIFY_CLOSE_CLOSED);
  send_message(self, dbus_message_new_method_return(msg));
}

static void handle_get_capabilities(notify_server_t* self, DBusMessage* msg) {
  // Only plain text bodies and the "default" action are supported (no markup or icons), and
  // notifications are kept until they are dismissed.
  static const char* capabilities[] = {"actions", "body", "persistence"};
  const char** caps = capabilities;
  DBusMessage* reply = dbus_message_new_method_return(msg);
  if (reply != NULL) {
    dbus_message_append_args(reply,
                             DBUS_TYPE_ARRAY,
                             DBUS_TYPE_STRING,
                             &caps,
                             (int)(sizeof(capabilities) / sizeof(capabilities[0])),
                             DBUS_TYPE_INVALID);
  }
  send_message(self, reply);
}

static void handle_get_server_information(notify_server_t* self, DBusMessage* msg) {
  const char* name = "minibar";
  const char* vendor = "minibar";
  const char* version = NOTIFY_SERVER_VERSION;
  const char* spec_version = "1.2";
  DBusMessage* reply = dbus_message_new_method_return(msg);
  if (reply != NULL) {
    dbus_message_append_args(reply,
                             DBUS_TYPE_STRING,
                             &name,
                             DBUS_TYPE_STRING,
                             &vendor,
                             DBUS_TYPE_STRING,
                             &version,
                             DBUS_TYPE_STRING,
                             &spec_version,
                             DBUS_TYPE_INVALID);
  }
  send_message(self, reply);
}

static void handle_introspect(notify_server_t* self, DBusMessage* msg) {
  DBusMessage* reply = dbus_message_new_method_return(msg);
  if (reply != NULL) {
    dbus_message_append_args(reply, DBUS_TYPE_STRING, &INTROSPECTION_XML, DBUS_TYPE_INVALID);
  }
  send_message(self, reply);
}

static DBusHandlerResult server_handle_message(DBusConnection* conn,
                                               DBusMessage* msg,
                                               void* user_data) {
  (void)conn;
  notify_server_t* self = (notify_server_t*)user_data;

  if (dbus_message_is_method_call(msg, NOTIFY_IFACE, "Notify")) {
    handle_notify(self, msg);
  } else if (dbus_message_is_method_call(msg, NOTIFY_IFACE, "CloseNotification")) {
    handle_close_notification(self, msg);
  } else if (dbus_message_is_method_call(msg, NOTIFY_IFACE, "GetCapabilities")) {
    handle_get_capabilities(self, msg);
  } else if (dbus_message_is_method_call(msg, NOTIFY_IFACE, "GetServerInformation")) {
    handle_get_server_information(self, msg);
  } else if (dbus_message_is_method_call(msg, INTROSPECTABLE_IFACE, "Introspect")) {
    handle_introspect(self, msg);
  } else {
    return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
  }
  return DBUS_HANDLER_RESULT_HANDLED;
}

static const DBusObjectPathVTable SERVER_VTABLE = {
    .message_function = &server_handle_message,
};

// Emit the NotificationClosed signal when a notification is removed from the store.
static void on_notification_closed(void* user_data,
                                   uint32_t id,
                                   enum notify_close_reason_t reason) {
  notify_server_t* self = (notify_server_t*)user_data;
  if (self->bus.conn != NULL) {
    emit_notification_closed(self, id, reason);
  }
}

// Emit the ActionInvoked signal when the user invokes an action.
static void on_action_invoked(void* user_data, uint32_t id, const char* action) {
  notify_server_t* self = (notify_server_t*)user_data;
  if (self->bus.conn == NULL) {
    return;
  }
  DBusMessage* signal = dbus_message_new_signal(NOTIFY_PATH, NOTIFY_IFACE, "ActionInvoked");
  if (signal != NULL) {
    dbus_uint32_t signal_id = id;
    dbus_message_append_args(
        signal, DBUS_TYPE_UINT32, &signal_id, DBUS_TYPE_STRING, &action, DBUS_TYPE_INVALID);
  }
  send_message(self, signal);
}

static const notify_listener_t STORE_LISTENER = {
    .closed = &on_notification_closed,
    .action = &on_action_invoked,
};

static void on_connected(void* user_data) {
  notify_server_t* self = (notify_server_t*)user_data;
  self->object_registered =
      dbus_connection_register_object_path(self->bus.conn, NOTIFY_PATH, &SERVER_VTABLE, self);
  if (!self->object_registered) {
    LOG_ERR("failed to register the notification server object");
  }
}

static void on_disconnected(void* user_data) {
  notify_server_t* self = (notify_server_t*)user_data;
  self->object_registered = false;
  self->enabled = false;
  if (!self->destroying) {
    LOG_WARN("disconnected from the session bus; notification server disabled");
  }
}

static const dbus_source_desc_t BUS_DESC = {
    .bus_type = DBUS_BUS_SESSION,
    .on_connected = on_connected,
    .on_disconnected = on_disconnected,
    .retry_interval_ms = RECONNECT_INTERVAL_MS,
};

notify_server_t* notify_server_create(void) {
  notify_server_t* self = (notify_server_t*)calloc(1, sizeof(notify_server_t));
  if (self == NULL) {
    return NULL;
  }
  self->store = notify_store_create();
  if (self->store == NULL) {
    free(self);
    return NULL;
  }

  dbus_source_init(&self->bus, &BUS_DESC, self);
  dbus_source_update(&self->bus, time_now_ms());
  if (self->bus.conn == NULL) {
    LOG_WARN("failed to connect to the session bus");
    notify_server_destroy(self);
    return NULL;
  }
  if (!self->object_registered) {
    notify_server_destroy(self);
    return NULL;
  }

  // The name is requested once, before the main loop starts. This keeps the create/destroy
  // semantics: another notification daemon makes create fail.
  DBusError err;
  dbus_error_init(&err);
  const int ret =
      dbus_bus_request_name(self->bus.conn, NOTIFY_BUS_NAME, DBUS_NAME_FLAG_DO_NOT_QUEUE, &err);
  if (ret != DBUS_REQUEST_NAME_REPLY_PRIMARY_OWNER) {
    if (dbus_error_is_set(&err)) {
      LOG_WARN("failed to request %s: %s", NOTIFY_BUS_NAME, err.message);
      dbus_error_free(&err);
    } else {
      LOG_INFO("another notification daemon is running; notifications disabled");
    }
    notify_server_destroy(self);
    return NULL;
  }

  notify_store_set_listener(self->store, &STORE_LISTENER, self);
  self->enabled = true;

  LOG_INFO("notification server started");

  // Messages may have been queued during the blocking call.
  dbus_source_dispatch(&self->bus);

  return self;
}

void notify_server_destroy(notify_server_t* self) {
  if (self == NULL) {
    return;
  }
  self->destroying = true;
  dbus_source_close(&self->bus);
  notify_store_destroy(self->store);
  free(self);
}

notify_store_t* notify_server_get_store(const notify_server_t* self) {
  return self != NULL ? self->store : NULL;
}

void notify_server_process(notify_server_t* self) {
  if (self == NULL || !self->enabled) {
    return;
  }
  dbus_source_update(&self->bus, time_now_ms());
  dbus_source_dispatch(&self->bus);
}
