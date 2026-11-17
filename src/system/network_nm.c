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

#include <system/network.h>

#include <dbus/dbus.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <base/fd_watch.h>
#include <base/throttle.h>
#include <base/time_utils.h>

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

#define WIFI_MAX_APS 64              // Max number of access points collected from NetworkManager.
#define WIFI_SCAN_INTERVAL_MS 10000  // Minimum time between WiFi scan requests (ms).

static const char* NM_BUS_NAME = "org.freedesktop.NetworkManager";

static const char* NM_OBJECT_PATH = "/org/freedesktop/NetworkManager";
static const char* NM_DEVICES_PATH_PREFIX = "/org/freedesktop/NetworkManager/Devices/";

// Signals that are needed for tracking the network status.
static const char* const NM_MATCH_RULES[] = {
    "type='signal',sender='org.freedesktop.NetworkManager',"
    "interface='org.freedesktop.DBus.Properties',member='PropertiesChanged'",
    "type='signal',sender='org.freedesktop.DBus',interface='org.freedesktop.DBus',"
    "member='NameOwnerChanged',arg0='org.freedesktop.NetworkManager'",
};
#define NUM_NM_MATCH_RULES ((int)(sizeof(NM_MATCH_RULES) / sizeof(NM_MATCH_RULES[0])))

bool network_nm_is_status_change(const char* path, const char* iface, const char* active_ap_path) {
  if (path == NULL || iface == NULL) {
    return false;
  }

  // The NetworkManager object: device list, connectivity and the WiFi radio state.
  if (strcmp(path, NM_OBJECT_PATH) == 0) {
    return strcmp(iface, "org.freedesktop.NetworkManager") == 0;
  }

  // The devices: state, active connection, IP configuration and active access point. Other
  // interfaces (e.g. the traffic statistics, that may change several times per second) are ignored.
  if (strncmp(path, NM_DEVICES_PATH_PREFIX, strlen(NM_DEVICES_PATH_PREFIX)) == 0) {
    return strcmp(iface, "org.freedesktop.NetworkManager.Device") == 0 ||
           strcmp(iface, "org.freedesktop.NetworkManager.Device.Wired") == 0 ||
           strcmp(iface, "org.freedesktop.NetworkManager.Device.Wireless") == 0;
  }

  // The active access point: signal strength and SSID. All other access points are ignored.
  return active_ap_path != NULL && active_ap_path[0] != '\0' && strcmp(path, active_ap_path) == 0;
}

// Called for every message that is received on the system bus connection.
static DBusHandlerResult on_message(DBusConnection* conn, DBusMessage* msg, void* user_data) {
  (void)conn;
  network_t* self = (network_t*)user_data;
  if (dbus_message_is_signal(msg, DBUS_INTERFACE_DBUS, "NameOwnerChanged")) {
    self->nm_dirty = true;
  } else if (dbus_message_is_signal(msg, DBUS_INTERFACE_PROPERTIES, "PropertiesChanged")) {
    // The first argument is the name of the interface that the properties belong to.
    const char* iface = NULL;
    DBusMessageIter args;
    if (dbus_message_iter_init(msg, &args) &&
        dbus_message_iter_get_arg_type(&args) == DBUS_TYPE_STRING) {
      dbus_message_iter_get_basic(&args, (void*)&iface);
    }
    if (network_nm_is_status_change(dbus_message_get_path(msg), iface, self->active_ap_path)) {
      self->nm_dirty = true;
    }
  }
  return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
}

void network_nm_dispatch(network_t* self) {
  while (self->conn != NULL && dbus_connection_dispatch(self->conn) == DBUS_DISPATCH_DATA_REMAINS) {
  }
}

// Called by the main loop when the connection is readable.
static void on_bus_readable(void* user_data) {
  network_t* self = (network_t*)user_data;
  if (self->conn == NULL) {
    return;
  }
  if (!dbus_connection_read_write(self->conn, 0)) {
    LOG_WARN("disconnected from the system bus");
    network_nm_disconnect(self);
    return;
  }
  network_nm_dispatch(self);
}

void network_nm_connect(network_t* self) {
  // Use a private connection, so that other users of the shared system bus connection (which use
  // blocking calls) never dispatch the signals that are meant for us.
  DBusError err;
  dbus_error_init(&err);
  self->conn = dbus_bus_get_private(DBUS_BUS_SYSTEM, &err);
  if (self->conn == NULL) {
    LOG_ERR("failed to connect to system bus: %s", err.message);
    dbus_error_free(&err);
    return;
  }
  dbus_connection_set_exit_on_disconnect(self->conn, FALSE);

  if (!dbus_connection_add_filter(self->conn, on_message, self, NULL)) {
    network_nm_disconnect(self);
    return;
  }
  for (int i = 0; i < NUM_NM_MATCH_RULES; ++i) {
    // No error is requested, so that the call does not block.
    dbus_bus_add_match(self->conn, NM_MATCH_RULES[i], NULL);
  }
  dbus_connection_flush(self->conn);

  // Let the main loop call us when there are incoming messages.
  int fd = -1;
  if (dbus_connection_get_unix_fd(self->conn, &fd) && fd >= 0) {
    fd_watch_add(fd, on_bus_readable, self);
    self->watch_fd = fd;
  }
}

void network_nm_disconnect(network_t* self) {
  if (self->watch_fd >= 0) {
    fd_watch_remove(self->watch_fd);
    self->watch_fd = -1;
  }
  if (self->conn != NULL) {
    // Note: The message filter is removed when the connection is finalized.
    dbus_connection_close(self->conn);
    dbus_connection_unref(self->conn);
    self->conn = NULL;
  }
  self->nm_tracked = false;
  self->nm_dirty = false;
  self->active_ap_path[0] = '\0';
}

// Helper: call method with custom timeout and optional error logging
static DBusMessage* nm_call_method_timeout(DBusConnection* conn,
                                           const char* obj_path,
                                           const char* iface,
                                           const char* method,
                                           int timeout_ms) {
  DBusMessage* msg = dbus_message_new_method_call(NM_BUS_NAME, obj_path, iface, method);
  if (!msg) {
    return NULL;
  }
  DBusError err;
  dbus_error_init(&err);
  DBusMessage* reply = dbus_connection_send_with_reply_and_block(conn, msg, timeout_ms, &err);
  dbus_message_unref(msg);
  if (reply == NULL) {
    if (dbus_error_is_set(&err)) {
      LOG_ERR("D-Bus call %s.%s failed: %s", iface, method, err.message);
    }
    dbus_error_free(&err);
    return NULL;
  }
  dbus_error_free(&err);
  return reply;
}

// Helper: call method and get reply message
static DBusMessage* nm_call_method(DBusConnection* conn,
                                   const char* obj_path,
                                   const char* iface,
                                   const char* method) {
  return nm_call_method_timeout(conn, obj_path, iface, method, -1);
}

// Helper: get property via org.freedesktop.DBus.Properties.Get (returns reply msg)
static DBusMessage* nm_get_property(DBusConnection* conn,
                                    const char* obj_path,
                                    const char* iface,
                                    const char* prop) {
  DBusMessage* msg =
      dbus_message_new_method_call(NM_BUS_NAME, obj_path, "org.freedesktop.DBus.Properties", "Get");
  if (!msg) {
    return NULL;
  }
  DBusMessageIter args;
  dbus_message_iter_init_append(msg, &args);
  const char* p_iface = iface;
  const char* p_prop = prop;
  if (!dbus_message_iter_append_basic(&args, DBUS_TYPE_STRING, (const void*)&p_iface) ||
      !dbus_message_iter_append_basic(&args, DBUS_TYPE_STRING, (const void*)&p_prop)) {
    dbus_message_unref(msg);
    return NULL;
  }
  DBusError err;
  dbus_error_init(&err);
  DBusMessage* reply = dbus_connection_send_with_reply_and_block(conn, msg, -1, &err);
  dbus_message_unref(msg);
  if (reply == NULL) {
    if (dbus_error_is_set(&err)) {
      LOG_ERR("D-Bus Get %s.%s failed: %s", iface, prop, err.message);
    }
    dbus_error_free(&err);
    return NULL;
  }
  dbus_error_free(&err);
  return reply;
}

// Helper: set a boolean property via org.freedesktop.DBus.Properties.Set.
static bool nm_set_bool_property(DBusConnection* conn,
                                 const char* obj_path,
                                 const char* iface,
                                 const char* prop,
                                 bool value) {
  DBusMessage* msg =
      dbus_message_new_method_call(NM_BUS_NAME, obj_path, "org.freedesktop.DBus.Properties", "Set");
  if (!msg) {
    return false;
  }

  DBusMessageIter args;
  dbus_message_iter_init_append(msg, &args);
  const char* p_iface = iface;
  const char* p_prop = prop;
  DBusMessageIter var;
  dbus_bool_t v = value ? TRUE : FALSE;
  if (!dbus_message_iter_append_basic(&args, DBUS_TYPE_STRING, (const void*)&p_iface) ||
      !dbus_message_iter_append_basic(&args, DBUS_TYPE_STRING, (const void*)&p_prop) ||
      !dbus_message_iter_open_container(&args, DBUS_TYPE_VARIANT, "b", &var) ||
      !dbus_message_iter_append_basic(&var, DBUS_TYPE_BOOLEAN, &v) ||
      !dbus_message_iter_close_container(&args, &var)) {
    dbus_message_unref(msg);
    return false;
  }

  DBusError err;
  dbus_error_init(&err);
  DBusMessage* reply = dbus_connection_send_with_reply_and_block(conn, msg, -1, &err);
  dbus_message_unref(msg);
  if (!reply) {
    LOG_ERR("failed to set %s: %s", prop, err.message);
    dbus_error_free(&err);
    return false;
  }
  dbus_message_unref(reply);
  return true;
}

// Extract uint32 from variant (returns true on success)
static bool extract_uint32_from_property(DBusMessage* reply, uint32_t* out) {
  if (!reply) {
    return false;
  }
  DBusMessageIter iter;
  if (!dbus_message_iter_init(reply, &iter)) {
    return false;
  }
  if (dbus_message_iter_get_arg_type(&iter) != DBUS_TYPE_VARIANT) {
    return false;
  }
  DBusMessageIter var;
  dbus_message_iter_recurse(&iter, &var);
  if (dbus_message_iter_get_arg_type(&var) == DBUS_TYPE_UINT32 ||
      dbus_message_iter_get_arg_type(&var) == DBUS_TYPE_INT32) {
    uint32_t v;
    dbus_message_iter_get_basic(&var, &v);
    *out = v;
    return true;
  }
  if (dbus_message_iter_get_arg_type(&var) == DBUS_TYPE_BYTE) {
    uint8_t v;
    dbus_message_iter_get_basic(&var, &v);
    *out = (uint32_t)v;
    return true;
  }
  return false;
}

// Extract bool from variant (returns true on success)
static bool extract_bool_from_property(DBusMessage* reply, bool* out) {
  if (!reply) {
    return false;
  }
  DBusMessageIter iter;
  if (!dbus_message_iter_init(reply, &iter)) {
    return false;
  }
  if (dbus_message_iter_get_arg_type(&iter) != DBUS_TYPE_VARIANT) {
    return false;
  }
  DBusMessageIter var;
  dbus_message_iter_recurse(&iter, &var);
  if (dbus_message_iter_get_arg_type(&var) != DBUS_TYPE_BOOLEAN) {
    return false;
  }
  dbus_bool_t v;
  dbus_message_iter_get_basic(&var, &v);
  *out = (v != FALSE);
  return true;
}

// Extract byte array (SSID is 'ay' variant)
static void extract_ssid_from_property(DBusMessage* reply, char ssid_str[NETWORK_SSID_SIZE]) {
  ssid_str[0] = 0;
  if (!reply) {
    return;
  }
  DBusMessageIter iter;
  if (!dbus_message_iter_init(reply, &iter)) {
    return;
  }
  if (dbus_message_iter_get_arg_type(&iter) != DBUS_TYPE_VARIANT) {
    return;
  }
  DBusMessageIter var;
  dbus_message_iter_recurse(&iter, &var);
  if (dbus_message_iter_get_arg_type(&var) != DBUS_TYPE_ARRAY) {
    return;
  }
  DBusMessageIter array;
  dbus_message_iter_recurse(&var, &array);
  // collect bytes
  size_t idx = 0;
  while (dbus_message_iter_get_arg_type(&array) == DBUS_TYPE_BYTE &&
         (idx + 1) < NETWORK_SSID_SIZE) {
    unsigned char b;
    dbus_message_iter_get_basic(&array, &b);
    ssid_str[idx++] = (char)b;
    dbus_message_iter_next(&array);
  }
  ssid_str[idx] = 0;
}

// Extract object path from variant (returns true on success)
static bool extract_object_path_from_property(DBusMessage* reply, const char** out) {
  if (!reply) {
    return false;
  }
  DBusMessageIter iter;
  if (!dbus_message_iter_init(reply, &iter)) {
    return false;
  }
  if (dbus_message_iter_get_arg_type(&iter) != DBUS_TYPE_VARIANT) {
    return false;
  }
  DBusMessageIter var;
  dbus_message_iter_recurse(&iter, &var);
  if (dbus_message_iter_get_arg_type(&var) == DBUS_TYPE_OBJECT_PATH) {
    dbus_message_iter_get_basic(&var, (void*)out);
    return true;
  }
  return false;
}

// Typed property getters (combine get_property + extract + unref)
static bool nm_get_uint32_property(DBusConnection* conn,
                                   const char* obj_path,
                                   const char* iface,
                                   const char* prop,
                                   uint32_t* out) {
  if (conn == NULL || out == NULL) {
    return false;
  }
  DBusMessage* reply = nm_get_property(conn, obj_path, iface, prop);
  if (reply == NULL) {
    return false;
  }
  bool ok = extract_uint32_from_property(reply, out);
  dbus_message_unref(reply);
  return ok;
}

static bool nm_get_bool_property(DBusConnection* conn,
                                 const char* obj_path,
                                 const char* iface,
                                 const char* prop,
                                 bool* out) {
  if (conn == NULL || out == NULL) {
    return false;
  }
  DBusMessage* reply = nm_get_property(conn, obj_path, iface, prop);
  if (reply == NULL) {
    return false;
  }
  bool ok = extract_bool_from_property(reply, out);
  dbus_message_unref(reply);
  return ok;
}

static bool nm_get_object_path_property(DBusConnection* conn,
                                        const char* obj_path,
                                        const char* iface,
                                        const char* prop,
                                        char* out,
                                        size_t outlen) {
  if (conn == NULL || out == NULL || outlen == 0) {
    return false;
  }
  out[0] = '\0';
  DBusMessage* reply = nm_get_property(conn, obj_path, iface, prop);
  if (reply == NULL) {
    return false;
  }
  const char* path = NULL;
  bool ok = extract_object_path_from_property(reply, &path);
  if (ok && path != NULL && path[0] != '\0') {
    snprintf(out, outlen, "%s", path);
    ok = true;
  } else {
    ok = false;
  }
  dbus_message_unref(reply);
  return ok;
}

static void nm_get_ssid_property(DBusConnection* conn,
                                 const char* obj_path,
                                 const char* iface,
                                 const char* prop,
                                 char ssid_str[NETWORK_SSID_SIZE]) {
  ssid_str[0] = 0;
  if (conn == NULL) {
    return;
  }
  DBusMessage* reply = nm_get_property(conn, obj_path, iface, prop);
  if (reply == NULL) {
    return;
  }
  extract_ssid_from_property(reply, ssid_str);
  dbus_message_unref(reply);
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

  if (*count >= WIFI_MAX_APS) {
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

// Request a scan on the given WiFi device. The scan itself is asynchronous; results show up in
// NetworkManager's access point list on a later query.
static void request_wifi_scan(DBusConnection* conn, const char* dev_path) {
  DBusMessage* msg = dbus_message_new_method_call("org.freedesktop.NetworkManager",
                                                  dev_path,
                                                  "org.freedesktop.NetworkManager.Device.Wireless",
                                                  "RequestScan");
  if (msg == NULL) {
    return;
  }

  DBusMessageIter args;
  dbus_message_iter_init_append(msg, &args);
  DBusMessageIter dict;
  if (!dbus_message_iter_open_container(&args, DBUS_TYPE_ARRAY, "{sv}", &dict)) {
    dbus_message_unref(msg);
    return;
  }
  dbus_message_iter_close_container(&args, &dict);

  DBusError err;
  dbus_error_init(&err);
  DBusMessage* reply = dbus_connection_send_with_reply_and_block(conn, msg, 2000, &err);
  dbus_message_unref(msg);
  if (reply == NULL) {
    LOG_DBG("RequestScan failed: %s", err.message);
    dbus_error_free(&err);
  } else {
    dbus_message_unref(reply);
  }
}

// Extract the SSID of the 802-11-wireless setting from a GetSettings reply (a{sa{sv}}). Returns
// true if an SSID was found.
static bool wifi_settings_extract_ssid(DBusMessage* reply, char ssid_str[NETWORK_SSID_SIZE]) {
  ssid_str[0] = 0;
  if (reply == NULL) {
    return false;
  }

  DBusMessageIter iter;
  if (!dbus_message_iter_init(reply, &iter) ||
      dbus_message_iter_get_arg_type(&iter) != DBUS_TYPE_ARRAY) {
    return false;
  }

  DBusMessageIter settings;
  dbus_message_iter_recurse(&iter, &settings);
  while (dbus_message_iter_get_arg_type(&settings) == DBUS_TYPE_DICT_ENTRY) {
    DBusMessageIter entry;
    dbus_message_iter_recurse(&settings, &entry);
    if (dbus_message_iter_get_arg_type(&entry) != DBUS_TYPE_STRING) {
      dbus_message_iter_next(&settings);
      continue;
    }
    const char* setting_name;
    dbus_message_iter_get_basic(&entry, (void*)&setting_name);
    dbus_message_iter_next(&entry);

    if (strcmp(setting_name, "802-11-wireless") == 0 &&
        dbus_message_iter_get_arg_type(&entry) == DBUS_TYPE_ARRAY) {
      DBusMessageIter props;
      dbus_message_iter_recurse(&entry, &props);
      while (dbus_message_iter_get_arg_type(&props) == DBUS_TYPE_DICT_ENTRY) {
        DBusMessageIter prop_entry;
        dbus_message_iter_recurse(&props, &prop_entry);
        const char* prop_name = NULL;
        if (dbus_message_iter_get_arg_type(&prop_entry) == DBUS_TYPE_STRING) {
          dbus_message_iter_get_basic(&prop_entry, (void*)&prop_name);
        }
        if (prop_name != NULL && strcmp(prop_name, "ssid") == 0) {
          dbus_message_iter_next(&prop_entry);
          if (dbus_message_iter_get_arg_type(&prop_entry) == DBUS_TYPE_VARIANT) {
            DBusMessageIter var;
            dbus_message_iter_recurse(&prop_entry, &var);
            if (dbus_message_iter_get_arg_type(&var) == DBUS_TYPE_ARRAY) {
              DBusMessageIter array;
              dbus_message_iter_recurse(&var, &array);
              size_t idx = 0;
              while (dbus_message_iter_get_arg_type(&array) == DBUS_TYPE_BYTE &&
                     (idx + 1) < NETWORK_SSID_SIZE) {
                unsigned char b;
                dbus_message_iter_get_basic(&array, &b);
                ssid_str[idx++] = (char)b;
                dbus_message_iter_next(&array);
              }
              ssid_str[idx] = 0;
              return true;
            }
          }
        }
        dbus_message_iter_next(&props);
      }
    }
    dbus_message_iter_next(&settings);
  }
  return false;
}

// Match saved NM connection profiles against the collected networks by SSID, filling in each
// network's conn_path. Only wireless connection profiles are considered.
static void get_wifi_profiles(DBusConnection* conn, network_wifi_t* aps, int n) {
  DBusMessage* msg = dbus_message_new_method_call(NM_BUS_NAME,
                                                  "/org/freedesktop/NetworkManager/Settings",
                                                  "org.freedesktop.NetworkManager.Settings",
                                                  "ListConnections");
  if (msg == NULL) {
    return;
  }
  DBusMessage* reply = dbus_connection_send_with_reply_and_block(conn, msg, -1, NULL);
  dbus_message_unref(msg);
  if (reply == NULL) {
    return;
  }

  DBusMessageIter iter;
  if (!dbus_message_iter_init(reply, &iter) ||
      dbus_message_iter_get_arg_type(&iter) != DBUS_TYPE_ARRAY) {
    dbus_message_unref(reply);
    return;
  }

  DBusMessageIter array;
  dbus_message_iter_recurse(&iter, &array);
  while (dbus_message_iter_get_arg_type(&array) == DBUS_TYPE_OBJECT_PATH) {
    const char* conn_path;
    dbus_message_iter_get_basic(&array, (void*)&conn_path);

    DBusMessage* settings_reply = nm_call_method(
        conn, conn_path, "org.freedesktop.NetworkManager.Settings.Connection", "GetSettings");
    if (settings_reply != NULL) {
      char ssid[NETWORK_SSID_SIZE] = {0};
      if (wifi_settings_extract_ssid(settings_reply, ssid) && ssid[0] != 0) {
        for (int i = 0; i < n; ++i) {
          if (aps[i].conn_path[0] == 0 && strcmp(aps[i].ssid, ssid) == 0) {
            snprintf(aps[i].conn_path, sizeof(aps[i].conn_path), "%s", conn_path);
          }
        }
      }
      dbus_message_unref(settings_reply);
    }

    dbus_message_iter_next(&array);
  }
  dbus_message_unref(reply);
}

// Activate an existing NM connection profile on the given WiFi device/AP.
static bool request_connection_activation(DBusConnection* conn,
                                          const char* conn_path,
                                          const char* dev_path,
                                          const char* ap_path) {
  DBusMessage* msg = dbus_message_new_method_call(NM_BUS_NAME,
                                                  "/org/freedesktop/NetworkManager",
                                                  "org.freedesktop.NetworkManager",
                                                  "ActivateConnection");
  if (msg == NULL) {
    return false;
  }
  DBusMessageIter args;
  dbus_message_iter_init_append(msg, &args);
  if (!dbus_message_iter_append_basic(&args, DBUS_TYPE_OBJECT_PATH, (const void*)&conn_path) ||
      !dbus_message_iter_append_basic(&args, DBUS_TYPE_OBJECT_PATH, (const void*)&dev_path) ||
      !dbus_message_iter_append_basic(&args, DBUS_TYPE_OBJECT_PATH, (const void*)&ap_path)) {
    dbus_message_unref(msg);
    return false;
  }

  DBusError err;
  dbus_error_init(&err);
  DBusMessage* reply = dbus_connection_send_with_reply_and_block(conn, msg, 5000, &err);
  dbus_message_unref(msg);
  if (reply == NULL) {
    LOG_ERR("ActivateConnection failed: %s", err.message);
    dbus_error_free(&err);
    return false;
  }
  dbus_message_unref(reply);
  return true;
}

// Connect to an open (no-password) WiFi network by creating a transient connection from the AP.
// The connection is volatile: it is not saved and is destroyed when disconnected.
static bool request_activate_open_network(DBusConnection* conn,
                                          const char* dev_path,
                                          const char* ap_path) {
  DBusMessage* msg = dbus_message_new_method_call(NM_BUS_NAME,
                                                  "/org/freedesktop/NetworkManager",
                                                  "org.freedesktop.NetworkManager",
                                                  "AddAndActivateConnection2");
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

  if (!dbus_message_iter_append_basic(&args, DBUS_TYPE_OBJECT_PATH, (const void*)&dev_path) ||
      !dbus_message_iter_append_basic(&args, DBUS_TYPE_OBJECT_PATH, (const void*)&ap_path)) {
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
      !dbus_message_iter_append_basic(&entry, DBUS_TYPE_STRING, (const void*)&persist_key)) {
    dbus_message_unref(msg);
    return false;
  }
  DBusMessageIter var;
  if (!dbus_message_iter_open_container(&entry, DBUS_TYPE_VARIANT, "s", &var) ||
      !dbus_message_iter_append_basic(&var, DBUS_TYPE_STRING, (const void*)&persist_value)) {
    dbus_message_unref(msg);
    return false;
  }
  dbus_message_iter_close_container(&entry, &var);
  dbus_message_iter_close_container(&options, &entry);
  dbus_message_iter_close_container(&args, &options);

  DBusError err;
  dbus_error_init(&err);
  DBusMessage* reply = dbus_connection_send_with_reply_and_block(conn, msg, 5000, &err);
  dbus_message_unref(msg);
  if (reply == NULL) {
    LOG_ERR("AddAndActivateConnection2 failed: %s", err.message);
    dbus_error_free(&err);
    return false;
  }
  dbus_message_unref(reply);
  return true;
}

// Query NetworkManager for the available WiFi networks and store the (up to
// NETWORK_MAX_WIFI_NETWORKS) strongest ones in the widget. Also requests a scan, throttled to
// WIFI_SCAN_INTERVAL_MS.
void network_nm_refresh_wifi_networks(network_t* self) {
  self->num_wifi_networks = 0;

  DBusConnection* conn = self->conn;
  if (conn == NULL) {
    return;
  }

  DBusError err;
  dbus_error_init(&err);

  DBusMessage* msg = dbus_message_new_method_call(NM_BUS_NAME,
                                                  "/org/freedesktop/NetworkManager",
                                                  "org.freedesktop.NetworkManager",
                                                  "GetDevices");
  if (msg == NULL) {
    return;
  }
  DBusMessage* reply = dbus_connection_send_with_reply_and_block(conn, msg, -1, &err);
  dbus_message_unref(msg);
  if (reply == NULL) {
    LOG_ERR("GetDevices failed: %s\n", err.message);
    dbus_error_free(&err);
    return;
  }

  DBusMessageIter iter;
  if (!dbus_message_iter_init(reply, &iter) ||
      dbus_message_iter_get_arg_type(&iter) != DBUS_TYPE_ARRAY) {
    dbus_message_unref(reply);
    return;
  }

  char wifi_dev_path[256] = "";
  char active_ap_path[256] = "";

  DBusMessageIter array;
  dbus_message_iter_recurse(&iter, &array);
  while (dbus_message_iter_get_arg_type(&array) == DBUS_TYPE_OBJECT_PATH) {
    const char* dev_path;
    dbus_message_iter_get_basic(&array, (void*)&dev_path);

    uint32_t dev_type = 0;
    nm_get_uint32_property(
        conn, dev_path, "org.freedesktop.NetworkManager.Device", "DeviceType", &dev_type);

    if (dev_type == NM_DEVICE_TYPE_WIFI) {
      snprintf(wifi_dev_path, sizeof(wifi_dev_path), "%s", dev_path);

      char ap_path_buf[256] = "";
      if (nm_get_object_path_property(conn,
                                      dev_path,
                                      "org.freedesktop.NetworkManager.Device.Wireless",
                                      "ActiveAccessPoint",
                                      ap_path_buf,
                                      sizeof(ap_path_buf)) &&
          ap_path_buf[0] != '\0' && strcmp(ap_path_buf, "/") != 0) {
        snprintf(active_ap_path, sizeof(active_ap_path), "%s", ap_path_buf);
      }
      break;
    }

    dbus_message_iter_next(&array);
  }

  dbus_message_unref(reply);

  if (wifi_dev_path[0] == 0) {
    return;
  }
  snprintf(self->wifi_dev_path, sizeof(self->wifi_dev_path), "%s", wifi_dev_path);

  // Request an active scan now and then, but not more often than WIFI_SCAN_INTERVAL_MS.
  if (throttle_ready(&self->wifi_scan, time_now_ms())) {
    request_wifi_scan(conn, wifi_dev_path);
  }

  // Collect all known access points.
  DBusMessage* ap_list = nm_call_method(
      conn, wifi_dev_path, "org.freedesktop.NetworkManager.Device.Wireless", "GetAllAccessPoints");
  if (ap_list == NULL) {
    return;
  }
  if (!dbus_message_iter_init(ap_list, &iter) ||
      dbus_message_iter_get_arg_type(&iter) != DBUS_TYPE_ARRAY) {
    dbus_message_unref(ap_list);
    return;
  }

  network_wifi_t aps[WIFI_MAX_APS];
  int n_aps = 0;

  dbus_message_iter_recurse(&iter, &array);
  while (dbus_message_iter_get_arg_type(&array) == DBUS_TYPE_OBJECT_PATH) {
    const char* ap_path;
    dbus_message_iter_get_basic(&array, (void*)&ap_path);

    char ssid[NETWORK_SSID_SIZE] = {0};
    int strength = 0;
    uint32_t flags = 0;
    uint32_t wpa_flags = 0;
    uint32_t rsn_flags = 0;
    uint32_t v = 0;

    nm_get_ssid_property(conn, ap_path, "org.freedesktop.NetworkManager.AccessPoint", "Ssid", ssid);

    if (nm_get_uint32_property(
            conn, ap_path, "org.freedesktop.NetworkManager.AccessPoint", "Strength", &v)) {
      strength = (int)v;
    }

    // Determine whether the AP is open (no password required): no legacy privacy (WEP) flag and no
    // WPA/RSN capabilities advertised.
    nm_get_uint32_property(
        conn, ap_path, "org.freedesktop.NetworkManager.AccessPoint", "Flags", &flags);
    nm_get_uint32_property(
        conn, ap_path, "org.freedesktop.NetworkManager.AccessPoint", "WpaFlags", &wpa_flags);
    nm_get_uint32_property(
        conn, ap_path, "org.freedesktop.NetworkManager.AccessPoint", "RsnFlags", &rsn_flags);

    bool open = ((flags & NM_802_11_AP_FLAGS_PRIVACY) == 0) && (wpa_flags == 0) && (rsn_flags == 0);
    bool connected = (active_ap_path[0] != 0) && (strcmp(ap_path, active_ap_path) == 0);
    wifi_networks_add(aps, &n_aps, ssid, ap_path, strength, connected, open);

    dbus_message_iter_next(&array);
  }
  dbus_message_unref(ap_list);

  // Make sure the currently connected network is present (it may be hidden from the scan list).
  if (self->status.ssid[0] != 0) {
    wifi_networks_add(aps, &n_aps, self->status.ssid, "", self->status.strength, true, false);
  }

  qsort(aps, (size_t)n_aps, sizeof(aps[0]), wifi_network_cmp);

  int n = n_aps < NETWORK_MAX_WIFI_NETWORKS ? n_aps : NETWORK_MAX_WIFI_NETWORKS;
  for (int i = 0; i < n; ++i) {
    self->wifi_networks[i] = aps[i];
  }
  self->num_wifi_networks = n;

  // Match saved connection profiles against the collected networks.
  get_wifi_profiles(conn, self->wifi_networks, n);
}

bool network_nm_get_status(network_t* self, network_status_t* status) {
  DBusConnection* conn = self->conn;
  if (conn == NULL) {
    return false;
  }
  self->active_ap_path[0] = '\0';

  DBusError err;
  dbus_error_init(&err);

  DBusMessage* msg = dbus_message_new_method_call(NM_BUS_NAME,
                                                  "/org/freedesktop/NetworkManager",
                                                  "org.freedesktop.NetworkManager",
                                                  "GetDevices");
  if (!msg) {
    return false;
  }
  DBusMessage* reply = dbus_connection_send_with_reply_and_block(conn, msg, -1, &err);
  dbus_message_unref(msg);
  if (!reply) {
    LOG_ERR("GetDevices failed: %s\n", err.message);
    dbus_error_free(&err);
    return false;
  }

  // Parse array of object paths
  DBusMessageIter iter;
  if (!dbus_message_iter_init(reply, &iter)) {
    dbus_message_unref(reply);
    return false;
  }
  if (dbus_message_iter_get_arg_type(&iter) != DBUS_TYPE_ARRAY) {
    dbus_message_unref(reply);
    return false;
  }
  DBusMessageIter array;
  dbus_message_iter_recurse(&iter, &array);

  // The Ethernet device that the wired on/off toggle acts on: prefer a device with an active
  // connection, otherwise keep the previously known device (e.g. the one that was just
  // disconnected), and fall back to the first Ethernet device.
  bool lan_dev_active = false;
  bool lan_dev_seen = false;
  char first_lan_dev_path[256] = "";

  while (dbus_message_iter_get_arg_type(&array) == DBUS_TYPE_OBJECT_PATH) {
    const char* dev_path;
    dbus_message_iter_get_basic(&array, (void*)&dev_path);

    // For each device, get "DeviceType" and "State" properties
    uint32_t dev_type = 0;
    uint32_t dev_state = 0;

    nm_get_uint32_property(
        conn, dev_path, "org.freedesktop.NetworkManager.Device", "DeviceType", &dev_type);
    nm_get_uint32_property(
        conn, dev_path, "org.freedesktop.NetworkManager.Device", "State", &dev_state);

    if (dev_type == NM_DEVICE_TYPE_ETHERNET) {
      status->lan_present = true;
      if (first_lan_dev_path[0] == '\0') {
        snprintf(first_lan_dev_path, sizeof(first_lan_dev_path), "%s", dev_path);
      }
      if (strcmp(self->lan_dev_path, dev_path) == 0) {
        lan_dev_seen = true;
      }

      // ActiveConnection: object path of the active connection, or "/" if none.
      char ac_path[256] = "";
      if (nm_get_object_path_property(conn,
                                      dev_path,
                                      "org.freedesktop.NetworkManager.Device",
                                      "ActiveConnection",
                                      ac_path,
                                      sizeof(ac_path)) &&
          ac_path[0] != '\0' && strcmp(ac_path, "/") != 0) {
        status->lan_enabled = true;

        if (!lan_dev_active) {
          // This is the device that the wired toggle acts on.
          lan_dev_active = true;
          snprintf(self->lan_dev_path, sizeof(self->lan_dev_path), "%s", dev_path);

          // Resolve the settings connection path so that we can re-activate it later with
          // ActivateConnection.
          char c_path[256] = "";
          if (nm_get_object_path_property(conn,
                                          ac_path,
                                          "org.freedesktop.NetworkManager.Connection.Active",
                                          "Connection",
                                          c_path,
                                          sizeof(c_path)) &&
              c_path[0] != '\0') {
            snprintf(self->lan_conn_path, sizeof(self->lan_conn_path), "%s", c_path);
          }
        }
      }

      if (dev_state == NM_DEVICE_STATE_ACTIVATED) {
        status->lan_up = true;
        char ip4_path[256] = "";
        if (nm_get_object_path_property(conn,
                                        dev_path,
                                        "org.freedesktop.NetworkManager.Device",
                                        "Ip4Config",
                                        ip4_path,
                                        sizeof(ip4_path)) &&
            ip4_path[0] != '\0' && strcmp(ip4_path, "/") != 0) {
          status->lan_conn = true;
        }
      }
    } else if (dev_type == NM_DEVICE_TYPE_WIFI) {
      // A WiFi device is present, so WiFi settings are available (even if the radio is off).
      status->wifi_present = true;
      if (dev_state == NM_DEVICE_STATE_ACTIVATED) {
        // For wifi, get ActiveAccessPoint (object path) from Device.Wireless ActiveAccessPoint
        // property
        status->wifi_up = true;
        char ap_path_cur[256] = "";
        if (nm_get_object_path_property(conn,
                                        dev_path,
                                        "org.freedesktop.NetworkManager.Device.Wireless",
                                        "ActiveAccessPoint",
                                        ap_path_cur,
                                        sizeof(ap_path_cur)) &&
            ap_path_cur[0] != '\0' && strcmp(ap_path_cur, "/") != 0) {
          // Remember the access point, so that we can tell when its properties change.
          snprintf(self->active_ap_path, sizeof(self->active_ap_path), "%s", ap_path_cur);

          // Get SSID and Strength from AccessPoint
          uint32_t v = 0;
          nm_get_ssid_property(conn,
                               ap_path_cur,
                               "org.freedesktop.NetworkManager.AccessPoint",
                               "Ssid",
                               status->ssid);
          if (nm_get_uint32_property(conn,
                                     ap_path_cur,
                                     "org.freedesktop.NetworkManager.AccessPoint",
                                     "Strength",
                                     &v)) {
            status->strength = (int)v;
          }
        }
        // Check if the Wifi device has an IPv4 config to determine L3 connectivity
        char ip4_path[256] = "";
        if (nm_get_object_path_property(conn,
                                        dev_path,
                                        "org.freedesktop.NetworkManager.Device",
                                        "Ip4Config",
                                        ip4_path,
                                        sizeof(ip4_path)) &&
            ip4_path[0] != '\0' && strcmp(ip4_path, "/") != 0) {
          status->wifi_conn = true;
        }
      }
    }

    dbus_message_iter_next(&array);
  }

  dbus_message_unref(reply);

  // Get overall connectivity.
  uint32_t connectivity = NM_CONNECTIVITY_UNKNOWN;
  if (nm_get_uint32_property(conn,
                             "/org/freedesktop/NetworkManager",
                             "org.freedesktop.NetworkManager",
                             "Connectivity",
                             &connectivity)) {
    switch (connectivity) {
      case NM_CONNECTIVITY_FULL:
        status->internet_status = NETWORK_INTERNET_FULL;
        break;
      case NM_CONNECTIVITY_LIMITED:
        status->internet_status = NETWORK_INTERNET_LIMITED;
        break;
      case NM_CONNECTIVITY_PORTAL:
        status->internet_status = NETWORK_INTERNET_PORTAL;
        break;
      case NM_CONNECTIVITY_NONE:
        status->internet_status = NETWORK_INTERNET_NONE;
        break;
      case NM_CONNECTIVITY_UNKNOWN:
      default:
        status->internet_status = NETWORK_INTERNET_UNKNOWN;
        break;
    }
  }

  // No Ethernet device has an active connection: keep the previously known device (so that the
  // wired toggle re-activates the device that was disconnected), or fall back to the first one.
  if (!lan_dev_active && !lan_dev_seen) {
    snprintf(self->lan_dev_path, sizeof(self->lan_dev_path), "%s", first_lan_dev_path);
  }

  // Get the global WiFi radio state (used by the WiFi on/off menu toggle).
  if (status->wifi_present) {
    nm_get_bool_property(conn,
                         "/org/freedesktop/NetworkManager",
                         "org.freedesktop.NetworkManager",
                         "WirelessEnabled",
                         &status->wifi_enabled);
  }

  status->presence_known = true;

  return true;
}

void network_nm_set_wifi_enabled(network_t* self, bool enabled) {
  if (nm_set_bool_property(self->conn,
                           "/org/freedesktop/NetworkManager",
                           "org.freedesktop.NetworkManager",
                           "WirelessEnabled",
                           enabled)) {
    self->raw_status.wifi_enabled = enabled;
    self->status.wifi_enabled = enabled;
  }
}

void network_nm_set_lan_enabled(network_t* self, bool enabled) {
  if (!enabled) {
    // Disconnect the device.
    DBusMessage* msg = nm_call_method(
        self->conn, self->lan_dev_path, "org.freedesktop.NetworkManager.Device", "Disconnect");
    if (msg != NULL) {
      dbus_message_unref(msg);
      self->raw_status.lan_enabled = false;
      self->status.lan_enabled = false;
    }
  } else {
    // Re-activate a connection on the device. Prefer the last known profile, otherwise let
    // NetworkManager pick the best connection for the device by passing "/" (NetworkManager picks
    // the best connection to activate for the given path).
    const char* conn_path = self->lan_conn_path[0] != 0 ? self->lan_conn_path : "/";
    if (request_connection_activation(self->conn, conn_path, self->lan_dev_path, "/")) {
      self->raw_status.lan_enabled = true;
      self->status.lan_enabled = true;
    }
  }
}

void network_nm_connect_wifi(network_t* self, const network_wifi_t* network) {
  const char* ap_path = network->ap_path[0] != 0 ? network->ap_path : "/";

  if (network->conn_path[0] != 0) {
    // Connect using the saved connection profile (credentials are stored by NetworkManager).
    request_connection_activation(self->conn, network->conn_path, self->wifi_dev_path, ap_path);
    return;
  }

  if (network->open) {
    // Open network: connect with a transient (volatile) connection.
    request_activate_open_network(self->conn, self->wifi_dev_path, ap_path);
  }
}
