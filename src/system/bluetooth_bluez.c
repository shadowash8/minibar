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

#include <system/bluetooth.h>

#include <dbus/dbus.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#ifdef __linux__
#include <fcntl.h>
#include <linux/rfkill.h>
#include <unistd.h>
#endif

#include <base/fd_watch.h>
#include <base/string_utils.h>
#include <base/throttle.h>
#include <base/time_utils.h>
#include <base/wake.h>

#define LOG_MODULE "bluetooth"
#define LOG_ENABLE_DBG 0
#include <base/log.h>

static const char* BLUEZ_BUS_NAME = "org.bluez";
static const char* BLUEZ_ADAPTER_IFACE = "org.bluez.Adapter1";
static const char* BLUEZ_DEVICE_IFACE = "org.bluez.Device1";
static const char* OBJECT_MANAGER_IFACE = "org.freedesktop.DBus.ObjectManager";

// Signals that are needed for tracking the BlueZ objects.
static const char* const MATCH_RULES[] = {
    "type='signal',sender='org.bluez'",
    "type='signal',sender='org.freedesktop.DBus',interface='org.freedesktop.DBus',"
    "member='NameOwnerChanged',arg0='org.bluez'",
};
#define NUM_MATCH_RULES ((int)(sizeof(MATCH_RULES) / sizeof(MATCH_RULES[0])))

#define PENDING_CHECK_MS 250      // Time between checks of the connection while a call is pending.
#define RETRY_INTERVAL_MS 5000    // Time between attempts to connect to the system bus.
#define CONNECT_TIMEOUT_MS 30000  // Timeout for device connect/disconnect requests.
#define POWER_ON_GRACE_MS 1000    // Time to wait for Powered after a successful power on request.
#define DISCOVERY_LEASE_MS 1500   // A discovery runs this long after the last request for it.
#define DISCOVERY_MAX_MS 60000    // Maximum duration of a discovery.
#define MAX_TRACKED_DEVICES 32    // Maximum number of devices that are tracked.
#define OBJECT_PATH_SIZE 96       // E.g. "/org/bluez/hci0/dev_00_11_22_33_44_55".

// A known device, as tracked internally (for all adapters).
typedef struct {
  char path[OBJECT_PATH_SIZE];
  char name[sizeof(((bluetooth_device_t*)0)->name)];
  bool has_name;  // The device has a name (otherwise the name is derived from the address).
  bool paired;
  bool connected;
  bool busy;
  bool seen;  // Used for dropping stale devices during a full refresh.
} tracked_device_t;

// The properties that we care about (of both adapters and devices).
typedef struct {
  const char* alias;
  bool has_name;
  bool has_powered;
  bool powered;
  bool has_paired;
  bool paired;
  bool has_connected;
  bool connected;
} properties_t;

struct bluetooth_s {
  int ref_count;

  DBusConnection* conn;
  int watch_fd;  // The watched connection file descriptor (-1 if none).
  throttle_t retry;
  int num_pending;       // Number of method calls that are waiting for a reply.
  bool refresh_pending;  // A GetManagedObjects call is in flight.
  bool refresh_again;    // Another refresh was requested while one was in flight.

  bool have_adapter;
  char adapter_path[OBJECT_PATH_SIZE];
  bool powered;
  bool power_on_pending;          // The adapter is being turned on (see powering_on).
  uint64_t power_on_deadline_ms;  // Stop waiting for Powered at this time (0: wait for the reply).

  bool discovering;               // A discovery was started, and has not been stopped.
  bool discovery_blocked;         // Don't start a discovery until the requests have paused.
  uint64_t discovery_started_ms;  // When the current discovery was started.
  uint64_t discovery_until_ms;    // When the current discovery request expires.
  tracked_device_t devices[MAX_TRACKED_DEVICES];
  int num_devices;

  bool dirty;  // The public state needs to be rebuilt.
  bluetooth_state_t state;
  char state_paths[BLUETOOTH_MAX_DEVICES][OBJECT_PATH_SIZE];
};

// All controllers share a single instance (and thus a single D-Bus connection).
static bluetooth_t* s_instance;

//-------------------------------------------------------------------------------------------------
// State tracking.
//-------------------------------------------------------------------------------------------------

static tracked_device_t* find_device(bluetooth_t* self, const char* path) {
  for (int i = 0; i < self->num_devices; ++i) {
    if (strcmp(self->devices[i].path, path) == 0) {
      return &self->devices[i];
    }
  }
  return NULL;
}

static void remove_device(bluetooth_t* self, tracked_device_t* dev) {
  *dev = self->devices[--self->num_devices];
  self->dirty = true;
}

static tracked_device_t* add_device(bluetooth_t* self, const char* path, bool paired) {
  if (strlen(path) >= OBJECT_PATH_SIZE) {
    LOG_WARN("unable to track the device %s", path);
    return NULL;
  }
  tracked_device_t* dev = NULL;
  if (self->num_devices < MAX_TRACKED_DEVICES) {
    dev = &self->devices[self->num_devices++];
  } else if (paired) {
    // Paired devices are more important than nearby devices: replace an unpaired device.
    for (int i = 0; i < self->num_devices && dev == NULL; ++i) {
      if (!self->devices[i].paired) {
        dev = &self->devices[i];
      }
    }
  }
  if (dev == NULL) {
    // This is expected for nearby devices in crowded places.
    LOG_DBG("unable to track the device %s", path);
    return NULL;
  }
  *dev = (tracked_device_t){.paired = paired};
  (void)str_copy(dev->path, path, sizeof(dev->path));
  self->dirty = true;
  return dev;
}

static void clear_objects(bluetooth_t* self) {
  self->dirty = self->dirty || self->have_adapter || self->num_devices > 0 || self->discovering;
  self->have_adapter = false;
  self->powered = false;
  self->power_on_pending = false;
  self->discovering = false;
  self->num_devices = 0;
}

static bool device_belongs_to_adapter(const bluetooth_t* self, const tracked_device_t* dev) {
  const size_t len = strlen(self->adapter_path);
  return strncmp(dev->path, self->adapter_path, len) == 0 && dev->path[len] == '/';
}

static int compare_devices(const void* a, const void* b) {
  const tracked_device_t* dev_a = *(const tracked_device_t* const*)a;
  const tracked_device_t* dev_b = *(const tracked_device_t* const*)b;
  if (dev_a->connected != dev_b->connected) {
    return dev_a->connected ? -1 : 1;
  }
  if (dev_a->paired != dev_b->paired) {
    return dev_a->paired ? -1 : 1;
  }
  const int name_order = strcasecmp(dev_a->name, dev_b->name);
  return name_order != 0 ? name_order : strcmp(dev_a->path, dev_b->path);
}

// Rebuild the public state from the tracked objects.
static void rebuild_state(bluetooth_t* self) {
  self->dirty = false;
  self->state = (bluetooth_state_t){.present = self->have_adapter};
  if (!self->have_adapter) {
    return;
  }
  self->state.powered = self->powered;
  self->state.powering_on = self->power_on_pending && !self->powered;
  self->state.discovering = self->discovering;

  // Unpaired devices without a name are not shown (their names are just addresses).
  const tracked_device_t* sorted[MAX_TRACKED_DEVICES];
  int count = 0;
  for (int i = 0; i < self->num_devices; ++i) {
    const tracked_device_t* dev = &self->devices[i];
    if (device_belongs_to_adapter(self, dev) && (dev->paired || dev->has_name)) {
      sorted[count++] = &self->devices[i];
    }
  }
  // NOLINTNEXTLINE(bugprone-sizeof-expression): The array holds pointers, which are sorted.
  qsort((void*)sorted, (size_t)count, sizeof(sorted[0]), compare_devices);
  if (count > BLUETOOTH_MAX_DEVICES) {
    count = BLUETOOTH_MAX_DEVICES;
  }

  for (int i = 0; i < count; ++i) {
    bluetooth_device_t* dst = &self->state.devices[i];
    (void)str_copy(dst->name, sorted[i]->name, sizeof(dst->name));
    dst->paired = sorted[i]->paired;
    dst->connected = sorted[i]->connected;
    dst->busy = sorted[i]->busy;
    (void)str_copy(self->state_paths[i], sorted[i]->path, OBJECT_PATH_SIZE);
  }
  self->state.num_devices = count;
}

//-------------------------------------------------------------------------------------------------
// D-Bus message parsing.
//-------------------------------------------------------------------------------------------------

static void request_refresh(bluetooth_t* self);

// Parse a property dictionary, a{sv}. The iterator shall point at the array.
static properties_t parse_properties(DBusMessageIter* dict) {
  properties_t props = {0};
  if (dbus_message_iter_get_arg_type(dict) != DBUS_TYPE_ARRAY) {
    return props;
  }

  DBusMessageIter array;
  dbus_message_iter_recurse(dict, &array);
  for (; dbus_message_iter_get_arg_type(&array) == DBUS_TYPE_DICT_ENTRY;
       dbus_message_iter_next(&array)) {
    DBusMessageIter entry;
    dbus_message_iter_recurse(&array, &entry);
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

    if (type == DBUS_TYPE_STRING) {
      if (strcmp(key, "Alias") == 0) {
        dbus_message_iter_get_basic(&value, (void*)&props.alias);
      } else if (strcmp(key, "Name") == 0) {
        props.has_name = true;
      }
    } else if (type == DBUS_TYPE_BOOLEAN) {
      dbus_bool_t flag = FALSE;
      dbus_message_iter_get_basic(&value, &flag);
      if (strcmp(key, "Powered") == 0) {
        props.has_powered = true;
        props.powered = flag != FALSE;
      } else if (strcmp(key, "Paired") == 0) {
        props.has_paired = true;
        props.paired = flag != FALSE;
      } else if (strcmp(key, "Connected") == 0) {
        props.has_connected = true;
        props.connected = flag != FALSE;
      }
    }
  }
  return props;
}

static void apply_adapter_properties(bluetooth_t* self,
                                     const char* path,
                                     const properties_t* props,
                                     bool complete) {
  // Use the adapter with the lowest object path (e.g. hci0). An adapter can only be adopted when
  // all of its properties are known.
  if (complete && strlen(path) < OBJECT_PATH_SIZE &&
      (!self->have_adapter || strcmp(path, self->adapter_path) < 0)) {
    if (strcmp(path, self->adapter_path) != 0) {
      // A discovery that we started on another adapter is no longer tracked.
      self->discovering = false;
    }
    (void)str_copy(self->adapter_path, path, sizeof(self->adapter_path));
    self->have_adapter = true;
    self->powered = false;
    self->dirty = true;
  }
  if (!self->have_adapter || strcmp(path, self->adapter_path) != 0) {
    return;
  }
  if (props->has_powered && props->powered != self->powered) {
    self->powered = props->powered;
    self->dirty = true;
    if (self->powered) {
      self->power_on_pending = false;
    } else {
      // BlueZ stops the discovery when the adapter is turned off.
      self->discovering = false;
    }
  }
}

static void apply_device_properties(bluetooth_t* self,
                                    const char* path,
                                    const properties_t* props,
                                    bool complete) {
  // Devices are tracked until BlueZ removes them (unpaired devices are removed a while after a
  // discovery has ended).
  tracked_device_t* dev = find_device(self, path);
  if (dev == NULL) {
    if (!complete) {
      // A device that we could not track (see add_device()) was paired: get all of its
      // properties, so that it can replace an unpaired device.
      if (props->has_paired && props->paired) {
        request_refresh(self);
      }
      return;
    }
    dev = add_device(self, path, props->paired);
    if (dev == NULL) {
      return;
    }
  }
  dev->seen = true;

  if ((complete || props->has_paired) && props->paired != dev->paired) {
    dev->paired = props->paired;
    self->dirty = true;
  }
  if (props->has_name && !dev->has_name) {
    dev->has_name = true;
    self->dirty = true;
  }

  if (props->alias != NULL && strcmp(props->alias, dev->name) != 0) {
    (void)str_copy(dev->name, props->alias, sizeof(dev->name));
    self->dirty = true;
  }
  if (props->has_connected && props->connected != dev->connected) {
    dev->connected = props->connected;
    self->dirty = true;
  }
}

// Apply the properties of one interface of an object. The iterator shall point at an a{sv} array.
// If complete is true, the dictionary holds all the properties of the interface (otherwise only
// the properties that changed).
static void apply_properties(bluetooth_t* self,
                             const char* path,
                             const char* iface,
                             DBusMessageIter* dict,
                             bool complete) {
  const bool is_adapter = strcmp(iface, BLUEZ_ADAPTER_IFACE) == 0;
  if (!is_adapter && strcmp(iface, BLUEZ_DEVICE_IFACE) != 0) {
    return;
  }
  const properties_t props = parse_properties(dict);
  if (is_adapter) {
    apply_adapter_properties(self, path, &props, complete);
  } else {
    apply_device_properties(self, path, &props, complete);
  }
}

// Apply all the interfaces of an object. The iterator shall point at an a{sa{sv}} array.
static void apply_interfaces(bluetooth_t* self, const char* path, DBusMessageIter* ifaces) {
  if (dbus_message_iter_get_arg_type(ifaces) != DBUS_TYPE_ARRAY) {
    return;
  }
  DBusMessageIter array;
  dbus_message_iter_recurse(ifaces, &array);
  for (; dbus_message_iter_get_arg_type(&array) == DBUS_TYPE_DICT_ENTRY;
       dbus_message_iter_next(&array)) {
    DBusMessageIter entry;
    dbus_message_iter_recurse(&array, &entry);
    if (dbus_message_iter_get_arg_type(&entry) != DBUS_TYPE_STRING) {
      continue;
    }
    const char* iface = NULL;
    dbus_message_iter_get_basic(&entry, (void*)&iface);
    if (dbus_message_iter_next(&entry)) {
      apply_properties(self, path, iface, &entry, true);
    }
  }
}

// Get an object path (or string) argument. The iterator is advanced to the next argument.
static const char* next_string_arg(DBusMessageIter* it, int type) {
  if (dbus_message_iter_get_arg_type(it) != type) {
    return NULL;
  }
  const char* str = NULL;
  dbus_message_iter_get_basic(it, (void*)&str);
  dbus_message_iter_next(it);
  return str;
}

//-------------------------------------------------------------------------------------------------
// Full refresh (GetManagedObjects).
//-------------------------------------------------------------------------------------------------

static void handle_managed_objects(bluetooth_t* self, DBusMessage* reply) {
  if (!dbus_message_has_signature(reply, "a{oa{sa{sv}}}")) {
    // An error reply: BlueZ is not running (or not installed).
    LOG_DBG("GetManagedObjects failed");
    clear_objects(self);
    return;
  }

  // Rebuild the adapter selection, and detect devices that are no longer there.
  const bool had_adapter = self->have_adapter;
  self->have_adapter = false;
  for (int i = 0; i < self->num_devices; ++i) {
    self->devices[i].seen = false;
  }

  // The reply is a dictionary of objects, a{oa{sa{sv}}}.
  DBusMessageIter args;
  if (dbus_message_iter_init(reply, &args) &&
      dbus_message_iter_get_arg_type(&args) == DBUS_TYPE_ARRAY) {
    DBusMessageIter objects;
    dbus_message_iter_recurse(&args, &objects);
    for (; dbus_message_iter_get_arg_type(&objects) == DBUS_TYPE_DICT_ENTRY;
         dbus_message_iter_next(&objects)) {
      DBusMessageIter entry;
      dbus_message_iter_recurse(&objects, &entry);
      const char* path = next_string_arg(&entry, DBUS_TYPE_OBJECT_PATH);
      if (path != NULL) {
        apply_interfaces(self, path, &entry);
      }
    }
  }

  int num_seen = 0;
  for (int i = 0; i < self->num_devices && i < MAX_TRACKED_DEVICES; ++i) {
    if (self->devices[i].seen) {
      self->devices[num_seen++] = self->devices[i];
    }
  }
  self->dirty = self->dirty || num_seen != self->num_devices;
  self->num_devices = num_seen;
  if (!self->have_adapter) {
    self->powered = false;
    self->discovering = false;
    self->dirty = self->dirty || had_adapter;
  }
}

// Called when the reply of a method call has arrived (or the call has timed out).
static void call_finished(bluetooth_t* self) {
  if (self->num_pending > 0) {
    --self->num_pending;
  }
}

static void on_managed_objects_reply(DBusPendingCall* pending, void* user_data) {
  (void)user_data;
  bluetooth_t* self = s_instance;
  DBusMessage* reply = dbus_pending_call_steal_reply(pending);
  if (self != NULL) {
    call_finished(self);
    self->refresh_pending = false;
    if (reply != NULL) {
      handle_managed_objects(self, reply);
    }
    if (self->refresh_again) {
      request_refresh(self);
    }
  }
  if (reply != NULL) {
    dbus_message_unref(reply);
  }
}

// Send a method call to BlueZ without waiting for the reply. BlueZ is never auto-started.
static bool send_async(bluetooth_t* self,
                       DBusMessage* msg,
                       int timeout_ms,
                       DBusPendingCallNotifyFunction notify,
                       void* user_data,
                       DBusFreeFunction free_user_data) {
  bool ok = false;
  DBusPendingCall* pending = NULL;
  dbus_message_set_auto_start(msg, FALSE);
  if (dbus_connection_send_with_reply(self->conn, msg, &pending, timeout_ms) && pending != NULL) {
    ok = dbus_pending_call_set_notify(pending, notify, user_data, free_user_data) != FALSE;
    // The connection keeps the pending call alive until it has completed.
    dbus_pending_call_unref(pending);
  }
  if (ok) {
    ++self->num_pending;
    // Send the call right away (the connection is only serviced when there is something to read).
    dbus_connection_flush(self->conn);
  }
  dbus_message_unref(msg);
  if (!ok && free_user_data != NULL) {
    free_user_data(user_data);
  }
  return ok;
}

// Asynchronously query all BlueZ objects.
static void request_refresh(bluetooth_t* self) {
  if (self->conn == NULL) {
    return;
  }
  if (self->refresh_pending) {
    self->refresh_again = true;
    return;
  }
  self->refresh_again = false;

  DBusMessage* msg =
      dbus_message_new_method_call(BLUEZ_BUS_NAME, "/", OBJECT_MANAGER_IFACE, "GetManagedObjects");
  if (msg == NULL) {
    return;
  }
  self->refresh_pending =
      send_async(self, msg, DBUS_TIMEOUT_USE_DEFAULT, on_managed_objects_reply, NULL, NULL);
}

//-------------------------------------------------------------------------------------------------
// Signal handling.
//-------------------------------------------------------------------------------------------------

static void handle_interfaces_removed(bluetooth_t* self, DBusMessageIter* args) {
  const char* path = next_string_arg(args, DBUS_TYPE_OBJECT_PATH);
  if (path == NULL || dbus_message_iter_get_arg_type(args) != DBUS_TYPE_ARRAY) {
    return;
  }
  DBusMessageIter ifaces;
  dbus_message_iter_recurse(args, &ifaces);
  for (const char* iface = NULL; (iface = next_string_arg(&ifaces, DBUS_TYPE_STRING)) != NULL;) {
    if (strcmp(iface, BLUEZ_DEVICE_IFACE) == 0) {
      tracked_device_t* dev = find_device(self, path);
      if (dev != NULL) {
        remove_device(self, dev);
      }
    } else if (strcmp(iface, BLUEZ_ADAPTER_IFACE) == 0 && self->have_adapter &&
               strcmp(path, self->adapter_path) == 0) {
      // Our adapter went away. There may be another one that we can use.
      self->have_adapter = false;
      self->powered = false;
      self->discovering = false;
      self->dirty = true;
      request_refresh(self);
    }
  }
}

static void handle_name_owner_changed(bluetooth_t* self, DBusMessageIter* args) {
  const char* name = next_string_arg(args, DBUS_TYPE_STRING);
  const char* old_owner = next_string_arg(args, DBUS_TYPE_STRING);
  const char* new_owner = next_string_arg(args, DBUS_TYPE_STRING);
  if (name == NULL || old_owner == NULL || new_owner == NULL || strcmp(name, BLUEZ_BUS_NAME) != 0) {
    return;
  }
  // BlueZ was stopped and/or started: all the objects that we know of are gone.
  clear_objects(self);
  if (new_owner[0] != '\0') {
    request_refresh(self);
  }
}

static DBusHandlerResult on_message(DBusConnection* conn, DBusMessage* msg, void* user_data) {
  (void)conn;
  bluetooth_t* self = (bluetooth_t*)user_data;
  DBusMessageIter args;
  if (!dbus_message_iter_init(msg, &args)) {
    return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
  }

  // The messages are identified by their signatures rather than by their interface and member
  // names. The signatures of the signals that we subscribe to are unique (also among the method
  // replies that we get), and this validates the argument types at the same time.
  if (dbus_message_has_signature(msg, "sa{sv}as")) {
    // org.freedesktop.DBus.Properties.PropertiesChanged
    const char* path = dbus_message_get_path(msg);
    const char* iface = next_string_arg(&args, DBUS_TYPE_STRING);
    if (path != NULL && iface != NULL) {
      apply_properties(self, path, iface, &args, false);
    }
  } else if (dbus_message_has_signature(msg, "oa{sa{sv}}")) {
    // org.freedesktop.DBus.ObjectManager.InterfacesAdded
    const char* path = next_string_arg(&args, DBUS_TYPE_OBJECT_PATH);
    if (path != NULL) {
      apply_interfaces(self, path, &args);
    }
  } else if (dbus_message_has_signature(msg, "oas")) {
    // org.freedesktop.DBus.ObjectManager.InterfacesRemoved
    handle_interfaces_removed(self, &args);
  } else if (dbus_message_has_signature(msg, "sss")) {
    // org.freedesktop.DBus.NameOwnerChanged
    handle_name_owner_changed(self, &args);
  }
  return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
}

//-------------------------------------------------------------------------------------------------
// Connection handling.
//-------------------------------------------------------------------------------------------------

static void disconnect_bus(bluetooth_t* self) {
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
  self->num_pending = 0;
  self->refresh_pending = false;
  self->refresh_again = false;
  clear_objects(self);
}

// Receive and handle incoming messages without blocking.
static void service_connection(bluetooth_t* self, uint64_t now_ms) {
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
}

// Called by the main loop when the connection is readable.
static void on_bus_readable(void* user_data) {
  bluetooth_t* self = (bluetooth_t*)user_data;
  service_connection(self, time_now_ms());
  if (self->dirty) {
    rebuild_state(self);
  }
}

static void connect_bus(bluetooth_t* self) {
  // Use a private connection, so that other users of the shared system bus connection (which use
  // blocking calls) are not affected by our message filter and signal subscriptions.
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
    dbus_connection_close(self->conn);
    dbus_connection_unref(self->conn);
    self->conn = NULL;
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

  request_refresh(self);
}

//-------------------------------------------------------------------------------------------------
// Requests.
//-------------------------------------------------------------------------------------------------

// Called when a request has finished. The user data is the path of the device that the request
// was for (or NULL).
static void on_request_reply(DBusPendingCall* pending, void* user_data) {
  const char* path = (const char*)user_data;
  bluetooth_t* self = s_instance;
  DBusMessage* reply = dbus_pending_call_steal_reply(pending);
  if (reply != NULL) {
    // The requests do not return anything, so a reply with a string is an error message.
    const char* text = NULL;
    if (dbus_message_get_args(reply, NULL, DBUS_TYPE_STRING, &text, DBUS_TYPE_INVALID)) {
      LOG_WARN("request failed: %s", text);
    }
    dbus_message_unref(reply);
  }
  if (self != NULL) {
    call_finished(self);
  }
  if (self != NULL && path != NULL) {
    tracked_device_t* dev = find_device(self, path);
    if (dev != NULL && dev->busy) {
      dev->busy = false;
      self->dirty = true;
    }
  }
}

// Called when a request to turn the adapter on has finished.
static void on_power_on_reply(DBusPendingCall* pending, void* user_data) {
  (void)user_data;
  bluetooth_t* self = s_instance;
  DBusMessage* reply = dbus_pending_call_steal_reply(pending);
  const bool failed = reply == NULL || dbus_message_get_type(reply) == DBUS_MESSAGE_TYPE_ERROR;
  if (reply != NULL) {
    const char* text = NULL;
    if (failed && dbus_message_get_args(reply, NULL, DBUS_TYPE_STRING, &text, DBUS_TYPE_INVALID)) {
      LOG_WARN("request failed: %s", text);
    }
    dbus_message_unref(reply);
  }
  if (self != NULL) {
    call_finished(self);
  }
  if (self == NULL || !self->power_on_pending) {
    return;
  }
  if (failed) {
    self->power_on_pending = false;
    self->dirty = true;
  } else {
    // The Powered signal may arrive after the reply. Keep reporting that the adapter is being
    // turned on until it does, so that the shown state does not flicker.
    self->power_on_deadline_ms = time_now_ms() + POWER_ON_GRACE_MS;
  }
}

// Called when a StartDiscovery request has finished.
static void on_start_discovery_reply(DBusPendingCall* pending, void* user_data) {
  (void)user_data;
  bluetooth_t* self = s_instance;
  DBusMessage* reply = dbus_pending_call_steal_reply(pending);
  const bool failed = reply == NULL || dbus_message_get_type(reply) == DBUS_MESSAGE_TYPE_ERROR;
  if (failed) {
    LOG_DBG("StartDiscovery failed: %s",
            reply != NULL ? dbus_message_get_error_name(reply) : "no reply");
  }
  if (reply != NULL) {
    dbus_message_unref(reply);
  }
  if (self != NULL) {
    call_finished(self);
    if (failed && self->discovering) {
      // Don't retry until the requests have paused (e.g. the next time that a menu is opened).
      self->discovering = false;
      self->discovery_blocked = true;
      self->dirty = true;
    }
  }
}

// Start or stop a discovery on the adapter.
static void send_discovery_request(bluetooth_t* self, bool start) {
  DBusMessage* msg = dbus_message_new_method_call(BLUEZ_BUS_NAME,
                                                  self->adapter_path,
                                                  BLUEZ_ADAPTER_IFACE,
                                                  start ? "StartDiscovery" : "StopDiscovery");
  if (msg == NULL) {
    return;
  }
  if (start) {
    self->discovering =
        send_async(self, msg, DBUS_TIMEOUT_USE_DEFAULT, on_start_discovery_reply, NULL, NULL);
    self->dirty = self->dirty || self->discovering;
  } else {
    (void)send_async(self, msg, DBUS_TIMEOUT_USE_DEFAULT, on_request_reply, NULL, NULL);
  }
}

// Stop the discovery if it is no longer requested, or if it has been running for too long.
static void update_discovery(bluetooth_t* self, uint64_t now_ms) {
  if (!self->discovering) {
    return;
  }
  const bool expired = now_ms >= self->discovery_until_ms;
  if (expired || now_ms - self->discovery_started_ms >= DISCOVERY_MAX_MS) {
    LOG_DBG("stopping the discovery");
    self->discovering = false;
    self->discovery_blocked = !expired;
    self->dirty = true;
    if (self->conn != NULL && self->have_adapter) {
      send_discovery_request(self, false);
    }
  }
}

// Clear the bluetooth soft block (e.g. after "rfkill block bluetooth" or airplane mode), since
// an adapter can not be turned on while it is blocked. This is a best effort: it requires write
// access to /dev/rfkill, which is usually granted to the users of the active seat.
static void unblock_rfkill(void) {
#ifdef __linux__
  const int fd = open("/dev/rfkill", O_WRONLY | O_CLOEXEC | O_NONBLOCK);
  if (fd < 0) {
    return;
  }
  const struct rfkill_event event = {
      .type = RFKILL_TYPE_BLUETOOTH,
      .op = RFKILL_OP_CHANGE_ALL,
      .soft = 0,
  };
  if (write(fd, &event, sizeof(event)) < 0) {
    LOG_DBG("failed to clear the bluetooth rfkill block");
  }
  (void)close(fd);
#endif
}

//-------------------------------------------------------------------------------------------------
// Public API.
//-------------------------------------------------------------------------------------------------

bluetooth_t* bluetooth_create(void) {
  if (s_instance == NULL) {
    s_instance = (bluetooth_t*)calloc(1, sizeof(bluetooth_t));
    if (s_instance == NULL) {
      return NULL;
    }
    throttle_init(&s_instance->retry, RETRY_INTERVAL_MS);
    s_instance->watch_fd = -1;
  }
  ++s_instance->ref_count;
  return s_instance;
}

void bluetooth_destroy(bluetooth_t* self) {
  if (self == NULL || --self->ref_count > 0) {
    return;
  }
  // Pending calls may complete (as failed) when the connection is closed.
  s_instance = NULL;
  disconnect_bus(self);
  free(self);
}

void bluetooth_update(bluetooth_t* self, uint64_t now_ms) {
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

  if (self->power_on_pending && self->power_on_deadline_ms != 0) {
    if (now_ms >= self->power_on_deadline_ms) {
      self->power_on_pending = false;
      self->dirty = true;
    } else {
      wake_at(self->power_on_deadline_ms);
    }
  }

  update_discovery(self, now_ms);
  if (self->discovering) {
    const uint64_t max_ms = self->discovery_started_ms + DISCOVERY_MAX_MS;
    wake_at(self->discovery_until_ms < max_ms ? self->discovery_until_ms : max_ms);
  }

  if (self->dirty) {
    rebuild_state(self);
  }
}

const bluetooth_state_t* bluetooth_get_state(const bluetooth_t* self) {
  return &self->state;
}

void bluetooth_request_discovery(bluetooth_t* self, uint64_t now_ms) {
  // A discovery that was stopped (after DISCOVERY_MAX_MS, or after a failure) is not restarted
  // until the requests have paused.
  if (now_ms >= self->discovery_until_ms) {
    self->discovery_blocked = false;
  }
  self->discovery_until_ms = now_ms + DISCOVERY_LEASE_MS;
  if (self->discovering || self->discovery_blocked || self->conn == NULL || !self->have_adapter ||
      !self->powered) {
    return;
  }

  LOG_DBG("starting a discovery");
  self->discovery_started_ms = now_ms;
  send_discovery_request(self, true);
}

void bluetooth_set_powered(bluetooth_t* self, bool powered) {
  if (self->conn == NULL || !self->have_adapter) {
    return;
  }
  if (powered) {
    unblock_rfkill();
  }

  DBusMessage* msg = dbus_message_new_method_call(
      BLUEZ_BUS_NAME, self->adapter_path, DBUS_INTERFACE_PROPERTIES, "Set");
  if (msg == NULL) {
    return;
  }
  const char* prop = "Powered";
  const dbus_bool_t value = powered ? TRUE : FALSE;
  DBusMessageIter args;
  DBusMessageIter variant;
  dbus_message_iter_init_append(msg, &args);
  if (!dbus_message_iter_append_basic(&args, DBUS_TYPE_STRING, (const void*)&BLUEZ_ADAPTER_IFACE) ||
      !dbus_message_iter_append_basic(&args, DBUS_TYPE_STRING, (const void*)&prop) ||
      !dbus_message_iter_open_container(&args, DBUS_TYPE_VARIANT, "b", &variant) ||
      !dbus_message_iter_append_basic(&variant, DBUS_TYPE_BOOLEAN, &value) ||
      !dbus_message_iter_close_container(&args, &variant)) {
    dbus_message_unref(msg);
    return;
  }
  // Turning the adapter on takes a while, so it is reported as being turned on right away (see
  // bluetooth_state_t::powering_on).
  if (self->power_on_pending && !powered) {
    self->power_on_pending = false;
    self->dirty = true;
  }
  if (send_async(self,
                 msg,
                 DBUS_TIMEOUT_USE_DEFAULT,
                 powered ? on_power_on_reply : on_request_reply,
                 NULL,
                 NULL) &&
      powered && !self->powered) {
    self->power_on_pending = true;
    self->power_on_deadline_ms = 0;
    self->dirty = true;
  }
}

void bluetooth_set_connected(bluetooth_t* self, int device_index, bool connected) {
  if (self->conn == NULL || device_index < 0 || device_index >= self->state.num_devices) {
    return;
  }
  tracked_device_t* dev = find_device(self, self->state_paths[device_index]);
  if (dev == NULL || dev->busy || !dev->paired) {
    return;
  }

  DBusMessage* msg = dbus_message_new_method_call(
      BLUEZ_BUS_NAME, dev->path, BLUEZ_DEVICE_IFACE, connected ? "Connect" : "Disconnect");
  char* path = strdup(dev->path);
  if (msg == NULL || path == NULL) {
    if (msg != NULL) {
      dbus_message_unref(msg);
    }
    free(path);
    return;
  }
  if (send_async(self, msg, CONNECT_TIMEOUT_MS, on_request_reply, path, free)) {
    dev->busy = true;
    self->dirty = true;
  }
}
