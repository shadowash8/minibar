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

#include <system/dbus_source.h>
#include <system/network.h>

#include <dbus/dbus.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <base/throttle.h>
#include <base/time_utils.h>
#include <base/wake.h>

#define LOG_MODULE "network"
#define LOG_ENABLE_DBG 0
#include <base/log.h>

#include "network_internal.h"

//-------------------------------------------------------------------------------------------------
// NetworkManager backend (D-Bus).
//-------------------------------------------------------------------------------------------------

// NM DeviceType
#define NM_DEVICE_TYPE_ETHERNET 1
#define NM_DEVICE_TYPE_WIFI 2

// NM DeviceState
#define NM_DEVICE_STATE_ACTIVATED 100

// NM ConnectivityState
#define NM_CONNECTIVITY_UNKNOWN 0
#define NM_CONNECTIVITY_NONE 1
#define NM_CONNECTIVITY_PORTAL 2
#define NM_CONNECTIVITY_LIMITED 3
#define NM_CONNECTIVITY_FULL 4

// NM 802-11 AP flags: an AP requires no password if this bit is not set and it advertises no
// WPA/RSN capabilities.
#define NM_802_11_AP_FLAGS_PRIVACY 0x1

#define WIFI_SCAN_INTERVAL_MS 10000      // Minimum time between WiFi scan requests (ms).
#define RECONNECT_INTERVAL_MS 5000       // Time between attempts to connect to the system bus (ms).
#define CONTROL_CONFIRM_TIMEOUT_MS 5000  // Stop waiting for NetworkManager to confirm a request.

static const char* NM_BUS_NAME = "org.freedesktop.NetworkManager";
static const char* NM_IFACE = "org.freedesktop.NetworkManager";
static const char* NM_OBJECT_PATH = "/org/freedesktop/NetworkManager";
static const char* NM_DEVICES_PATH_PREFIX = "/org/freedesktop/NetworkManager/Devices/";

static const char* NM_DEVICE_IFACE = "org.freedesktop.NetworkManager.Device";
static const char* NM_WIRELESS_IFACE = "org.freedesktop.NetworkManager.Device.Wireless";
static const char* NM_AP_IFACE = "org.freedesktop.NetworkManager.AccessPoint";
static const char* NM_ACTIVE_CONN_IFACE = "org.freedesktop.NetworkManager.Connection.Active";
static const char* NM_SETTINGS_IFACE = "org.freedesktop.NetworkManager.Settings";
static const char* NM_SETTINGS_CONN_IFACE = "org.freedesktop.NetworkManager.Settings.Connection";
static const char* NM_SETTINGS_PATH = "/org/freedesktop/NetworkManager/Settings";

// Signals that are needed for tracking the network status.
static const char* const NM_MATCH_RULES[] = {
    "type='signal',sender='org.freedesktop.NetworkManager',"
    "interface='org.freedesktop.DBus.Properties',member='PropertiesChanged'",
    "type='signal',sender='org.freedesktop.DBus',interface='org.freedesktop.DBus',"
    "member='NameOwnerChanged',arg0='org.freedesktop.NetworkManager'",
    "type='signal',sender='org.freedesktop.NetworkManager',"
    "interface='org.freedesktop.NetworkManager',member='DeviceAdded'",
    "type='signal',sender='org.freedesktop.NetworkManager',"
    "interface='org.freedesktop.NetworkManager',member='DeviceRemoved'",
    "type='signal',sender='org.freedesktop.NetworkManager',"
    "interface='org.freedesktop.NetworkManager.Settings'",
    "type='signal',sender='org.freedesktop.NetworkManager',"
    "interface='org.freedesktop.NetworkManager.Settings.Connection'",
};
#define NUM_NM_MATCH_RULES ((int)(sizeof(NM_MATCH_RULES) / sizeof(NM_MATCH_RULES[0])))

bool network_nm_is_status_change(const char* path, const char* iface, const char* active_ap_path) {
  if (path == NULL || iface == NULL) {
    return false;
  }

  // The NetworkManager object: device list, connectivity and the WiFi radio state.
  if (strcmp(path, NM_OBJECT_PATH) == 0) {
    return strcmp(iface, NM_IFACE) == 0;
  }

  // The devices: state, active connection, IP configuration and active access point. Other
  // interfaces (e.g. the traffic statistics, that may change several times per second) are ignored.
  if (strncmp(path, NM_DEVICES_PATH_PREFIX, strlen(NM_DEVICES_PATH_PREFIX)) == 0) {
    return strcmp(iface, NM_DEVICE_IFACE) == 0 || strcmp(iface, NM_WIRELESS_IFACE) == 0 ||
           strcmp(iface, "org.freedesktop.NetworkManager.Device.Wired") == 0;
  }

  // The active access point: signal strength and SSID. All other access points are ignored.
  return active_ap_path != NULL && active_ap_path[0] != '\0' && strcmp(path, active_ap_path) == 0;
}

static void fallback_to_rtnetlink(network_t* self) {
#ifdef HAS_RTNETLINK
  network_status_t status = {
      .strength = -1,
      .internet_status = NETWORK_INTERNET_UNKNOWN,
  };
  network_rtnetlink_get_status(&status);
  self->raw_status = status;
#endif
  self->nm_tracked = false;
}

static const char* connection_cache_lookup(const network_t* self, const char* path) {
  for (int i = 0; i < NM_WIFI_MAX_CONNECTIONS; ++i) {
    const nm_connection_cache_t* entry = &self->nm_connections[i];
    if (entry->valid && strcmp(entry->path, path) == 0) {
      return entry->ssid;
    }
  }
  return NULL;
}

static void connection_cache_store(network_t* self, const char* path, const char* ssid) {
  int free_slot = -1;
  for (int i = 0; i < NM_WIFI_MAX_CONNECTIONS; ++i) {
    nm_connection_cache_t* entry = &self->nm_connections[i];
    if (entry->valid && strcmp(entry->path, path) == 0) {
      (void)snprintf(entry->ssid, sizeof(entry->ssid), "%s", ssid);
      return;
    }
    if (!entry->valid && free_slot < 0) {
      free_slot = i;
    }
  }

  if (free_slot < 0) {
    // There are more profiles than cache slots. Replace one of them deterministically.
    unsigned hash = 0;
    for (const char* p = path; *p != '\0'; ++p) {
      hash = hash * 31U + (unsigned char)*p;
    }
    free_slot = (int)(hash % NM_WIFI_MAX_CONNECTIONS);
  }

  nm_connection_cache_t* entry = &self->nm_connections[free_slot];
  entry->valid = true;
  (void)snprintf(entry->path, sizeof(entry->path), "%s", path);
  (void)snprintf(entry->ssid, sizeof(entry->ssid), "%s", ssid);
}

static void clear_connection_cache(network_t* self) {
  memset(self->nm_connections, 0, sizeof(self->nm_connections));
}

static void clear_cached_devices(network_t* self) {
  self->nm_num_devices = 0;
  self->wifi_dev_path[0] = '\0';
  self->lan_dev_path[0] = '\0';
  self->lan_conn_path[0] = '\0';
  self->lan_ac_path[0] = '\0';
  self->active_ap_path[0] = '\0';
  clear_connection_cache(self);
}

// Called for every message that is received on the system bus connection.
static DBusHandlerResult on_message(DBusConnection* conn, DBusMessage* msg, void* user_data) {
  (void)conn;
  network_t* self = (network_t*)user_data;
  if (dbus_message_is_signal(msg, DBUS_INTERFACE_DBUS, "NameOwnerChanged")) {
    // NetworkManager came back (or went away): everything we know about its objects is stale. An
    // in-flight query is left alone; its next request will fail and start the fallback path.
    clear_cached_devices(self);
    self->nm_dirty = true;
  } else if (dbus_message_is_signal(msg, NM_IFACE, "DeviceAdded") ||
             dbus_message_is_signal(msg, NM_IFACE, "DeviceRemoved")) {
    // The device list is refreshed from the Devices property on the next status query.
    self->nm_dirty = true;
  } else if (dbus_message_is_signal(msg, DBUS_INTERFACE_PROPERTIES, "PropertiesChanged")) {
    // The first argument is the name of the interface that the properties belong to.
    const char* iface = NULL;
    DBusMessageIter args;
    if (dbus_message_iter_init(msg, &args) &&
        dbus_message_iter_get_arg_type(&args) == DBUS_TYPE_STRING) {
      dbus_message_iter_get_basic(&args, (void*)&iface);
    }
    const char* path = dbus_message_get_path(msg);
    const size_t settings_len = strlen(NM_SETTINGS_PATH);
    const bool settings_path =
        path != NULL &&
        (strcmp(path, NM_SETTINGS_PATH) == 0 ||
         (strncmp(path, NM_SETTINGS_PATH, settings_len) == 0 && path[settings_len] == '/'));
    if (settings_path) {
      // A connection profile changed. Its cached SSID must be refreshed.
      clear_connection_cache(self);
    } else if (network_nm_is_status_change(path, iface, self->active_ap_path)) {
      self->nm_dirty = true;
    }
  } else if (dbus_message_is_signal(msg, NM_SETTINGS_IFACE, "NewConnection") ||
             dbus_message_is_signal(msg, NM_SETTINGS_IFACE, "ConnectionRemoved") ||
             dbus_message_is_signal(msg, NM_SETTINGS_CONN_IFACE, "Updated") ||
             dbus_message_is_signal(msg, NM_SETTINGS_CONN_IFACE, "Removed")) {
    clear_connection_cache(self);
  }
  return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
}

// Called when the connection to the system bus has been lost or closed.
static void on_disconnected(void* user_data) {
  network_t* self = (network_t*)user_data;
  self->nm_dirty = false;
  self->nm_status.pending = false;
  self->nm_control.pending = false;
  self->nm_wifi.pending = false;
  self->nm_wifi.again = false;
  clear_cached_devices(self);
  fallback_to_rtnetlink(self);
}

static const dbus_source_desc_t BUS_DESC = {
    .bus_type = DBUS_BUS_SYSTEM,
    .match_rules = NM_MATCH_RULES,
    .num_match_rules = NUM_NM_MATCH_RULES,
    .filter = on_message,
    .on_disconnected = on_disconnected,
    .retry_interval_ms = RECONNECT_INTERVAL_MS,
};

void network_nm_init(network_t* self) {
  dbus_source_init(&self->bus, &BUS_DESC, self);
}

void network_nm_close(network_t* self) {
  dbus_source_close(&self->bus);
}

static void control_update(network_t* self, uint64_t now_ms) {
  nm_control_t* control = &self->nm_control;
  if (!control->pending) {
    return;
  }
  if (now_ms >= control->deadline_ms) {
    control->pending = false;
    self->nm_dirty = true;
  } else {
    wake_at(control->deadline_ms);
  }
}

void network_nm_update(network_t* self, uint64_t now_ms) {
  dbus_source_update(&self->bus, now_ms);
  control_update(self, now_ms);
}

void network_nm_apply_control(const network_t* self, network_status_t* status) {
  const nm_control_t* control = &self->nm_control;
  if (!control->pending) {
    return;
  }
  switch (control->target) {
    case NM_CONTROL_WIFI:
      status->wifi_enabled = control->value;
      break;
    case NM_CONTROL_LAN:
      status->lan_enabled = control->value;
      break;
    case NM_CONTROL_NONE:
      break;
  }
}

//-------------------------------------------------------------------------------------------------
// Common D-Bus helpers.
//-------------------------------------------------------------------------------------------------

static bool call_async(network_t* self,
                       DBusMessage* msg,
                       DBusPendingCallNotifyFunction notify,
                       void* user_data,
                       DBusFreeFunction free_user_data) {
  return dbus_source_call(
      &self->bus, msg, DBUS_TIMEOUT_USE_DEFAULT, notify, user_data, free_user_data);
}

static bool reply_ok(DBusMessage* reply) {
  return reply != NULL && dbus_message_get_type(reply) != DBUS_MESSAGE_TYPE_ERROR;
}

typedef struct {
  network_t* self;
  nm_control_target_t target;
  bool value;
  uint64_t generation;
} nm_control_request_t;

static void on_control_reply(DBusPendingCall* pending, void* user_data) {
  nm_control_request_t* request = (nm_control_request_t*)user_data;
  network_t* self = request->self;
  DBusMessage* reply = pending != NULL ? dbus_pending_call_steal_reply(pending) : NULL;
  bool ok = reply_ok(reply);
  dbus_source_log_reply_error(reply, "NetworkManager request");

  if (request->target != NM_CONTROL_NONE && self->nm_control.generation == request->generation) {
    // Keep the optimistic state until a subsequent query confirms it. A failed request cannot
    // succeed later, so drop the override right away.
    if (!ok) {
      self->nm_control.pending = false;
    }
  }

  // The request has been processed by NetworkManager. Pick up the resulting status change.
  self->nm_dirty = true;

  if (reply != NULL) {
    dbus_message_unref(reply);
  }
}

// Add an access point to the collection, de-duplicating by SSID (keeping the strongest signal).
static void wifi_networks_add(network_wifi_t* aps,
                              int* count,
                              const char* ssid,
                              const char* ap_path,
                              int strength,
                              bool connected,
                              bool open) {
  if (ssid == NULL || ssid[0] == 0 || strcmp(ssid, "-") == 0) {
    return;
  }

  for (int i = 0; i < *count; ++i) {
    if (strcmp(aps[i].ssid, ssid) == 0) {
      if (strength > aps[i].strength) {
        aps[i].strength = strength;
      }
      aps[i].connected = aps[i].connected || connected;
      aps[i].open = aps[i].open && open;
      return;
    }
  }

  if (*count >= NM_WIFI_MAX_APS) {
    return;
  }

  snprintf(aps[*count].ssid, NETWORK_SSID_SIZE, "%s", ssid);
  snprintf(aps[*count].ap_path, sizeof(aps[*count].ap_path), "%s", ap_path);
  aps[*count].strength = strength;
  aps[*count].connected = connected;
  aps[*count].open = open;
  ++(*count);
}

// Sort networks: connected first, then by signal strength (descending), then by SSID.
static int wifi_network_cmp(const void* pa, const void* pb) {
  const network_wifi_t* a = (const network_wifi_t*)pa;
  const network_wifi_t* b = (const network_wifi_t*)pb;

  if (a->connected != b->connected) {
    return a->connected ? -1 : 1;
  }
  if (a->strength != b->strength) {
    return (a->strength > b->strength) ? -1 : 1;
  }
  return strcmp(a->ssid, b->ssid);
}

//-------------------------------------------------------------------------------------------------
// Cached device list. Device paths and their types are immutable; only the mutable properties are
// re-read from NetworkManager on each status query.
//-------------------------------------------------------------------------------------------------

static int find_device(const network_t* self, const char* path) {
  for (int i = 0; i < self->nm_num_devices; ++i) {
    if (strcmp(self->nm_devices[i].path, path) == 0) {
      return i;
    }
  }
  return -1;
}

static int add_device(network_t* self, const char* path, uint32_t type) {
  if (self->nm_num_devices >= NM_MAX_DEVICES) {
    return -1;
  }
  int index = self->nm_num_devices++;
  snprintf(self->nm_devices[index].path, NM_PATH_SIZE, "%s", path);
  self->nm_devices[index].type = type;
  return index;
}

// Reconcile the cached device list with the Devices property of the NetworkManager object.
static void reconcile_devices(network_t* self, DBusMessageIter* paths) {
  if (dbus_message_iter_get_arg_type(paths) != DBUS_TYPE_ARRAY) {
    return;
  }

  bool seen[NM_MAX_DEVICES] = {0};
  DBusMessageIter array;
  dbus_message_iter_recurse(paths, &array);
  for (; dbus_message_iter_get_arg_type(&array) == DBUS_TYPE_OBJECT_PATH;
       dbus_message_iter_next(&array)) {
    const char* path = NULL;
    dbus_message_iter_get_basic(&array, (void*)&path);
    if (path == NULL || path[0] == '\0') {
      continue;
    }

    int index = find_device(self, path);
    if (index >= 0) {
      seen[index] = true;
    } else {
      index = add_device(self, path, 0);
      if (index >= 0) {
        seen[index] = true;
      }
    }
  }

  // Drop devices that NetworkManager no longer reports.
  int out = 0;
  for (int i = 0; i < self->nm_num_devices; ++i) {
    if (seen[i]) {
      if (out != i) {
        self->nm_devices[out] = self->nm_devices[i];
      }
      ++out;
    }
  }
  self->nm_num_devices = out;
}

//-------------------------------------------------------------------------------------------------
// Asynchronous status query. One GetAll per object replaces the former sequence of up to 14
// blocking Properties.Get calls.
//-------------------------------------------------------------------------------------------------

static void on_status_reply(DBusPendingCall* pending, void* user_data);
static void on_device_status_reply(DBusPendingCall* pending, void* user_data);
static void on_wifi_reply(DBusPendingCall* pending, void* user_data);
static void on_ap_reply(DBusPendingCall* pending, void* user_data);
static void on_connection_settings_reply(DBusPendingCall* pending, void* user_data);

static void status_next(network_t* self);

static void status_finish(network_t* self) {
  nm_status_query_t* query = &self->nm_status;
  query->status.presence_known = true;
  if (query->status.wifi_present) {
    query->status.wifi_enabled = query->wireless_enabled;
  }

  if (query->lan_dev_active) {
    snprintf(self->lan_dev_path, sizeof(self->lan_dev_path), "%s", query->lan_dev_path);
  } else if (!query->lan_dev_seen && query->first_lan_dev_path[0] != '\0') {
    // No device has an active connection: fall back to the first Ethernet device that we saw.
    snprintf(self->lan_dev_path, sizeof(self->lan_dev_path), "%s", query->first_lan_dev_path);
  }

  self->raw_status = query->status;
  self->nm_tracked = true;
  query->pending = false;

  // Keep a pending control request until a query that was started after it reports the requested
  // value. This prevents a stale reply from briefly reverting the user's choice.
  nm_control_t* control = &self->nm_control;
  if (control->pending && control->generation == query->control_generation) {
    bool confirmed = false;
    switch (control->target) {
      case NM_CONTROL_WIFI:
        confirmed = query->status.wifi_enabled == control->value;
        break;
      case NM_CONTROL_LAN:
        confirmed = query->status.lan_enabled == control->value;
        break;
      case NM_CONTROL_NONE:
        break;
    }
    if (confirmed) {
      control->pending = false;
    } else {
      // NetworkManager may still be applying the change. Ask for another query (throttled).
      self->nm_dirty = true;
    }
  }
}

static void status_fail(network_t* self, DBusMessage* reply) {
  dbus_source_log_reply_error(reply, "NetworkManager status query");
  self->nm_status.pending = false;
  fallback_to_rtnetlink(self);
}

// Advance to the next phase of the status query (or finish it). Device enumeration is handled by
// status_next(), which calls this when all devices have been queried.
static void status_advance(network_t* self) {
  nm_status_query_t* query = &self->nm_status;
  switch (query->step) {
    case NM_STATUS_OBJECT_PROPERTIES:
      query->step = NM_STATUS_DEVICE_PROPERTIES;
      break;

    case NM_STATUS_DEVICE_PROPERTIES:
      if (query->wifi_dev_path[0] != '\0') {
        query->step = NM_STATUS_WIRELESS_PROPERTIES;
      } else if (query->ac_path[0] != '\0') {
        query->step = NM_STATUS_ACTIVE_CONNECTION_PROPERTIES;
      } else {
        status_finish(self);
        return;
      }
      break;

    case NM_STATUS_WIRELESS_PROPERTIES:
      if (query->ap_path[0] != '\0') {
        query->step = NM_STATUS_AP_PROPERTIES;
      } else if (query->ac_path[0] != '\0') {
        query->step = NM_STATUS_ACTIVE_CONNECTION_PROPERTIES;
      } else {
        status_finish(self);
        return;
      }
      break;

    case NM_STATUS_AP_PROPERTIES:
      if (query->ac_path[0] != '\0') {
        query->step = NM_STATUS_ACTIVE_CONNECTION_PROPERTIES;
      } else {
        status_finish(self);
        return;
      }
      break;

    case NM_STATUS_ACTIVE_CONNECTION_PROPERTIES:
      status_finish(self);
      return;
  }
  status_next(self);
}

// Query all devices at once. They are independent, so this saves one round trip per device.
static void status_start_devices(network_t* self) {
  nm_status_query_t* query = &self->nm_status;
  if (self->nm_num_devices == 0) {
    status_advance(self);
    return;
  }

  query->device_pending = self->nm_num_devices;
  for (int i = 0; i < self->nm_num_devices; ++i) {
    query->device_calls[i] = (nm_call_t){.self = self, .index = i};
    call_async(self,
               dbus_source_properties_get_all(
                   NM_BUS_NAME, self->nm_devices[i].path, NM_DEVICE_IFACE),
               on_device_status_reply,
               &query->device_calls[i],
               NULL);
  }
}

static void status_next(network_t* self) {
  nm_status_query_t* query = &self->nm_status;
  switch (query->step) {
    case NM_STATUS_OBJECT_PROPERTIES:
      call_async(self,
                 dbus_source_properties_get_all(NM_BUS_NAME, NM_OBJECT_PATH, NM_IFACE),
                 on_status_reply,
                 self,
                 NULL);
      break;

    case NM_STATUS_DEVICE_PROPERTIES:
      status_start_devices(self);
      break;

    case NM_STATUS_WIRELESS_PROPERTIES:
      call_async(
          self,
          dbus_source_properties_get_all(NM_BUS_NAME, query->wifi_dev_path, NM_WIRELESS_IFACE),
          on_status_reply,
          self,
          NULL);
      break;

    case NM_STATUS_AP_PROPERTIES:
      call_async(self,
                 dbus_source_properties_get_all(NM_BUS_NAME, query->ap_path, NM_AP_IFACE),
                 on_status_reply,
                 self,
                 NULL);
      break;

    case NM_STATUS_ACTIVE_CONNECTION_PROPERTIES:
      call_async(self,
                 dbus_source_properties_get_all(NM_BUS_NAME, query->ac_path, NM_ACTIVE_CONN_IFACE),
                 on_status_reply,
                 self,
                 NULL);
      break;
  }
}

static void parse_nm_properties(network_t* self, DBusMessageIter* args) {
  nm_status_query_t* query = &self->nm_status;
  DBusMessageIter value;
  uint32_t connectivity = NM_CONNECTIVITY_UNKNOWN;

  if (dbus_source_property_value(args, "Devices", &value)) {
    reconcile_devices(self, &value);
  }
  if (dbus_source_property_value(args, "Connectivity", &value) &&
      dbus_source_variant_get_uint32(&value, &connectivity)) {
    switch (connectivity) {
      case NM_CONNECTIVITY_FULL:
        query->status.internet_status = NETWORK_INTERNET_FULL;
        break;
      case NM_CONNECTIVITY_LIMITED:
        query->status.internet_status = NETWORK_INTERNET_LIMITED;
        break;
      case NM_CONNECTIVITY_PORTAL:
        query->status.internet_status = NETWORK_INTERNET_PORTAL;
        break;
      case NM_CONNECTIVITY_NONE:
        query->status.internet_status = NETWORK_INTERNET_NONE;
        break;
      case NM_CONNECTIVITY_UNKNOWN:
      default:
        query->status.internet_status = NETWORK_INTERNET_UNKNOWN;
        break;
    }
  }
  if (dbus_source_property_value(args, "WirelessEnabled", &value)) {
    (void)dbus_source_variant_get_bool(&value, &query->wireless_enabled);
  }
}

static void parse_device_properties(network_t* self, int device_index, DBusMessageIter* args) {
  nm_status_query_t* query = &self->nm_status;
  if (device_index < 0 || device_index >= self->nm_num_devices) {
    return;
  }
  nm_device_t* dev = &self->nm_devices[device_index];

  DBusMessageIter value;
  uint32_t type = 0;
  uint32_t state = 0;
  if (dbus_source_property_value(args, "DeviceType", &value) &&
      dbus_source_variant_get_uint32(&value, &type) && type != 0) {
    // Learn the immutable type of a new device.
    dev->type = type;
  }
  uint32_t dev_type = type != 0 ? type : dev->type;
  if (dbus_source_property_value(args, "State", &value)) {
    (void)dbus_source_variant_get_uint32(&value, &state);
  }

  char ac_path[NM_PATH_SIZE] = "";
  char ip4_path[NM_PATH_SIZE] = "";
  if (dbus_source_property_value(args, "ActiveConnection", &value)) {
    const char* path = NULL;
    if (dbus_source_variant_get_object_path(&value, &path) && path != NULL && path[0] != '\0' &&
        strcmp(path, "/") != 0) {
      snprintf(ac_path, sizeof(ac_path), "%s", path);
    }
  }
  if (dbus_source_property_value(args, "Ip4Config", &value)) {
    const char* path = NULL;
    if (dbus_source_variant_get_object_path(&value, &path) && path != NULL && path[0] != '\0' &&
        strcmp(path, "/") != 0) {
      snprintf(ip4_path, sizeof(ip4_path), "%s", path);
    }
  }
  const bool ip4_configured = ip4_path[0] != '\0';

  if (dev_type == NM_DEVICE_TYPE_ETHERNET) {
    query->status.lan_present = true;
    if (query->first_lan_dev_path[0] == '\0') {
      snprintf(query->first_lan_dev_path, sizeof(query->first_lan_dev_path), "%s", dev->path);
    }
    if (strcmp(self->lan_dev_path, dev->path) == 0) {
      query->lan_dev_seen = true;
    }
    if (ac_path[0] != '\0') {
      query->status.lan_enabled = true;
      if (!query->lan_dev_active) {
        // This is the device that the wired toggle acts on.
        query->lan_dev_active = true;
        snprintf(query->lan_dev_path, sizeof(query->lan_dev_path), "%s", dev->path);
        if (strcmp(ac_path, self->lan_ac_path) != 0) {
          snprintf(query->ac_path, sizeof(query->ac_path), "%s", ac_path);
        }
      }
    }
    if (state == NM_DEVICE_STATE_ACTIVATED) {
      query->status.lan_up = true;
      query->status.lan_conn = ip4_configured;
    }
  } else if (dev_type == NM_DEVICE_TYPE_WIFI) {
    query->status.wifi_present = true;
    if (query->wifi_dev_path[0] == '\0') {
      snprintf(query->wifi_dev_path, sizeof(query->wifi_dev_path), "%s", dev->path);
    }
    if (state == NM_DEVICE_STATE_ACTIVATED) {
      query->status.wifi_up = true;
      query->status.wifi_conn = ip4_configured;
    }
  }
}

static void on_device_status_reply(DBusPendingCall* pending, void* user_data) {
  nm_call_t* call = (nm_call_t*)user_data;
  network_t* self = call->self;
  nm_status_query_t* query = &self->nm_status;
  DBusMessage* reply = pending != NULL ? dbus_pending_call_steal_reply(pending) : NULL;

  if (query->pending && self->bus.conn != NULL &&
      query->step == NM_STATUS_DEVICE_PROPERTIES) {
    if (reply_ok(reply)) {
      DBusMessageIter args;
      if (dbus_message_iter_init(reply, &args)) {
        parse_device_properties(self, call->index, &args);
      }
    } else {
      dbus_source_log_reply_error(reply, "NetworkManager device query");
    }

    if (query->device_pending > 0 && --query->device_pending == 0) {
      status_advance(self);
    }
  }

  if (reply != NULL) {
    dbus_message_unref(reply);
  }
}

static void on_status_reply(DBusPendingCall* pending, void* user_data) {
  network_t* self = (network_t*)user_data;
  DBusMessage* reply = pending != NULL ? dbus_pending_call_steal_reply(pending) : NULL;
  nm_status_query_t* query = &self->nm_status;

  if (!query->pending || self->bus.conn == NULL) {
    // Stale reply from a connection that has been closed.
  } else if (!reply_ok(reply)) {
    // A property of a device, access point or active connection may disappear between the calls.
    // Only a failed query of the NetworkManager object itself is fatal; skip the other objects.
    if (query->step == NM_STATUS_OBJECT_PROPERTIES) {
      status_fail(self, reply);
    } else {
      dbus_source_log_reply_error(reply, "NetworkManager status query");
      status_advance(self);
    }
  } else {
    DBusMessageIter args;
    if (!dbus_message_iter_init(reply, &args)) {
      status_fail(self, reply);
    } else {
      switch (query->step) {
        case NM_STATUS_OBJECT_PROPERTIES:
          parse_nm_properties(self, &args);
          status_advance(self);
          break;

        case NM_STATUS_DEVICE_PROPERTIES:
          break;  // Device replies are handled by on_device_status_reply().

        case NM_STATUS_WIRELESS_PROPERTIES: {
          DBusMessageIter value;
          const char* path = NULL;
          if (dbus_source_property_value(&args, "ActiveAccessPoint", &value) &&
              dbus_source_variant_get_object_path(&value, &path) && path != NULL &&
              path[0] != '\0' && strcmp(path, "/") != 0) {
            snprintf(query->ap_path, sizeof(query->ap_path), "%s", path);
            // Remember the access point, so that changes to its properties are tracked.
            snprintf(self->active_ap_path, sizeof(self->active_ap_path), "%s", path);
          }
          status_advance(self);
          break;
        }

        case NM_STATUS_AP_PROPERTIES: {
          DBusMessageIter value;
          uint32_t strength = 0;
          if (dbus_source_property_value(&args, "Ssid", &value)) {
            (void)dbus_source_variant_get_bytes(
                &value, query->status.ssid, sizeof(query->status.ssid));
          }
          if (dbus_source_property_value(&args, "Strength", &value) &&
              dbus_source_variant_get_uint32(&value, &strength)) {
            query->status.strength = (int)strength;
          }
          status_advance(self);
          break;
        }

        case NM_STATUS_ACTIVE_CONNECTION_PROPERTIES: {
          DBusMessageIter value;
          const char* path = NULL;
          if (dbus_source_property_value(&args, "Connection", &value) &&
              dbus_source_variant_get_object_path(&value, &path) && path != NULL &&
              path[0] != '\0') {
            snprintf(self->lan_conn_path, sizeof(self->lan_conn_path), "%s", path);
            snprintf(self->lan_ac_path, sizeof(self->lan_ac_path), "%s", query->ac_path);
          }
          status_advance(self);
          break;
        }
      }
    }
  }

  if (reply != NULL) {
    dbus_message_unref(reply);
  }
}

void network_nm_request_status(network_t* self) {
  if (self->bus.conn == NULL) {
    fallback_to_rtnetlink(self);
    return;
  }
  if (self->nm_status.pending) {
    return;
  }

  // Signals received before this point are covered by the query. Signals that arrive during the
  // query set nm_dirty again and trigger another query when this one has completed.
  self->nm_dirty = false;
  self->active_ap_path[0] = '\0';

  self->nm_status = (nm_status_query_t){
      .pending = true,
      .step = NM_STATUS_OBJECT_PROPERTIES,
      .control_generation = self->nm_control.generation,
      .status =
          {
              .strength = -1,
              .internet_status = NETWORK_INTERNET_UNKNOWN,
          },
  };
  status_next(self);
}

//-------------------------------------------------------------------------------------------------
// Asynchronous WiFi list query. Each access point is queried with a single GetAll instead of four
// or five separate Gets.
//-------------------------------------------------------------------------------------------------

static void wifi_next(network_t* self);

static void wifi_finish(network_t* self) {
  nm_wifi_query_t* query = &self->nm_wifi;

  // Make sure the connected network is present (it may be hidden from the scan list).
  if (self->status.ssid[0] != '\0') {
    wifi_networks_add(query->aps,
                      &query->num_collected,
                      self->status.ssid,
                      "",
                      self->status.strength,
                      true,
                      false);
  }

  qsort(query->aps, (size_t)query->num_collected, sizeof(query->aps[0]), wifi_network_cmp);
  int n = query->num_collected < NETWORK_MAX_WIFI_NETWORKS ? query->num_collected
                                                           : NETWORK_MAX_WIFI_NETWORKS;
  for (int i = 0; i < n; ++i) {
    self->wifi_networks[i] = query->aps[i];
  }
  self->num_wifi_networks = n;

  bool again = query->again;
  query->pending = false;
  query->again = false;
  if (again) {
    network_nm_refresh_wifi_networks(self);
  }
}

// Recover from a failed call. An access point or connection profile may disappear while the list
// is being built, so only the scan/list calls are fatal.
static void wifi_step_failed(network_t* self, DBusMessage* reply) {
  nm_wifi_query_t* query = &self->nm_wifi;
  dbus_source_log_reply_error(reply, "NetworkManager WiFi query");
  switch (query->step) {
    case NM_WIFI_SCAN:
      query->step = NM_WIFI_ACCESS_POINTS;
      wifi_next(self);
      break;

    case NM_WIFI_ACCESS_POINTS:
      query->pending = false;
      break;

    case NM_WIFI_CONNECTIONS:
      wifi_finish(self);
      break;

    case NM_WIFI_AP_PROPERTIES:
    case NM_WIFI_CONNECTION_SETTINGS:
      break;  // Handled by their own reply callbacks.
  }
}

// Query all access points at once. They are independent, so this saves one round trip per AP.
static void wifi_start_ap_queries(network_t* self) {
  nm_wifi_query_t* query = &self->nm_wifi;
  if (query->num_aps == 0) {
    query->step = NM_WIFI_CONNECTIONS;
    wifi_next(self);
    return;
  }

  query->ap_pending = query->num_aps;
  for (int i = 0; i < query->num_aps; ++i) {
    query->ap_calls[i] = (nm_call_t){.self = self, .index = i};
    call_async(self,
               dbus_source_properties_get_all(NM_BUS_NAME, query->ap_paths[i], NM_AP_IFACE),
               on_ap_reply,
               &query->ap_calls[i],
               NULL);
  }
}

static void wifi_apply_connection_ssid(nm_wifi_query_t* query, int conn_index, const char* ssid) {
  if (ssid == NULL || ssid[0] == '\0') {
    return;
  }
  for (int i = 0; i < query->num_collected; ++i) {
    if (query->aps[i].conn_path[0] == '\0' && strcmp(query->aps[i].ssid, ssid) == 0) {
      snprintf(query->aps[i].conn_path,
               sizeof(query->aps[i].conn_path),
               "%s",
               query->conn_paths[conn_index]);
    }
  }
}

// Query the connection settings that are not cached yet. They are independent, so this saves one
// round trip per connection profile.
static void wifi_start_connection_queries(network_t* self) {
  nm_wifi_query_t* query = &self->nm_wifi;

  int pending = 0;
  for (int i = 0; i < query->num_conns; ++i) {
    const char* ssid = connection_cache_lookup(self, query->conn_paths[i]);
    if (ssid != NULL) {
      wifi_apply_connection_ssid(query, i, ssid);
    } else {
      ++pending;
    }
  }

  query->issuing_connections = true;
  query->conn_pending = pending;
  for (int i = 0; i < query->num_conns; ++i) {
    if (connection_cache_lookup(self, query->conn_paths[i]) != NULL) {
      continue;
    }
    query->conn_calls[i] = (nm_call_t){.self = self, .index = i};
    call_async(self,
               dbus_message_new_method_call(
                   NM_BUS_NAME, query->conn_paths[i], NM_SETTINGS_CONN_IFACE, "GetSettings"),
               on_connection_settings_reply,
               &query->conn_calls[i],
               NULL);
  }
  query->issuing_connections = false;
  if (query->conn_pending == 0) {
    wifi_finish(self);
  }
}

static void wifi_next(network_t* self) {
  nm_wifi_query_t* query = &self->nm_wifi;
  switch (query->step) {
    case NM_WIFI_SCAN:
      if (throttle_ready(&self->wifi_scan, time_now_ms())) {
        DBusMessage* msg = dbus_message_new_method_call(
            NM_BUS_NAME, self->wifi_dev_path, NM_WIRELESS_IFACE, "RequestScan");
        if (msg != NULL) {
          DBusMessageIter args;
          dbus_message_iter_init_append(msg, &args);
          DBusMessageIter options;
          if (!dbus_message_iter_open_container(&args, DBUS_TYPE_ARRAY, "{sv}", &options) ||
              !dbus_message_iter_close_container(&args, &options)) {
            dbus_message_unref(msg);
            msg = NULL;
          }
        }
        call_async(self, msg, on_wifi_reply, self, NULL);
      } else {
        query->step = NM_WIFI_ACCESS_POINTS;
        wifi_next(self);
      }
      break;

    case NM_WIFI_ACCESS_POINTS:
      call_async(self,
                 dbus_message_new_method_call(
                     NM_BUS_NAME, self->wifi_dev_path, NM_WIRELESS_IFACE, "GetAllAccessPoints"),
                 on_wifi_reply,
                 self,
                 NULL);
      break;

    case NM_WIFI_AP_PROPERTIES:
      wifi_start_ap_queries(self);
      break;

    case NM_WIFI_CONNECTIONS:
      call_async(self,
                 dbus_message_new_method_call(
                     NM_BUS_NAME, NM_SETTINGS_PATH, NM_SETTINGS_IFACE, "ListConnections"),
                 on_wifi_reply,
                 self,
                 NULL);
      break;

    case NM_WIFI_CONNECTION_SETTINGS:
      wifi_start_connection_queries(self);
      break;
  }
}

// Extract the SSID from an 802-11-wireless setting (a{sa{sv}}).
static bool wifi_settings_extract_ssid(DBusMessage* reply, char ssid_str[NETWORK_SSID_SIZE]) {
  ssid_str[0] = '\0';
  if (!reply_ok(reply)) {
    return false;
  }

  DBusMessageIter settings;
  DBusMessageIter wireless;
  DBusMessageIter ssid;
  if (!dbus_message_iter_init(reply, &settings) ||
      !dbus_source_dict_value(&settings, "802-11-wireless", &wireless) ||
      !dbus_source_property_value(&wireless, "ssid", &ssid)) {
    return false;
  }
  return dbus_source_variant_get_bytes(&ssid, ssid_str, NETWORK_SSID_SIZE);
}

static void on_ap_reply(DBusPendingCall* pending, void* user_data) {
  nm_call_t* call = (nm_call_t*)user_data;
  network_t* self = call->self;
  nm_wifi_query_t* query = &self->nm_wifi;
  DBusMessage* reply = pending != NULL ? dbus_pending_call_steal_reply(pending) : NULL;

  if (query->pending && self->bus.conn != NULL && query->step == NM_WIFI_AP_PROPERTIES) {
    if (!reply_ok(reply)) {
      dbus_source_log_reply_error(reply, "NetworkManager access point query");
    } else {
      DBusMessageIter args;
      if (dbus_message_iter_init(reply, &args)) {
        const char* path = query->ap_paths[call->index];
        char ssid[NETWORK_SSID_SIZE] = {0};
        int strength = 0;
        uint32_t flags = 0;
        uint32_t wpa_flags = 0;
        uint32_t rsn_flags = 0;
        DBusMessageIter value;
        uint32_t v = 0;

        if (dbus_source_property_value(&args, "Ssid", &value)) {
          (void)dbus_source_variant_get_bytes(&value, ssid, sizeof(ssid));
        }
        if (dbus_source_property_value(&args, "Strength", &value) &&
            dbus_source_variant_get_uint32(&value, &v)) {
          strength = (int)v;
        }
        if (dbus_source_property_value(&args, "Flags", &value)) {
          (void)dbus_source_variant_get_uint32(&value, &flags);
        }
        if (dbus_source_property_value(&args, "WpaFlags", &value)) {
          (void)dbus_source_variant_get_uint32(&value, &wpa_flags);
        }
        if (dbus_source_property_value(&args, "RsnFlags", &value)) {
          (void)dbus_source_variant_get_uint32(&value, &rsn_flags);
        }

        const bool open =
            ((flags & NM_802_11_AP_FLAGS_PRIVACY) == 0) && (wpa_flags == 0) && (rsn_flags == 0);
        const bool connected =
            query->active_ap_path[0] != '\0' && strcmp(path, query->active_ap_path) == 0;
        wifi_networks_add(query->aps, &query->num_collected, ssid, path, strength, connected, open);
      }
    }

    if (query->ap_pending > 0 && --query->ap_pending == 0) {
      query->step = NM_WIFI_CONNECTIONS;
      wifi_next(self);
    }
  }

  if (reply != NULL) {
    dbus_message_unref(reply);
  }
}

static void on_connection_settings_reply(DBusPendingCall* pending, void* user_data) {
  nm_call_t* call = (nm_call_t*)user_data;
  network_t* self = call->self;
  nm_wifi_query_t* query = &self->nm_wifi;
  DBusMessage* reply = pending != NULL ? dbus_pending_call_steal_reply(pending) : NULL;

  if (query->pending && self->bus.conn != NULL && query->step == NM_WIFI_CONNECTION_SETTINGS) {
    if (!reply_ok(reply)) {
      dbus_source_log_reply_error(reply, "NetworkManager connection settings query");
    } else {
      char ssid[NETWORK_SSID_SIZE] = {0};
      if (wifi_settings_extract_ssid(reply, ssid)) {
        connection_cache_store(self, query->conn_paths[call->index], ssid);
        wifi_apply_connection_ssid(query, call->index, ssid);
      }
    }

    if (query->conn_pending > 0 && --query->conn_pending == 0 && !query->issuing_connections) {
      wifi_finish(self);
    }
  }

  if (reply != NULL) {
    dbus_message_unref(reply);
  }
}

static void on_wifi_reply(DBusPendingCall* pending, void* user_data) {
  network_t* self = (network_t*)user_data;
  DBusMessage* reply = pending != NULL ? dbus_pending_call_steal_reply(pending) : NULL;
  nm_wifi_query_t* query = &self->nm_wifi;

  if (!query->pending || self->bus.conn == NULL) {
    // Stale reply from a connection that has been closed.
  } else if (query->step == NM_WIFI_SCAN) {
    // A failed scan request is not fatal: there may still be access points to list.
    query->step = NM_WIFI_ACCESS_POINTS;
    wifi_next(self);
  } else if (!reply_ok(reply)) {
    wifi_step_failed(self, reply);
  } else {
    DBusMessageIter args;
    if (!dbus_message_iter_init(reply, &args)) {
      wifi_step_failed(self, reply);
    } else {
      switch (query->step) {
        case NM_WIFI_SCAN:
          break;  // Handled above.

        case NM_WIFI_ACCESS_POINTS: {
          query->num_aps = 0;
          if (dbus_message_iter_get_arg_type(&args) == DBUS_TYPE_ARRAY) {
            DBusMessageIter array;
            dbus_message_iter_recurse(&args, &array);
            for (; dbus_message_iter_get_arg_type(&array) == DBUS_TYPE_OBJECT_PATH &&
                   query->num_aps < NM_WIFI_MAX_APS;
                 dbus_message_iter_next(&array)) {
              const char* path = NULL;
              dbus_message_iter_get_basic(&array, (void*)&path);
              if (path != NULL && path[0] != '\0') {
                snprintf(query->ap_paths[query->num_aps], NM_PATH_SIZE, "%s", path);
                ++query->num_aps;
              }
            }
          }
          query->step = NM_WIFI_AP_PROPERTIES;
          wifi_next(self);
          break;
        }

        case NM_WIFI_AP_PROPERTIES:
          break;  // Handled by on_ap_reply().

        case NM_WIFI_CONNECTIONS: {
          query->num_conns = 0;
          if (dbus_message_iter_get_arg_type(&args) == DBUS_TYPE_ARRAY) {
            DBusMessageIter array;
            dbus_message_iter_recurse(&args, &array);
            for (; dbus_message_iter_get_arg_type(&array) == DBUS_TYPE_OBJECT_PATH &&
                   query->num_conns < NM_WIFI_MAX_CONNECTIONS;
                 dbus_message_iter_next(&array)) {
              const char* path = NULL;
              dbus_message_iter_get_basic(&array, (void*)&path);
              if (path != NULL && path[0] != '\0') {
                snprintf(query->conn_paths[query->num_conns], NM_PATH_SIZE, "%s", path);
                ++query->num_conns;
              }
            }
          }
          query->step = NM_WIFI_CONNECTION_SETTINGS;
          wifi_next(self);
          break;
        }

        case NM_WIFI_CONNECTION_SETTINGS:
          break;  // Handled by on_connection_settings_reply().
      }
    }
  }

  if (reply != NULL) {
    dbus_message_unref(reply);
  }
}

void network_nm_refresh_wifi_networks(network_t* self) {
  self->num_wifi_networks = 0;
  if (self->bus.conn == NULL) {
    return;
  }
  if (self->nm_wifi.pending) {
    self->nm_wifi.again = true;
    return;
  }
  if (self->wifi_dev_path[0] == '\0') {
    // No WiFi device is known yet. A status query discovers the devices, after which the menu can
    // request the network list again.
    network_nm_request_status(self);
    return;
  }

  self->nm_wifi = (nm_wifi_query_t){
      .pending = true,
      .step = NM_WIFI_SCAN,
  };
  snprintf(self->nm_wifi.active_ap_path,
           sizeof(self->nm_wifi.active_ap_path),
           "%s",
           self->active_ap_path);
  wifi_next(self);
}

//-------------------------------------------------------------------------------------------------
// Network control. All requests are asynchronous; the reported state is updated optimistically and
// kept until NetworkManager confirms it.
//-------------------------------------------------------------------------------------------------

static bool control_call(network_t* self,
                         DBusMessage* msg,
                         nm_control_target_t target,
                         bool value) {
  if (msg == NULL) {
    return false;
  }

  nm_control_request_t* request = (nm_control_request_t*)calloc(1, sizeof(*request));
  if (request == NULL) {
    dbus_message_unref(msg);
    return false;
  }

  *request = (nm_control_request_t){
      .self = self,
      .target = target,
      .value = value,
  };

  if (target != NM_CONTROL_NONE) {
    request->generation = ++self->nm_control.generation;
    self->nm_control = (nm_control_t){
        .pending = true,
        .target = target,
        .value = value,
        .generation = request->generation,
        .deadline_ms = time_now_ms() + CONTROL_CONFIRM_TIMEOUT_MS,
    };

    // Make the user interaction immediate. The value is masked into every reported status until a
    // query that was started after this request confirms it.
    if (target == NM_CONTROL_WIFI) {
      self->status.wifi_enabled = value;
    } else {
      self->status.lan_enabled = value;
    }
  }

  return call_async(self, msg, on_control_reply, request, free);
}

static bool request_connection_activation(network_t* self,
                                          const char* conn_path,
                                          const char* dev_path,
                                          const char* ap_path,
                                          nm_control_target_t target,
                                          bool value) {
  DBusMessage* msg =
      dbus_message_new_method_call(NM_BUS_NAME, NM_OBJECT_PATH, NM_IFACE, "ActivateConnection");
  if (msg == NULL) {
    return false;
  }

  DBusMessageIter args;
  dbus_message_iter_init_append(msg, &args);
  if (!dbus_message_iter_append_basic(&args, DBUS_TYPE_OBJECT_PATH, &conn_path) ||
      !dbus_message_iter_append_basic(&args, DBUS_TYPE_OBJECT_PATH, &dev_path) ||
      !dbus_message_iter_append_basic(&args, DBUS_TYPE_OBJECT_PATH, &ap_path)) {
    dbus_message_unref(msg);
    return false;
  }
  return control_call(self, msg, target, value);
}

static bool request_activate_open_network(network_t* self,
                                          const char* dev_path,
                                          const char* ap_path,
                                          nm_control_target_t target,
                                          bool value) {
  DBusMessage* msg = dbus_message_new_method_call(
      NM_BUS_NAME, NM_OBJECT_PATH, NM_IFACE, "AddAndActivateConnection2");
  if (msg == NULL) {
    return false;
  }

  DBusMessageIter args;
  dbus_message_iter_init_append(msg, &args);

  // Empty settings dict (a{sa{sv}}): NM fills in the connection from the AP.
  DBusMessageIter settings;
  if (!dbus_message_iter_open_container(&args, DBUS_TYPE_ARRAY, "{sa{sv}}", &settings) ||
      !dbus_message_iter_close_container(&args, &settings)) {
    dbus_message_unref(msg);
    return false;
  }

  if (!dbus_message_iter_append_basic(&args, DBUS_TYPE_OBJECT_PATH, &dev_path) ||
      !dbus_message_iter_append_basic(&args, DBUS_TYPE_OBJECT_PATH, &ap_path)) {
    dbus_message_unref(msg);
    return false;
  }

  // Options dict (a{sv}): persist = "volatile".
  DBusMessageIter options;
  if (!dbus_message_iter_open_container(&args, DBUS_TYPE_ARRAY, "{sv}", &options)) {
    dbus_message_unref(msg);
    return false;
  }
  DBusMessageIter entry;
  const char* persist_key = "persist";
  const char* persist_value = "volatile";
  if (!dbus_message_iter_open_container(&options, DBUS_TYPE_DICT_ENTRY, NULL, &entry) ||
      !dbus_message_iter_append_basic(&entry, DBUS_TYPE_STRING, &persist_key)) {
    dbus_message_unref(msg);
    return false;
  }
  DBusMessageIter var;
  if (!dbus_message_iter_open_container(&entry, DBUS_TYPE_VARIANT, "s", &var) ||
      !dbus_message_iter_append_basic(&var, DBUS_TYPE_STRING, &persist_value)) {
    dbus_message_unref(msg);
    return false;
  }
  dbus_message_iter_close_container(&entry, &var);
  dbus_message_iter_close_container(&options, &entry);
  dbus_message_iter_close_container(&args, &options);

  return control_call(self, msg, target, value);
}

void network_nm_set_wifi_enabled(network_t* self, bool enabled) {
  if (self->bus.conn == NULL) {
    return;
  }
  DBusMessage* msg = dbus_source_properties_set_bool(
      NM_BUS_NAME, NM_OBJECT_PATH, NM_IFACE, "WirelessEnabled", enabled);
  (void)control_call(self, msg, NM_CONTROL_WIFI, enabled);
}

void network_nm_set_lan_enabled(network_t* self, bool enabled) {
  if (self->bus.conn == NULL || self->lan_dev_path[0] == '\0') {
    return;
  }
  if (!enabled) {
    DBusMessage* msg = dbus_message_new_method_call(
        NM_BUS_NAME, self->lan_dev_path, NM_DEVICE_IFACE, "Disconnect");
    (void)control_call(self, msg, NM_CONTROL_LAN, false);
  } else {
    // Re-activate a connection on the device. Prefer the last known profile, otherwise let
    // NetworkManager pick the best connection for the device by passing "/" (NetworkManager picks
    // the best connection to activate for the given path).
    const char* conn_path = self->lan_conn_path[0] != '\0' ? self->lan_conn_path : "/";
    (void)request_connection_activation(
        self, conn_path, self->lan_dev_path, "/", NM_CONTROL_LAN, true);
  }
}

void network_nm_connect_wifi(network_t* self, const network_wifi_t* network) {
  if (self->bus.conn == NULL || self->wifi_dev_path[0] == '\0') {
    return;
  }
  const char* ap_path = network->ap_path[0] != '\0' ? network->ap_path : "/";

  if (network->conn_path[0] != '\0') {
    // Connect using the saved connection profile (credentials are stored by NetworkManager).
    (void)request_connection_activation(
        self, network->conn_path, self->wifi_dev_path, ap_path, NM_CONTROL_NONE, false);
  } else if (network->open) {
    // Open network: connect with a transient (volatile) connection.
    (void)request_activate_open_network(self, self->wifi_dev_path, ap_path, NM_CONTROL_NONE, false);
  }
}
