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

#include <system/systray.h>
#include <system/dbus_source.h>

#include <dbus/dbus.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

#include <base/log.h>
#include <base/string_utils.h>
#include <base/time_utils.h>

#define LOG_MODULE "systray"
#define LOG_ENABLE_DBG 0
#include <base/log.h>

static const char* WATCHER_BUS_NAME = "org.kde.StatusNotifierWatcher";
static const char* WATCHER_PATH = "/StatusNotifierWatcher";
static const char* WATCHER_IFACE = "org.kde.StatusNotifierWatcher";
static const char* ITEM_IFACE = "org.kde.StatusNotifierItem";
static const char* MENU_IFACE = "com.canonical.dbusmenu";

static const char* const MATCH_RULES[] = {
    "type='signal',interface='org.kde.StatusNotifierItem'",
    "type='signal',interface='com.canonical.dbusmenu'",
    "type='signal',interface='org.kde.StatusNotifierWatcher'",
    "type='signal',interface='org.freedesktop.DBus.Properties'",
    "type='signal',interface='org.freedesktop.DBus',member='NameOwnerChanged'",
};
#define NUM_MATCH_RULES ((int)(sizeof(MATCH_RULES) / sizeof(MATCH_RULES[0])))

#define RETRY_INTERVAL_MS 5000  // Time between attempts to connect to the session bus.

#define BUS_NAME_SIZE 256
#define OBJECT_PATH_SIZE 256
#define REGISTERED_NAME_SIZE (BUS_NAME_SIZE + OBJECT_PATH_SIZE)
#define MAX_PIXMAP_DIM 256
#define MAX_MENU_NODES 512
#define MAX_MENU_DEPTH 8

typedef enum {
  REQUEST_ITEM_PROPERTIES = 0,
  REQUEST_NAME_OWNER,
  REQUEST_MENU_ABOUT_TO_SHOW,
  REQUEST_MENU_LAYOUT,
  REQUEST_WATCHER_ITEMS,
} request_kind_t;

typedef struct {
  request_kind_t kind;
  int item_id;
  int menu_serial;
} request_t;

typedef struct {
  char owner[BUS_NAME_SIZE];  // The destination that we send method calls to.
  char path[OBJECT_PATH_SIZE];
  char registered_name[REGISTERED_NAME_SIZE];
  char menu_path[OBJECT_PATH_SIZE];
  bool update_pending;
  bool update_again;
  bool owner_pending;
  bool menu_pending;
  bool menu_update_again;
  int menu_serial;
} item_extra_t;

struct systray_s {
  int ref_count;

  dbus_source_t bus;
  bool is_watcher;
  bool name_pending;
  char bus_name[BUS_NAME_SIZE];

  int next_item_id;
  int num_items;
  systray_item_t items[SYSTRAY_MAX_ITEMS];
  item_extra_t extras[SYSTRAY_MAX_ITEMS];
};

static systray_t* s_instance;

//-------------------------------------------------------------------------------------------------
// Helpers.
//-------------------------------------------------------------------------------------------------

static int find_item_index_by_id(const systray_t* self, int id) {
  for (int i = 0; i < self->num_items; ++i) {
    if (self->items[i].id == id) {
      return i;
    }
  }
  return -1;
}

static int find_item_index_by_name(const systray_t* self, const char* owner, const char* path) {
  if (owner == NULL || path == NULL) {
    return -1;
  }
  for (int i = 0; i < self->num_items; ++i) {
    if (strcmp(self->extras[i].owner, owner) == 0 &&
        strcmp(self->extras[i].path, path) == 0) {
      return i;
    }
  }
  return -1;
}

// Find the item that owns the given object path. The path may be either the StatusNotifierItem
// path or the DBusMenu path.
static int find_item_index_by_owner_path(const systray_t* self,
                                         const char* owner,
                                         const char* path) {
  if (owner == NULL || path == NULL) {
    return -1;
  }
  for (int i = 0; i < self->num_items; ++i) {
    if (strcmp(self->extras[i].owner, owner) != 0) {
      continue;
    }
    if (strcmp(self->extras[i].path, path) == 0 ||
        strcmp(self->extras[i].menu_path, path) == 0) {
      return i;
    }
  }
  return -1;
}

static int find_item_index_by_registered_name(const systray_t* self, const char* name) {
  if (name == NULL) {
    return -1;
  }
  for (int i = 0; i < self->num_items; ++i) {
    if (strcmp(self->extras[i].registered_name, name) == 0) {
      return i;
    }
  }
  return -1;
}

static bool is_unique_name(const char* name) {
  return name != NULL && name[0] == ':';
}

static void copy_string(char* dst, size_t dst_size, const char* src) {
  if (src == NULL) {
    src = "";
  }
  (void)str_copy(dst, src, dst_size);
}

static void sanitize_label(char* dst, size_t dst_size, const char* src) {
  if (dst_size == 0) {
    return;
  }
  if (src == NULL) {
    src = "";
  }

  size_t out = 0;
  for (size_t i = 0; src[i] != 0 && out + 1 < dst_size; ++i) {
    // DBusMenu uses underscores to mark mnemonics. A doubled underscore is a literal underscore.
    if (src[i] == '_') {
      if (src[i + 1] == '_') {
        dst[out++] = '_';
        ++i;
      }
      continue;
    }

    // Strip simple markup (some exporters include it in the label).
    if (src[i] == '<') {
      const char* end = strchr(&src[i], '>');
      if (end != NULL) {
        i = (size_t)(end - src);
        continue;
      }
    }

    dst[out++] = src[i];
  }
  dst[out] = 0;
}

static void free_icon(uint8_t* pixels) {
  free(pixels);
}

static void free_menu_items(systray_menu_item_t* items, int count) {
  if (items == NULL) {
    return;
  }
  for (int i = 0; i < count; ++i) {
    free_menu_items(items[i].children, items[i].num_children);
  }
  free(items);
}

//-------------------------------------------------------------------------------------------------
// D-Bus replies.
//-------------------------------------------------------------------------------------------------

static void send_message(DBusConnection* conn, DBusMessage* msg) {
  if (conn == NULL || msg == NULL) {
    if (msg != NULL) {
      dbus_message_unref(msg);
    }
    return;
  }
  dbus_connection_send(conn, msg, NULL);
  dbus_connection_flush(conn);
  dbus_message_unref(msg);
}

static void send_empty_reply(DBusConnection* conn, DBusMessage* request) {
  send_message(conn, dbus_message_new_method_return(request));
}

static void send_error_reply(DBusConnection* conn,
                             DBusMessage* request,
                             const char* error_name,
                             const char* message) {
  send_message(conn, dbus_message_new_error(request, error_name, message));
}

//-------------------------------------------------------------------------------------------------
// Watcher properties.
//-------------------------------------------------------------------------------------------------

static bool append_registered_items(systray_t* self, DBusMessageIter* iter) {
  DBusMessageIter array;
  if (!dbus_message_iter_open_container(iter, DBUS_TYPE_ARRAY, "s", &array)) {
    return false;
  }
  for (int i = 0; i < self->num_items; ++i) {
    const char* name = self->extras[i].registered_name;
    if (!dbus_message_iter_append_basic(&array, DBUS_TYPE_STRING, (const void*)&name)) {
      (void)dbus_message_iter_abandon_container(iter, &array);
      return false;
    }
  }
  return dbus_message_iter_close_container(iter, &array);
}

// Append a variant that contains the given watcher property.
static bool append_watcher_property(systray_t* self, DBusMessageIter* iter, const char* name) {
  DBusMessageIter variant;
  if (strcmp(name, "RegisteredStatusNotifierItems") == 0) {
    if (!dbus_message_iter_open_container(iter, DBUS_TYPE_VARIANT, "as", &variant)) {
      return false;
    }
    if (!append_registered_items(self, &variant)) {
      (void)dbus_message_iter_abandon_container(iter, &variant);
      return false;
    }
    return dbus_message_iter_close_container(iter, &variant);
  }

  if (strcmp(name, "IsStatusNotifierHostRegistered") == 0) {
    const dbus_bool_t value = self->is_watcher ? TRUE : FALSE;
    return dbus_message_iter_open_container(iter, DBUS_TYPE_VARIANT, "b", &variant) &&
           dbus_message_iter_append_basic(&variant, DBUS_TYPE_BOOLEAN, &value) &&
           dbus_message_iter_close_container(iter, &variant);
  }

  if (strcmp(name, "ProtocolVersion") == 0) {
    const dbus_int32_t value = 0;
    return dbus_message_iter_open_container(iter, DBUS_TYPE_VARIANT, "i", &variant) &&
           dbus_message_iter_append_basic(&variant, DBUS_TYPE_INT32, &value) &&
           dbus_message_iter_close_container(iter, &variant);
  }

  return false;
}

static bool watcher_property_exists(const char* name) {
  return strcmp(name, "RegisteredStatusNotifierItems") == 0 ||
         strcmp(name, "IsStatusNotifierHostRegistered") == 0 ||
         strcmp(name, "ProtocolVersion") == 0;
}

static void send_watcher_properties_reply(systray_t* self,
                                          DBusMessage* request,
                                          const char* property) {
  DBusMessage* reply = dbus_message_new_method_return(request);
  if (reply == NULL) {
    return;
  }

  DBusMessageIter args;
  dbus_message_iter_init_append(reply, &args);
  if (!append_watcher_property(self, &args, property)) {
    dbus_message_unref(reply);
    send_error_reply(
        self->bus.conn, request, DBUS_ERROR_UNKNOWN_PROPERTY, "Unknown property");
    return;
  }
  send_message(self->bus.conn, reply);
}

static void send_watcher_get_all_reply(systray_t* self,
                                       DBusMessage* request,
                                       const char* iface) {
  if (iface != NULL && iface[0] != 0 && strcmp(iface, WATCHER_IFACE) != 0) {
    send_empty_reply(self->bus.conn, request);
    return;
  }

  DBusMessage* reply = dbus_message_new_method_return(request);
  if (reply == NULL) {
    return;
  }

  DBusMessageIter args;
  dbus_message_iter_init_append(reply, &args);
  DBusMessageIter dict;
  if (!dbus_message_iter_open_container(&args, DBUS_TYPE_ARRAY, "{sv}", &dict)) {
    dbus_message_unref(reply);
    return;
  }

  static const char* const properties[] = {
      "RegisteredStatusNotifierItems",
      "IsStatusNotifierHostRegistered",
      "ProtocolVersion",
  };
  bool ok = true;
  for (size_t i = 0; i < sizeof(properties) / sizeof(properties[0]) && ok; ++i) {
    DBusMessageIter entry;
    if (!dbus_message_iter_open_container(&dict, DBUS_TYPE_DICT_ENTRY, NULL, &entry)) {
      ok = false;
      break;
    }
    const char* name = properties[i];
    if (!dbus_message_iter_append_basic(&entry, DBUS_TYPE_STRING, (const void*)&name) ||
        !append_watcher_property(self, &entry, name) ||
        !dbus_message_iter_close_container(&dict, &entry)) {
      (void)dbus_message_iter_abandon_container(&dict, &entry);
      ok = false;
    }
  }

  if (!ok || !dbus_message_iter_close_container(&args, &dict)) {
    if (ok) {
      (void)dbus_message_iter_abandon_container(&args, &dict);
    }
    dbus_message_unref(reply);
    return;
  }
  send_message(self->bus.conn, reply);
}

//-------------------------------------------------------------------------------------------------
// Watcher object.
//-------------------------------------------------------------------------------------------------

static void emit_watcher_signal(systray_t* self, const char* member, const char* arg) {
  DBusMessage* msg = dbus_message_new_signal(WATCHER_PATH, WATCHER_IFACE, member);
  if (msg == NULL) {
    return;
  }
  if (arg != NULL) {
    DBusMessageIter args;
    dbus_message_iter_init_append(msg, &args);
    if (!dbus_message_iter_append_basic(&args, DBUS_TYPE_STRING, (const void*)&arg)) {
      dbus_message_unref(msg);
      return;
    }
  }
  (void)dbus_source_send(&self->bus, msg);
}

static void emit_item_registered(systray_t* self, const char* name) {
  emit_watcher_signal(self, "StatusNotifierItemRegistered", name);
}

static void emit_item_unregistered(systray_t* self, const char* name) {
  emit_watcher_signal(self, "StatusNotifierItemUnregistered", name);
}

static const char WATCHER_INTROSPECTION_XML[] =
    "<node>"
    "  <interface name=\"org.kde.StatusNotifierWatcher\">"
    "    <method name=\"RegisterStatusNotifierItem\">"
    "      <arg name=\"service\" type=\"s\" direction=\"in\"/>"
    "    </method>"
    "    <method name=\"RegisterStatusNotifierHost\">"
    "      <arg name=\"service\" type=\"s\" direction=\"in\"/>"
    "    </method>"
    "    <property name=\"RegisteredStatusNotifierItems\" type=\"as\" access=\"read\"/>"
    "    <property name=\"IsStatusNotifierHostRegistered\" type=\"b\" access=\"read\"/>"
    "    <property name=\"ProtocolVersion\" type=\"i\" access=\"read\"/>"
    "    <signal name=\"StatusNotifierItemRegistered\">"
    "      <arg name=\"service\" type=\"s\"/>"
    "    </signal>"
    "    <signal name=\"StatusNotifierItemUnregistered\">"
    "      <arg name=\"service\" type=\"s\"/>"
    "    </signal>"
    "    <signal name=\"StatusNotifierHostRegistered\"/>"
    "    <signal name=\"StatusNotifierHostUnregistered\"/>"
    "  </interface>"
    "</node>";

//-------------------------------------------------------------------------------------------------
// Item tracking.
//-------------------------------------------------------------------------------------------------

static void request_item_update(systray_t* self, int index);
static void request_menu(systray_t* self, int index);
static void resolve_item_owner(systray_t* self, int index);
static void on_name_owner_reply(DBusPendingCall* pending, void* user_data);
static void request_watcher_name(systray_t* self);

static void remove_item(systray_t* self, int index) {
  if (index < 0 || index >= self->num_items) {
    return;
  }

  const bool notify = self->is_watcher;
  char registered_name[REGISTERED_NAME_SIZE];
  copy_string(registered_name, sizeof(registered_name), self->extras[index].registered_name);

  systray_item_t* item = &self->items[index];
  free_icon((uint8_t*)item->icon_pixels);
  free_icon((uint8_t*)item->attention_icon_pixels);
  free_menu_items((systray_menu_item_t*)item->menu_items, item->num_menu_items);

  memmove(&self->items[index],
          &self->items[index + 1],
          (size_t)(self->num_items - index - 1) * sizeof(self->items[0]));
  memmove(&self->extras[index],
          &self->extras[index + 1],
          (size_t)(self->num_items - index - 1) * sizeof(self->extras[0]));
  --self->num_items;

  if (notify) {
    emit_item_unregistered(self, registered_name);
  }
}

static void clear_items(systray_t* self) {
  while (self->num_items > 0) {
    remove_item(self, self->num_items - 1);
  }
}

// Split a registered item name into a service name and an object path.
static bool split_registered_name(const char* name,
                                  const char* sender,
                                  char* owner,
                                  size_t owner_size,
                                  char* path,
                                  size_t path_size,
                                  char* registered,
                                  size_t registered_size) {
  if (name == NULL || name[0] == 0) {
    return false;
  }

  const char* slash = strchr(name, '/');
  if (name[0] == '/') {
    // A path-only registration can only be resolved when we know the sender.
    if (sender == NULL) {
      return false;
    }
    copy_string(owner, owner_size, sender);
    copy_string(path, path_size, name);
    if (strlen(owner) + strlen(path) >= registered_size) {
      return false;
    }
    registered[0] = 0;
    (void)str_copy(registered, owner, registered_size);
    (void)str_copy(registered + strlen(registered), path, registered_size - strlen(registered));
    return true;
  }

  if (slash != NULL) {
    const size_t service_len = (size_t)(slash - name);
    if (service_len == 0 || service_len >= owner_size || strlen(slash) >= path_size) {
      return false;
    }
    memcpy(owner, name, service_len);
    owner[service_len] = 0;
    copy_string(path, path_size, slash);
    copy_string(registered, registered_size, name);
    return true;
  }

  copy_string(owner, owner_size, name);
  copy_string(path, path_size, "/StatusNotifierItem");
  copy_string(registered, registered_size, name);
  return true;
}

static int add_item(systray_t* self, const char* name, const char* sender) {
  char owner[BUS_NAME_SIZE];
  char path[OBJECT_PATH_SIZE];
  char registered_name[REGISTERED_NAME_SIZE];
  if (!split_registered_name(name,
                             sender,
                             owner,
                             sizeof(owner),
                             path,
                             sizeof(path),
                             registered_name,
                             sizeof(registered_name))) {
    return -1;
  }

  const int existing = find_item_index_by_name(self, owner, path);
  if (existing >= 0) {
    // The same item registered again. Refresh its state, but don't add a duplicate.
    copy_string(self->extras[existing].registered_name,
                sizeof(self->extras[existing].registered_name),
                registered_name);
    request_item_update(self, existing);
    return existing;
  }

  if (self->num_items >= SYSTRAY_MAX_ITEMS) {
    LOG_WARN("too many tray items, ignoring %s", registered_name);
    return -1;
  }

  const int index = self->num_items++;
  self->items[index] = (systray_item_t){.id = ++self->next_item_id};
  self->extras[index] = (item_extra_t){0};
  copy_string(self->extras[index].owner, sizeof(self->extras[index].owner), owner);
  copy_string(self->extras[index].path, sizeof(self->extras[index].path), path);
  copy_string(self->extras[index].registered_name,
              sizeof(self->extras[index].registered_name),
              registered_name);

  if (!is_unique_name(owner)) {
    resolve_item_owner(self, index);
  }
  request_item_update(self, index);

  if (self->is_watcher) {
    emit_item_registered(self, registered_name);
  }
  return index;
}

//-------------------------------------------------------------------------------------------------
// Watcher object.
//-------------------------------------------------------------------------------------------------

static DBusHandlerResult on_watcher_method(DBusConnection* conn, DBusMessage* msg, void* user_data) {
  systray_t* self = (systray_t*)user_data;
  if (self == NULL || dbus_message_get_type(msg) != DBUS_MESSAGE_TYPE_METHOD_CALL) {
    return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
  }

  const char* iface = dbus_message_get_interface(msg);
  const char* member = dbus_message_get_member(msg);
  if (member == NULL) {
    return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
  }

  if (iface != NULL && strcmp(iface, DBUS_INTERFACE_PROPERTIES) == 0) {
    DBusMessageIter args;
    if (!dbus_message_iter_init(msg, &args) ||
        dbus_message_iter_get_arg_type(&args) != DBUS_TYPE_STRING) {
      send_error_reply(conn, msg, DBUS_ERROR_INVALID_ARGS, "Expected an interface name");
      return DBUS_HANDLER_RESULT_HANDLED;
    }
    const char* property_iface = NULL;
    dbus_message_iter_get_basic(&args, (void*)&property_iface);
    (void)property_iface;

    if (strcmp(member, "Get") == 0) {
      if (!dbus_message_iter_next(&args) || dbus_message_iter_get_arg_type(&args) != DBUS_TYPE_STRING) {
        send_error_reply(conn, msg, DBUS_ERROR_INVALID_ARGS, "Expected a property name");
        return DBUS_HANDLER_RESULT_HANDLED;
      }
      const char* property = NULL;
      dbus_message_iter_get_basic(&args, (void*)&property);
      if (property == NULL || !watcher_property_exists(property)) {
        send_error_reply(conn, msg, DBUS_ERROR_UNKNOWN_PROPERTY, "Unknown property");
        return DBUS_HANDLER_RESULT_HANDLED;
      }
      send_watcher_properties_reply(self, msg, property);
      return DBUS_HANDLER_RESULT_HANDLED;
    }

    if (strcmp(member, "GetAll") == 0) {
      send_watcher_get_all_reply(self, msg, property_iface);
      return DBUS_HANDLER_RESULT_HANDLED;
    }
  }

  if (strcmp(member, "Introspect") == 0 &&
      (iface == NULL || strcmp(iface, DBUS_INTERFACE_INTROSPECTABLE) == 0)) {
    DBusMessage* reply = dbus_message_new_method_return(msg);
    if (reply == NULL) {
      return DBUS_HANDLER_RESULT_HANDLED;
    }
    DBusMessageIter args;
    dbus_message_iter_init_append(reply, &args);
    const char* xml = WATCHER_INTROSPECTION_XML;
    if (!dbus_message_iter_append_basic(&args, DBUS_TYPE_STRING, (const void*)&xml)) {
      dbus_message_unref(reply);
      return DBUS_HANDLER_RESULT_HANDLED;
    }
    send_message(conn, reply);
    return DBUS_HANDLER_RESULT_HANDLED;
  }

  if (iface == NULL || strcmp(iface, WATCHER_IFACE) == 0) {
    if (strcmp(member, "RegisterStatusNotifierItem") == 0) {
      const char* name = NULL;
      if (!dbus_message_get_args(
              msg, NULL, DBUS_TYPE_STRING, &name, DBUS_TYPE_INVALID) ||
          name == NULL) {
        send_error_reply(conn, msg, DBUS_ERROR_INVALID_ARGS, "Expected a service name");
        return DBUS_HANDLER_RESULT_HANDLED;
      }
      if (add_item(self, name, dbus_message_get_sender(msg)) >= 0) {
        send_empty_reply(conn, msg);
      } else {
        send_error_reply(conn, msg, DBUS_ERROR_INVALID_ARGS, "Invalid tray item");
      }
      return DBUS_HANDLER_RESULT_HANDLED;
    }

    if (strcmp(member, "RegisterStatusNotifierHost") == 0) {
      // We are the only host: the argument is only informational.
      send_empty_reply(conn, msg);
      return DBUS_HANDLER_RESULT_HANDLED;
    }
  }

  send_error_reply(conn, msg, DBUS_ERROR_UNKNOWN_METHOD, "Unknown method");
  return DBUS_HANDLER_RESULT_HANDLED;
}

//-------------------------------------------------------------------------------------------------
// DBusMenu parsing.
//-------------------------------------------------------------------------------------------------

typedef struct {
  char label[SYSTRAY_LABEL_SIZE];
  char icon_name[SYSTRAY_ICON_NAME_SIZE];
  bool enabled;
  bool visible;
  bool separator;
  bool is_toggle;
  bool checked;
} menu_properties_t;

static void parse_menu_properties(DBusMessageIter* dict, menu_properties_t* props) {
  *props = (menu_properties_t){.enabled = true, .visible = true};
  if (dbus_message_iter_get_arg_type(dict) != DBUS_TYPE_ARRAY) {
    return;
  }

  DBusMessageIter value;
  const char* text = NULL;

  if (dbus_source_property_value(dict, "label", &value) &&
      dbus_source_variant_get_string(&value, &text)) {
    sanitize_label(props->label, sizeof(props->label), text);
  }
  if (dbus_source_property_value(dict, "icon-name", &value) &&
      dbus_source_variant_get_string(&value, &text)) {
    copy_string(props->icon_name, sizeof(props->icon_name), text);
  }
  if (dbus_source_property_value(dict, "enabled", &value)) {
    (void)dbus_source_variant_get_bool(&value, &props->enabled);
  }
  if (dbus_source_property_value(dict, "visible", &value)) {
    (void)dbus_source_variant_get_bool(&value, &props->visible);
  }
  if (dbus_source_property_value(dict, "type", &value) &&
      dbus_source_variant_get_string(&value, &text)) {
    props->separator = strcmp(text, "separator") == 0;
  }
  if (dbus_source_property_value(dict, "toggle-type", &value) &&
      dbus_source_variant_get_string(&value, &text)) {
    props->is_toggle = text[0] != 0;
  }
  if (dbus_source_property_value(dict, "toggle-state", &value)) {
    uint32_t state = 0;
    if (dbus_source_variant_get_uint32(&value, &state)) {
      props->checked = state != 0;
    }
  }
}

typedef struct {
  systray_menu_item_t* items;
  int count;
  int capacity;
} menu_list_t;

static void menu_list_free(menu_list_t* list) {
  free_menu_items(list->items, list->count);
  *list = (menu_list_t){0};
}

static bool menu_list_append(menu_list_t* list, const systray_menu_item_t* item) {
  if (list->count >= list->capacity) {
    const int capacity = list->capacity == 0 ? 8 : list->capacity * 2;
    systray_menu_item_t* items =
        (systray_menu_item_t*)realloc(list->items, (size_t)capacity * sizeof(items[0]));
    if (items == NULL) {
      return false;
    }
    list->items = items;
    list->capacity = capacity;
  }
  list->items[list->count++] = *item;
  return true;
}

static systray_menu_item_t* parse_layout_children(DBusMessageIter* array,
                                                  int depth,
                                                  int* total,
                                                  int* out_count);

static bool parse_layout_node(DBusMessageIter* node,
                              int depth,
                              int* total,
                              systray_menu_item_t* out) {
  if (dbus_message_iter_get_arg_type(node) != DBUS_TYPE_STRUCT) {
    return false;
  }

  DBusMessageIter st;
  dbus_message_iter_recurse(node, &st);
  if (dbus_message_iter_get_arg_type(&st) != DBUS_TYPE_INT32) {
    return false;
  }
  dbus_int32_t id = 0;
  dbus_message_iter_get_basic(&st, &id);
  if (!dbus_message_iter_next(&st) || dbus_message_iter_get_arg_type(&st) != DBUS_TYPE_ARRAY) {
    return false;
  }

  menu_properties_t props;
  parse_menu_properties(&st, &props);
  if (!props.visible || *total >= MAX_MENU_NODES) {
    return false;
  }
  if (props.separator) {
    props.is_toggle = false;
    props.checked = false;
  }

  if (!dbus_message_iter_next(&st) || dbus_message_iter_get_arg_type(&st) != DBUS_TYPE_ARRAY) {
    return false;
  }

  systray_menu_item_t item = {
      .id = id,
      .enabled = props.enabled,
      .separator = props.separator,
      .checked = props.checked,
      .is_toggle = props.is_toggle,
  };
  copy_string(item.label, sizeof(item.label), props.label);
  copy_string(item.icon_name, sizeof(item.icon_name), props.icon_name);

  // The children are only parsed when the node is visible.
  ++*total;
  if (depth < MAX_MENU_DEPTH) {
    int child_count = 0;
    DBusMessageIter children = st;
    item.children = parse_layout_children(&children, depth + 1, total, &child_count);
    item.num_children = item.children != NULL ? child_count : 0;
    item.has_submenu = item.num_children > 0;
  }

  *out = item;
  return true;
}

static systray_menu_item_t* parse_layout_children(DBusMessageIter* array,
                                                  int depth,
                                                  int* total,
                                                  int* out_count) {
  *out_count = 0;
  if (dbus_message_iter_get_arg_type(array) != DBUS_TYPE_ARRAY ||
      dbus_message_iter_get_element_type(array) != DBUS_TYPE_VARIANT) {
    return NULL;
  }

  menu_list_t list = {0};
  DBusMessageIter children;
  dbus_message_iter_recurse(array, &children);
  for (; dbus_message_iter_get_arg_type(&children) == DBUS_TYPE_VARIANT;
       dbus_message_iter_next(&children)) {
    DBusMessageIter value;
    dbus_message_iter_recurse(&children, &value);
    systray_menu_item_t item;
    if (!parse_layout_node(&value, depth, total, &item)) {
      continue;
    }
    if (!menu_list_append(&list, &item)) {
      free_menu_items(item.children, item.num_children);
      menu_list_free(&list);
      return NULL;
    }
  }

  *out_count = list.count;
  return list.items;
}

//-------------------------------------------------------------------------------------------------
// Icon parsing.
//-------------------------------------------------------------------------------------------------

typedef struct {
  uint8_t* pixels;
  int width;
  int height;
} pixmap_t;

// Convert one ARGB32 pixmap (network byte order) to premultiplied BGRA.
static uint8_t* convert_pixmap(DBusMessageIter* bytes, int width, int height) {
  const size_t count = (size_t)width * (size_t)height;
  if (count == 0 || count > SIZE_MAX / 4) {
    return NULL;
  }
  uint8_t* out = (uint8_t*)malloc(count * 4);
  if (out == NULL) {
    return NULL;
  }

  size_t src = 0;
  DBusMessageIter array;
  dbus_message_iter_recurse(bytes, &array);
  while (dbus_message_iter_get_arg_type(&array) == DBUS_TYPE_BYTE && src < count * 4) {
    unsigned char byte = 0;
    dbus_message_iter_get_basic(&array, &byte);
    out[src++] = (uint8_t)byte;
    dbus_message_iter_next(&array);
  }
  if (src != count * 4) {
    free(out);
    return NULL;
  }

  for (size_t i = 0; i < count; ++i) {
    const uint8_t a = out[(i * 4) + 0];
    const uint8_t r = out[(i * 4) + 1];
    const uint8_t g = out[(i * 4) + 2];
    const uint8_t b = out[(i * 4) + 3];
    out[(i * 4) + 0] = (uint8_t)((b * a + 127U) / 255U);
    out[(i * 4) + 1] = (uint8_t)((g * a + 127U) / 255U);
    out[(i * 4) + 2] = (uint8_t)((r * a + 127U) / 255U);
    out[(i * 4) + 3] = a;
  }
  return out;
}

// Parse an a(iiay) icon pixmap array and keep the largest usable pixmap.
static void parse_pixmaps(DBusMessageIter* value, pixmap_t* out) {
  *out = (pixmap_t){0};
  if (dbus_message_iter_get_arg_type(value) != DBUS_TYPE_ARRAY ||
      dbus_message_iter_get_element_type(value) != DBUS_TYPE_STRUCT) {
    return;
  }

  DBusMessageIter array;
  dbus_message_iter_recurse(value, &array);
  for (; dbus_message_iter_get_arg_type(&array) == DBUS_TYPE_STRUCT;
       dbus_message_iter_next(&array)) {
    DBusMessageIter st;
    dbus_message_iter_recurse(&array, &st);
    if (dbus_message_iter_get_arg_type(&st) != DBUS_TYPE_INT32) {
      continue;
    }
    dbus_int32_t width = 0;
    dbus_int32_t height = 0;
    dbus_message_iter_get_basic(&st, &width);
    if (!dbus_message_iter_next(&st) || dbus_message_iter_get_arg_type(&st) != DBUS_TYPE_INT32) {
      continue;
    }
    dbus_message_iter_get_basic(&st, &height);
    if (!dbus_message_iter_next(&st) || dbus_message_iter_get_arg_type(&st) != DBUS_TYPE_ARRAY ||
        dbus_message_iter_get_element_type(&st) != DBUS_TYPE_BYTE) {
      continue;
    }
    if (width <= 0 || height <= 0 || width > MAX_PIXMAP_DIM || height > MAX_PIXMAP_DIM) {
      continue;
    }

    const size_t area = (size_t)width * (size_t)height;
    const size_t old_area = (size_t)out->width * (size_t)out->height;
    if (area <= old_area) {
      continue;
    }

    uint8_t* pixels = convert_pixmap(&st, width, height);
    if (pixels == NULL) {
      continue;
    }
    free(out->pixels);
    out->pixels = pixels;
    out->width = width;
    out->height = height;
  }
}

static bool pixmap_differs(const systray_item_t* item, bool attention, const pixmap_t* pixmap) {
  const int width = attention ? item->attention_icon_width : item->icon_width;
  const int height = attention ? item->attention_icon_height : item->icon_height;
  const uint8_t* pixels = attention ? item->attention_icon_pixels : item->icon_pixels;
  if (width != pixmap->width || height != pixmap->height) {
    return true;
  }
  if (width == 0 || height == 0) {
    return false;
  }
  return memcmp(pixels, pixmap->pixels, (size_t)width * (size_t)height * 4) != 0;
}

//-------------------------------------------------------------------------------------------------
// Item property updates.
//-------------------------------------------------------------------------------------------------

static void apply_item_properties(systray_t* self, int index, DBusMessageIter* dict) {
  systray_item_t* item = &self->items[index];
  item_extra_t* extra = &self->extras[index];

  char title[SYSTRAY_TITLE_SIZE];
  char icon_name[SYSTRAY_ICON_NAME_SIZE];
  char attention_icon_name[SYSTRAY_ICON_NAME_SIZE];
  copy_string(title, sizeof(title), item->title);
  copy_string(icon_name, sizeof(icon_name), item->icon_name);
  copy_string(attention_icon_name,
              sizeof(attention_icon_name),
              item->attention_icon_name);

  bool needs_attention = false;
  bool item_is_menu = false;
  bool has_menu = false;
  const char* menu_path = NULL;
  DBusMessageIter value;
  const char* text = NULL;

  if (dbus_source_property_value(dict, "Title", &value) &&
      dbus_source_variant_get_string(&value, &text)) {
    copy_string(title, sizeof(title), text);
  }
  if (dbus_source_property_value(dict, "IconName", &value) &&
      dbus_source_variant_get_string(&value, &text)) {
    copy_string(icon_name, sizeof(icon_name), text);
  }
  if (dbus_source_property_value(dict, "AttentionIconName", &value) &&
      dbus_source_variant_get_string(&value, &text)) {
    copy_string(attention_icon_name, sizeof(attention_icon_name), text);
  }
  if (dbus_source_property_value(dict, "Status", &value) &&
      dbus_source_variant_get_string(&value, &text)) {
    needs_attention = strcmp(text, "NeedsAttention") == 0;
  }
  if (dbus_source_property_value(dict, "ItemIsMenu", &value)) {
    (void)dbus_source_variant_get_bool(&value, &item_is_menu);
  }
  if (dbus_source_property_value(dict, "Menu", &value) &&
      dbus_source_variant_get_object_path(&value, &menu_path)) {
    has_menu = menu_path != NULL && menu_path[0] == '/';
  }

  pixmap_t icon = {0};
  pixmap_t attention_icon = {0};
  if (dbus_source_property_value(dict, "IconPixmap", &value)) {
    parse_pixmaps(&value, &icon);
  }
  if (dbus_source_property_value(dict, "AttentionIconPixmap", &value)) {
    parse_pixmaps(&value, &attention_icon);
  }

  const bool icon_changed =
      pixmap_differs(item, false, &icon) || strcmp(item->icon_name, icon_name) != 0;
  const bool attention_changed =
      pixmap_differs(item, true, &attention_icon) ||
      strcmp(item->attention_icon_name, attention_icon_name) != 0;

  copy_string(item->title, sizeof(item->title), title);
  copy_string(item->icon_name, sizeof(item->icon_name), icon_name);
  copy_string(item->attention_icon_name,
              sizeof(item->attention_icon_name),
              attention_icon_name);
  item->needs_attention = needs_attention;
  item->item_is_menu = item_is_menu;

  free_icon((uint8_t*)item->icon_pixels);
  free_icon((uint8_t*)item->attention_icon_pixels);
  item->icon_pixels = icon.pixels;
  item->icon_width = icon.width;
  item->icon_height = icon.height;
  item->attention_icon_pixels = attention_icon.pixels;
  item->attention_icon_width = attention_icon.width;
  item->attention_icon_height = attention_icon.height;
  if (icon_changed || attention_changed) {
    ++item->icon_serial;
  }

  const bool menu_changed = has_menu ? strcmp(extra->menu_path, menu_path) != 0 : false;
  if (menu_changed || (!has_menu && extra->menu_path[0] != 0)) {
    extra->menu_path[0] = 0;
    if (has_menu) {
      copy_string(extra->menu_path, sizeof(extra->menu_path), menu_path);
    }
    free_menu_items((systray_menu_item_t*)item->menu_items, item->num_menu_items);
    item->menu_items = NULL;
    item->num_menu_items = 0;
    ++item->menu_generation;
  } else if (has_menu && extra->menu_path[0] == 0) {
    copy_string(extra->menu_path, sizeof(extra->menu_path), menu_path);
  }

  item->has_menu = has_menu;
  if (has_menu && (menu_changed || item->menu_generation == 0)) {
    request_menu(self, index);
  }
}

static void on_item_properties_reply(DBusPendingCall* pending, void* user_data) {
  request_t* request = (request_t*)user_data;
  systray_t* self = s_instance;
  DBusMessage* reply = pending != NULL ? dbus_pending_call_steal_reply(pending) : NULL;
  if (self != NULL) {
    const int index = find_item_index_by_id(self, request->item_id);
    if (index >= 0) {
      self->extras[index].update_pending = false;
      if (reply != NULL && dbus_message_has_signature(reply, "a{sv}")) {
        DBusMessageIter args;
        if (dbus_message_iter_init(reply, &args)) {
          apply_item_properties(self, index, &args);
        }
      } else if (reply != NULL) {
        dbus_source_log_reply_error(reply, "GetAll(StatusNotifierItem)");
      }
      if (self->extras[index].update_again) {
        request_item_update(self, index);
      }
    }
  }
  if (reply != NULL) {
    dbus_message_unref(reply);
  }
}

//-------------------------------------------------------------------------------------------------
// D-BusMenu requests.
//-------------------------------------------------------------------------------------------------

static void on_menu_about_reply(DBusPendingCall* pending, void* user_data);
static void on_menu_layout_reply(DBusPendingCall* pending, void* user_data);

static void send_menu_layout_request(systray_t* self, int index, int serial) {
  item_extra_t* extra = &self->extras[index];
  DBusMessage* msg = dbus_message_new_method_call(
      extra->owner, extra->menu_path, MENU_IFACE, "GetLayout");
  if (msg == NULL) {
    extra->menu_pending = false;
    return;
  }

  DBusMessageIter args;
  dbus_message_iter_init_append(msg, &args);
  const dbus_int32_t parent = 0;
  const dbus_int32_t depth = -1;
  if (!dbus_message_iter_append_basic(&args, DBUS_TYPE_INT32, &parent) ||
      !dbus_message_iter_append_basic(&args, DBUS_TYPE_INT32, &depth)) {
    dbus_message_unref(msg);
    extra->menu_pending = false;
    return;
  }
  DBusMessageIter names;
  if (!dbus_message_iter_open_container(&args, DBUS_TYPE_ARRAY, "s", &names)) {
    dbus_message_unref(msg);
    extra->menu_pending = false;
    return;
  }
  if (!dbus_message_iter_close_container(&args, &names)) {
    dbus_message_unref(msg);
    extra->menu_pending = false;
    return;
  }

  request_t* request = (request_t*)malloc(sizeof(request_t));
  if (request == NULL) {
    dbus_message_unref(msg);
    extra->menu_pending = false;
    return;
  }
  *request = (request_t){
      .kind = REQUEST_MENU_LAYOUT,
      .item_id = self->items[index].id,
      .menu_serial = serial,
  };
  (void)dbus_source_call(
      &self->bus, msg, DBUS_TIMEOUT_USE_DEFAULT, on_menu_layout_reply, request, free);
}

static void start_menu_request(systray_t* self, int index) {
  item_extra_t* extra = &self->extras[index];
  if (self->bus.conn == NULL || extra->menu_path[0] == 0) {
    return;
  }
  if (extra->menu_pending) {
    extra->menu_update_again = true;
    return;
  }

  extra->menu_pending = true;
  extra->menu_update_again = false;
  ++extra->menu_serial;

  DBusMessage* msg =
      dbus_message_new_method_call(extra->owner, extra->menu_path, MENU_IFACE, "AboutToShow");
  if (msg == NULL) {
    extra->menu_pending = false;
    return;
  }
  DBusMessageIter args;
  dbus_message_iter_init_append(msg, &args);
  const dbus_int32_t id = 0;
  if (!dbus_message_iter_append_basic(&args, DBUS_TYPE_INT32, &id)) {
    dbus_message_unref(msg);
    extra->menu_pending = false;
    return;
  }

  request_t* request = (request_t*)malloc(sizeof(request_t));
  if (request == NULL) {
    dbus_message_unref(msg);
    extra->menu_pending = false;
    return;
  }
  *request = (request_t){
      .kind = REQUEST_MENU_ABOUT_TO_SHOW,
      .item_id = self->items[index].id,
      .menu_serial = extra->menu_serial,
  };

  // The callback sends GetLayout. If the call cannot be sent at all, the callback is invoked
  // synchronously with a NULL pending call.
  (void)dbus_source_call(
      &self->bus, msg, DBUS_TIMEOUT_USE_DEFAULT, on_menu_about_reply, request, free);
}

static void finish_menu_request(systray_t* self, int index) {
  item_extra_t* extra = &self->extras[index];
  extra->menu_pending = false;
  if (extra->menu_update_again) {
    extra->menu_update_again = false;
    start_menu_request(self, index);
  }
}

static void on_menu_about_reply(DBusPendingCall* pending, void* user_data) {
  request_t* request = (request_t*)user_data;
  systray_t* self = s_instance;
  DBusMessage* reply = pending != NULL ? dbus_pending_call_steal_reply(pending) : NULL;
  if (self != NULL) {
    const int index = find_item_index_by_id(self, request->item_id);
    if (index >= 0 && self->extras[index].menu_serial == request->menu_serial) {
      send_menu_layout_request(self, index, request->menu_serial);
    }
  }
  if (reply != NULL) {
    dbus_message_unref(reply);
  }
}

static void on_menu_layout_reply(DBusPendingCall* pending, void* user_data) {
  request_t* request = (request_t*)user_data;
  systray_t* self = s_instance;
  DBusMessage* reply = pending != NULL ? dbus_pending_call_steal_reply(pending) : NULL;
  if (self != NULL) {
    const int index = find_item_index_by_id(self, request->item_id);
    if (index >= 0 && self->extras[index].menu_serial == request->menu_serial) {
      systray_item_t* item = &self->items[index];
      if (reply != NULL && dbus_message_has_signature(reply, "u(ia{sv}av)")) {
        DBusMessageIter args;
        if (dbus_message_iter_init(reply, &args)) {
          dbus_uint32_t revision = 0;
          dbus_message_iter_get_basic(&args, &revision);
          (void)revision;
          if (dbus_message_iter_next(&args) &&
              dbus_message_iter_get_arg_type(&args) == DBUS_TYPE_STRUCT) {
            DBusMessageIter st;
            dbus_message_iter_recurse(&args, &st);
            // Skip the root id and the property dictionary.
            if (dbus_message_iter_get_arg_type(&st) == DBUS_TYPE_INT32 &&
                dbus_message_iter_next(&st) &&
                dbus_message_iter_get_arg_type(&st) == DBUS_TYPE_ARRAY &&
                dbus_message_iter_next(&st) &&
                dbus_message_iter_get_arg_type(&st) == DBUS_TYPE_ARRAY) {
              int total = 0;
              int count = 0;
              systray_menu_item_t* items = parse_layout_children(&st, 0, &total, &count);
              if (items != NULL || total == 0) {
                free_menu_items((systray_menu_item_t*)item->menu_items,
                                item->num_menu_items);
                item->menu_items = items;
                item->num_menu_items = items != NULL ? count : 0;
                ++item->menu_generation;
              }
            }
          }
        }
      } else if (reply != NULL) {
        dbus_source_log_reply_error(reply, "GetLayout");
      }
      finish_menu_request(self, index);
    }
  }
  if (reply != NULL) {
    dbus_message_unref(reply);
  }
}

static void request_menu(systray_t* self, int index) {
  if (index >= 0 && index < self->num_items && self->items[index].has_menu) {
    start_menu_request(self, index);
  }
}

//-------------------------------------------------------------------------------------------------
// Item requests.
//-------------------------------------------------------------------------------------------------

static void resolve_item_owner(systray_t* self, int index) {
  item_extra_t* extra = &self->extras[index];
  if (self->bus.conn == NULL || extra->owner_pending || is_unique_name(extra->owner)) {
    return;
  }

  DBusMessage* msg = dbus_message_new_method_call(
      DBUS_SERVICE_DBUS, DBUS_PATH_DBUS, DBUS_INTERFACE_DBUS, "GetNameOwner");
  if (msg == NULL) {
    return;
  }
  DBusMessageIter args;
  dbus_message_iter_init_append(msg, &args);
  const char* name = extra->owner;
  if (!dbus_message_iter_append_basic(&args, DBUS_TYPE_STRING, (const void*)&name)) {
    dbus_message_unref(msg);
    return;
  }

  request_t* request = (request_t*)malloc(sizeof(request_t));
  if (request == NULL) {
    dbus_message_unref(msg);
    return;
  }
  *request = (request_t){.kind = REQUEST_NAME_OWNER, .item_id = self->items[index].id};
  extra->owner_pending = true;
  (void)dbus_source_call(
      &self->bus, msg, DBUS_TIMEOUT_USE_DEFAULT, on_name_owner_reply, request, free);
}

static void on_name_owner_reply(DBusPendingCall* pending, void* user_data) {
  request_t* request = (request_t*)user_data;
  systray_t* self = s_instance;
  DBusMessage* reply = pending != NULL ? dbus_pending_call_steal_reply(pending) : NULL;
  if (self != NULL) {
    const int index = find_item_index_by_id(self, request->item_id);
    if (index >= 0) {
      self->extras[index].owner_pending = false;
      const char* owner = NULL;
      if (reply != NULL && dbus_message_get_args(
                               reply, NULL, DBUS_TYPE_STRING, &owner, DBUS_TYPE_INVALID) &&
          owner != NULL && owner[0] == ':') {
        copy_string(self->extras[index].owner, sizeof(self->extras[index].owner), owner);
        request_item_update(self, index);
      }
    }
  }
  if (reply != NULL) {
    dbus_message_unref(reply);
  }
}

static void request_item_update(systray_t* self, int index) {
  if (index < 0 || index >= self->num_items) {
    return;
  }
  item_extra_t* extra = &self->extras[index];
  if (self->bus.conn == NULL) {
    return;
  }
  if (extra->update_pending) {
    extra->update_again = true;
    return;
  }

  DBusMessage* msg =
      dbus_source_properties_get_all(extra->owner, extra->path, ITEM_IFACE);
  request_t* request = (request_t*)malloc(sizeof(request_t));
  if (request == NULL) {
    if (msg != NULL) {
      dbus_message_unref(msg);
    }
    return;
  }
  *request = (request_t){.kind = REQUEST_ITEM_PROPERTIES, .item_id = self->items[index].id};
  extra->update_pending = true;
  extra->update_again = false;
  (void)dbus_source_call(
      &self->bus, msg, DBUS_TIMEOUT_USE_DEFAULT, on_item_properties_reply, request, free);
}

//-------------------------------------------------------------------------------------------------
// Watcher host registration and item discovery.
//-------------------------------------------------------------------------------------------------

static void register_host(systray_t* self) {
  if (self->bus.conn == NULL || self->is_watcher) {
    return;
  }
  DBusMessage* msg = dbus_message_new_method_call(
      WATCHER_BUS_NAME, WATCHER_PATH, WATCHER_IFACE, "RegisterStatusNotifierHost");
  if (msg == NULL) {
    return;
  }
  DBusMessageIter args;
  dbus_message_iter_init_append(msg, &args);
  const char* name = self->bus_name;
  if (!dbus_message_iter_append_basic(&args, DBUS_TYPE_STRING, (const void*)&name)) {
    dbus_message_unref(msg);
    return;
  }
  (void)dbus_source_send(&self->bus, msg);
}

static void handle_watcher_items_reply(DBusPendingCall* pending, void* user_data) {
  (void)user_data;
  systray_t* self = s_instance;
  DBusMessage* reply = pending != NULL ? dbus_pending_call_steal_reply(pending) : NULL;
  if (self != NULL && reply != NULL && dbus_message_has_signature(reply, "v")) {
    DBusMessageIter args;
    if (dbus_message_iter_init(reply, &args)) {
      DBusMessageIter value;
      dbus_message_iter_recurse(&args, &value);
      if (dbus_message_iter_get_arg_type(&value) == DBUS_TYPE_ARRAY &&
          dbus_message_iter_get_element_type(&value) == DBUS_TYPE_STRING) {
        DBusMessageIter array;
        dbus_message_iter_recurse(&value, &array);
        for (; dbus_message_iter_get_arg_type(&array) == DBUS_TYPE_STRING;
             dbus_message_iter_next(&array)) {
          const char* name = NULL;
          dbus_message_iter_get_basic(&array, (void*)&name);
          if (name != NULL) {
            (void)add_item(self, name, NULL);
          }
        }
      }
    }
  }
  if (reply != NULL) {
    dbus_message_unref(reply);
  }
}

static void query_watcher_items(systray_t* self) {
  if (self->bus.conn == NULL || self->is_watcher) {
    return;
  }
  DBusMessage* msg = dbus_source_properties_get(
      WATCHER_BUS_NAME, WATCHER_PATH, WATCHER_IFACE, "RegisteredStatusNotifierItems");
  request_t* request = (request_t*)malloc(sizeof(request_t));
  if (request == NULL) {
    if (msg != NULL) {
      dbus_message_unref(msg);
    }
    return;
  }
  *request = (request_t){.kind = REQUEST_WATCHER_ITEMS};
  (void)dbus_source_call(&self->bus,
                         msg,
                         DBUS_TIMEOUT_USE_DEFAULT,
                         handle_watcher_items_reply,
                         request,
                         free);
}

//-------------------------------------------------------------------------------------------------
// Signal handling.
//-------------------------------------------------------------------------------------------------

static void handle_name_owner_changed(systray_t* self, DBusMessageIter* args) {
  const char* name = NULL;
  const char* old_owner = NULL;
  const char* new_owner = NULL;
  if (dbus_message_iter_get_arg_type(args) != DBUS_TYPE_STRING) {
    return;
  }
  dbus_message_iter_get_basic(args, (void*)&name);
  if (!dbus_message_iter_next(args) || dbus_message_iter_get_arg_type(args) != DBUS_TYPE_STRING) {
    return;
  }
  dbus_message_iter_get_basic(args, (void*)&old_owner);
  if (!dbus_message_iter_next(args) || dbus_message_iter_get_arg_type(args) != DBUS_TYPE_STRING) {
    return;
  }
  dbus_message_iter_get_basic(args, (void*)&new_owner);

  if (strcmp(name, WATCHER_BUS_NAME) == 0) {
    if (self->is_watcher) {
      return;
    }
    if (new_owner[0] != 0) {
      register_host(self);
      query_watcher_items(self);
    } else {
      request_watcher_name(self);
    }
    return;
  }

  for (int i = self->num_items - 1; i >= 0; --i) {
    if (strcmp(self->extras[i].owner, name) != 0) {
      continue;
    }
    if (new_owner[0] == 0) {
      remove_item(self, i);
    } else {
      self->extras[i].owner_pending = false;
      resolve_item_owner(self, i);
      request_item_update(self, i);
    }
  }
}

static void handle_properties_changed(systray_t* self, DBusMessage* msg) {
  const char* path = dbus_message_get_path(msg);
  const char* owner = dbus_message_get_sender(msg);
  const int index = find_item_index_by_owner_path(self, owner, path);
  if (index < 0) {
    return;
  }

  DBusMessageIter args;
  if (!dbus_message_iter_init(msg, &args) ||
      dbus_message_iter_get_arg_type(&args) != DBUS_TYPE_STRING) {
    return;
  }
  const char* iface = NULL;
  dbus_message_iter_get_basic(&args, (void*)&iface);
  if (iface == NULL) {
    return;
  }

  if (strcmp(iface, ITEM_IFACE) == 0) {
    request_item_update(self, index);
  } else if (strcmp(iface, MENU_IFACE) == 0) {
    request_menu(self, index);
  }
}

static void handle_item_signal(systray_t* self, DBusMessage* msg) {
  const int index = find_item_index_by_owner_path(
      self, dbus_message_get_sender(msg), dbus_message_get_path(msg));
  if (index >= 0) {
    request_item_update(self, index);
  }
}

static void handle_menu_signal(systray_t* self, DBusMessage* msg) {
  const int index = find_item_index_by_owner_path(
      self, dbus_message_get_sender(msg), dbus_message_get_path(msg));
  if (index < 0) {
    return;
  }
  const char* member = dbus_message_get_member(msg);
  if (member != NULL && strcmp(member, "LayoutUpdated") == 0) {
    request_menu(self, index);
  }
}

static void handle_watcher_signal(systray_t* self, DBusMessage* msg) {
  if (self->is_watcher) {
    return;
  }
  const char* member = dbus_message_get_member(msg);
  if (member == NULL) {
    return;
  }

  DBusMessageIter args;
  const char* name = NULL;
  if (!dbus_message_iter_init(msg, &args) ||
      dbus_message_iter_get_arg_type(&args) != DBUS_TYPE_STRING) {
    return;
  }
  dbus_message_iter_get_basic(&args, (void*)&name);
  if (name == NULL) {
    return;
  }

  if (strcmp(member, "StatusNotifierItemRegistered") == 0) {
    (void)add_item(self, name, NULL);
  } else if (strcmp(member, "StatusNotifierItemUnregistered") == 0) {
    const int index = find_item_index_by_registered_name(self, name);
    if (index >= 0) {
      remove_item(self, index);
    }
  }
}

static DBusHandlerResult on_message(DBusConnection* conn, DBusMessage* msg, void* user_data) {
  systray_t* self = (systray_t*)user_data;
  if (self == NULL) {
    return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
  }

  const int type = dbus_message_get_type(msg);
  if (type == DBUS_MESSAGE_TYPE_METHOD_CALL) {
    if (dbus_message_get_path(msg) != NULL &&
        strcmp(dbus_message_get_path(msg), WATCHER_PATH) == 0) {
      return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
    }
    return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
  }
  if (type != DBUS_MESSAGE_TYPE_SIGNAL) {
    return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
  }

  const char* iface = dbus_message_get_interface(msg);
  const char* member = dbus_message_get_member(msg);
  if (iface == NULL || member == NULL) {
    return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
  }

  if (strcmp(iface, DBUS_INTERFACE_PROPERTIES) == 0 &&
      strcmp(member, "PropertiesChanged") == 0) {
    handle_properties_changed(self, msg);
  } else if (strcmp(iface, DBUS_INTERFACE_DBUS) == 0 &&
             strcmp(member, "NameOwnerChanged") == 0) {
    DBusMessageIter args;
    if (dbus_message_iter_init(msg, &args)) {
      handle_name_owner_changed(self, &args);
    }
  } else if (strcmp(iface, WATCHER_IFACE) == 0) {
    handle_watcher_signal(self, msg);
  } else if (strcmp(iface, ITEM_IFACE) == 0) {
    handle_item_signal(self, msg);
  } else if (strcmp(iface, MENU_IFACE) == 0) {
    handle_menu_signal(self, msg);
  }
  (void)conn;
  return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
}

//-------------------------------------------------------------------------------------------------
// Connection handling.
//-------------------------------------------------------------------------------------------------

static const DBusObjectPathVTable WATCHER_VTABLE = {
    .message_function = on_watcher_method,
};

static void on_request_name_reply(DBusPendingCall* pending, void* user_data) {
  (void)user_data;
  systray_t* self = s_instance;
  DBusMessage* reply = pending != NULL ? dbus_pending_call_steal_reply(pending) : NULL;
  if (self == NULL) {
    if (reply != NULL) {
      dbus_message_unref(reply);
    }
    return;
  }

  self->name_pending = false;
  bool primary = false;
  if (reply != NULL && dbus_message_has_signature(reply, "u")) {
    DBusMessageIter args;
    if (dbus_message_iter_init(reply, &args)) {
      dbus_uint32_t result = 0;
      dbus_message_iter_get_basic(&args, &result);
      primary = result == DBUS_REQUEST_NAME_REPLY_PRIMARY_OWNER ||
                result == DBUS_REQUEST_NAME_REPLY_ALREADY_OWNER;
    }
  }
  if (reply != NULL) {
    dbus_message_unref(reply);
  }

  if (primary) {
    if (!dbus_connection_register_object_path(
            self->bus.conn, WATCHER_PATH, &WATCHER_VTABLE, self)) {
      LOG_WARN("failed to register the StatusNotifierWatcher object");
    }
    self->is_watcher = true;
    emit_watcher_signal(self, "StatusNotifierHostRegistered", NULL);
  } else {
    self->is_watcher = false;
    register_host(self);
    query_watcher_items(self);
  }
}

static void request_watcher_name(systray_t* self) {
  if (self->bus.conn == NULL || self->is_watcher || self->name_pending) {
    return;
  }

  DBusMessage* msg = dbus_message_new_method_call(
      DBUS_SERVICE_DBUS, DBUS_PATH_DBUS, DBUS_INTERFACE_DBUS, "RequestName");
  if (msg == NULL) {
    return;
  }
  DBusMessageIter args;
  dbus_message_iter_init_append(msg, &args);
  const char* name = WATCHER_BUS_NAME;
  const dbus_uint32_t flags = DBUS_NAME_FLAG_DO_NOT_QUEUE;
  if (!dbus_message_iter_append_basic(&args, DBUS_TYPE_STRING, (const void*)&name) ||
      !dbus_message_iter_append_basic(&args, DBUS_TYPE_UINT32, &flags)) {
    dbus_message_unref(msg);
    return;
  }

  self->name_pending = true;
  (void)dbus_source_call(
      &self->bus, msg, DBUS_TIMEOUT_USE_DEFAULT, on_request_name_reply, self, NULL);
}

static void on_connected(void* user_data) {
  systray_t* self = (systray_t*)user_data;
  const char* unique_name = dbus_bus_get_unique_name(self->bus.conn);
  copy_string(self->bus_name, sizeof(self->bus_name), unique_name != NULL ? unique_name : "");
  request_watcher_name(self);
}

static void on_disconnected(void* user_data) {
  systray_t* self = (systray_t*)user_data;
  self->is_watcher = false;
  self->name_pending = false;
  self->bus_name[0] = 0;
  clear_items(self);
}

static const dbus_source_desc_t BUS_DESC = {
    .bus_type = DBUS_BUS_SESSION,
    .match_rules = MATCH_RULES,
    .num_match_rules = NUM_MATCH_RULES,
    .filter = on_message,
    .on_connected = on_connected,
    .on_disconnected = on_disconnected,
    .retry_interval_ms = RETRY_INTERVAL_MS,
};

//-------------------------------------------------------------------------------------------------
// Public API.
//-------------------------------------------------------------------------------------------------

systray_t* systray_create(void) {
  if (s_instance == NULL) {
    s_instance = (systray_t*)calloc(1, sizeof(systray_t));
    if (s_instance == NULL) {
      return NULL;
    }
    dbus_source_init(&s_instance->bus, &BUS_DESC, s_instance);
  }
  ++s_instance->ref_count;
  return s_instance;
}

void systray_destroy(systray_t* self) {
  if (self == NULL || --self->ref_count > 0) {
    return;
  }
  s_instance = NULL;
  dbus_source_close(&self->bus);
  free(self);
}

void systray_update(systray_t* self, uint64_t now_ms) {
  if (self != NULL) {
    dbus_source_update(&self->bus, now_ms);
  }
}

int systray_get_items(systray_t* self, const systray_item_t** items) {
  if (items != NULL) {
    *items = self != NULL ? self->items : NULL;
  }
  return self != NULL ? self->num_items : 0;
}

void systray_request_menu(systray_t* self, int index) {
  if (self != NULL) {
    request_menu(self, index);
  }
}

// Send a method call that has two int arguments. The reply is not needed.
static void send_point_method(systray_t* self, int index, const char* method) {
  if (self == NULL || index < 0 || index >= self->num_items) {
    return;
  }
  item_extra_t* extra = &self->extras[index];
  DBusMessage* msg =
      dbus_message_new_method_call(extra->owner, extra->path, ITEM_IFACE, method);
  if (msg == NULL) {
    return;
  }
  DBusMessageIter args;
  dbus_message_iter_init_append(msg, &args);
  const dbus_int32_t x = 0;
  const dbus_int32_t y = 0;
  if (!dbus_message_iter_append_basic(&args, DBUS_TYPE_INT32, &x) ||
      !dbus_message_iter_append_basic(&args, DBUS_TYPE_INT32, &y)) {
    dbus_message_unref(msg);
    return;
  }
  (void)dbus_source_send(&self->bus, msg);
}

void systray_activate(systray_t* self, int index) {
  send_point_method(self, index, "Activate");
}

void systray_secondary_activate(systray_t* self, int index) {
  send_point_method(self, index, "SecondaryActivate");
}

void systray_context_menu(systray_t* self, int index) {
  send_point_method(self, index, "ContextMenu");
}

void systray_scroll(systray_t* self, int index, int delta, bool horizontal) {
  if (self == NULL || index < 0 || index >= self->num_items) {
    return;
  }
  item_extra_t* extra = &self->extras[index];
  DBusMessage* msg =
      dbus_message_new_method_call(extra->owner, extra->path, ITEM_IFACE, "Scroll");
  if (msg == NULL) {
    return;
  }
  DBusMessageIter args;
  dbus_message_iter_init_append(msg, &args);
  const dbus_int32_t scroll_delta = delta;
  const char* orientation = horizontal ? "horizontal" : "vertical";
  if (!dbus_message_iter_append_basic(&args, DBUS_TYPE_INT32, &scroll_delta) ||
      !dbus_message_iter_append_basic(&args, DBUS_TYPE_STRING, (const void*)&orientation)) {
    dbus_message_unref(msg);
    return;
  }
  (void)dbus_source_send(&self->bus, msg);
}

void systray_menu_event(systray_t* self, int index, int menu_id) {
  if (self == NULL || index < 0 || index >= self->num_items) {
    return;
  }
  item_extra_t* extra = &self->extras[index];
  if (extra->menu_path[0] == 0) {
    return;
  }

  DBusMessage* msg =
      dbus_message_new_method_call(extra->owner, extra->menu_path, MENU_IFACE, "Event");
  if (msg == NULL) {
    return;
  }
  DBusMessageIter args;
  dbus_message_iter_init_append(msg, &args);
  const dbus_int32_t id = menu_id;
  const char* event_id = "clicked";
  const dbus_uint32_t timestamp = (dbus_uint32_t)time_now_ms();
  if (!dbus_message_iter_append_basic(&args, DBUS_TYPE_INT32, &id) ||
      !dbus_message_iter_append_basic(&args, DBUS_TYPE_STRING, (const void*)&event_id)) {
    dbus_message_unref(msg);
    return;
  }
  DBusMessageIter data;
  if (!dbus_message_iter_open_container(&args, DBUS_TYPE_VARIANT, "i", &data)) {
    dbus_message_unref(msg);
    return;
  }
  const dbus_int32_t value = 0;
  if (!dbus_message_iter_append_basic(&data, DBUS_TYPE_INT32, &value) ||
      !dbus_message_iter_close_container(&args, &data) ||
      !dbus_message_iter_append_basic(&args, DBUS_TYPE_UINT32, &timestamp)) {
    dbus_message_unref(msg);
    return;
  }
  (void)dbus_source_send(&self->bus, msg);
}
