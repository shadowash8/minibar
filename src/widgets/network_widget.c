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

#include <widgets/network_widget.h>

#ifdef __linux__
#define HAS_RTNETLINK
#endif

#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <poll.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <sys/uio.h>
#include <threads.h>
#include <unistd.h>

#ifdef HAS_RTNETLINK
#include <linux/if.h>
#include <linux/netlink.h>
#include <linux/rtnetlink.h>
#include <linux/wireless.h>
#include <sys/ioctl.h>
#endif  // HAS_RTNETLINK

#ifdef HAS_DBUS
#include <dbus/dbus.h>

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
#endif  // HAS_DBUS

#include <base/hash_utils.h>
#include <base/i18n.h>
#include <base/throttle.h>
#include <base/time_utils.h>
#include <config/config.h>
#include <gfx/gfx.h>
#include <gfx/icon_makers.h>
#include <gfx/image.h>
#include <gfx/mask.h>
#include <system/sys_utils.h>
#include <text/text_renderer.h>
#include <ui/menu_items.h>
#include <ui/widget.h>
#include <version.h>

#define LOG_MODULE "network_widget"
#define LOG_ENABLE_DBG 0
#include <base/log.h>

#define MAX_SSID_STR_LEN 33          // Including zero termination.
#define MAX_WIFI_NETWORKS 10         // Max number of WiFi networks shown in the menu.
#define WIFI_MAX_APS 64              // Max number of access points collected from NetworkManager.
#define WIFI_SCAN_INTERVAL_MS 10000  // Minimum time between WiFi scan requests (ms).
#define WIFI_LIST_REFRESH_INTERVAL_MS 5000  // Minimum time between WiFi list refreshes (ms).

enum internet_status_t {
  INET_STAT_NONE,
  INET_STAT_FULL,
  INET_STAT_LIMITED,
  INET_STAT_PORTAL,
  INET_STAT_UNKNOWN,
};

typedef struct {
  int strength;
  bool connected;
  bool open;
  char ssid[MAX_SSID_STR_LEN];
  char conn_path[256];  // Saved NM connection profile path, or "" if none exists.
  char ap_path[256];    // Object path of the access point to activate.
} wifi_network_t;

// Masks that we generate and use.
#define MASK_NETWORK_DISCONNECTED 0
#define MASK_NETWORK_CONNECTED 1
#define MASK_WIFI_OFF 2
#define MASK_WIFI_DISCONNECTED 3
#define MASK_WIFI_STRENGTH_0 4
#define MASK_WIFI_STRENGTH_1 5
#define MASK_WIFI_STRENGTH_2 6
#define MASK_WIFI_STRENGTH_3 7
#define NUM_MASKS 8

typedef struct {
  int strength;
  enum internet_status_t internet_status;
  char ssid[MAX_SSID_STR_LEN];
  bool lan_up;
  bool wifi_up;
  bool lan_conn;
  bool wifi_conn;
  bool presence_known;  // True if the presence flags below are reliable.
  bool wifi_present;    // A WiFi device exists in NetworkManager.
  bool wifi_enabled;    // NetworkManager's global WirelessEnabled state.
  bool lan_present;     // A wired (Ethernet) device exists in NetworkManager.
  bool lan_enabled;     // Whether the wired device currently has an active connection.
} network_status_t;

typedef struct {
  widget_t base;

#ifdef HAS_DBUS
  DBusConnection* conn;
#endif

  mtx_t check_mtx;
  cnd_t check_cnd;
  thrd_t check_thread;
  bool thread_created;
  bool query_pending;
  bool terminate_thread;
  atomic_int check_result;

  uint64_t created_ms;  // Creation time (for the initial fast polling period).
  bool warmed_up;       // true once the initial fast polling period is over.
  throttle_t poll;
  throttle_t internet_poll;

  network_status_t status;

  wifi_network_t wifi_networks[MAX_WIFI_NETWORKS];
  wifi_network_t menu_entries[MAX_WIFI_NETWORKS];  // Stable per-slot menu data.
  int num_wifi_networks;
  throttle_t wifi_scan;
  throttle_t wifi_list;  // Throttles the WiFi network list refreshes (menu).
  char wifi_dev_path[256];
  char lan_dev_path[256];   // Object path of the wired (Ethernet) device.
  char lan_conn_path[256];  // Last active connection path on the wired device.

  mask_t* masks[NUM_MASKS];

  char* click_tool;
  menu_items_t* menu_items;
} network_widget_t;

//-------------------------------------------------------------------------------------------------
// Configuration.
//-------------------------------------------------------------------------------------------------

#define POLL_WARMUP_MS 10000             // Initial period with fast polling (ms).
#define POLL_WARMUP_INTERVAL_MS 200      // Poll interval during the initial period (ms).
#define POLL_INTERVAL_MS 2000            // Poll interval (ms).
#define INTERNET_POLL_INTERVAL_MS 12000  // Full internet connectivity check interval (ms).
#define MASK_HEIGHT_PERC 56              // Height of masks (% of bar height).
#define MASK_SPACING_PERC 10             // Spacing between mask and text (% of the image height).

//-------------------------------------------------------------------------------------------------
// Click tool helpers.
//-------------------------------------------------------------------------------------------------

/// @brief Resolve the click tool command (configured or fallback).
/// @returns A strdup'd command string, or NULL if no tool was found.
static char* resolve_click_tool(const config_t* cfg) {
  // Common network config tools, in priority order.
  static const char* const candidates[] = {
      "nm-connection-editor",
      "lp-connection-editor",
      "kdeconnect-settings",
      "connman-gtk",
      "xfce4-settings-manager",
      "mate-network-properties",
      "nm-tray",
      NULL,
  };
  return sys_find_tool(cfg->network_tool, candidates);
}

/// @brief Menu action: launch the network config tool.
static void network_widget_action_open_settings(widget_t* base, void* user_data) {
  (void)user_data;
  network_widget_t* self = (network_widget_t*)base;
  if (self == NULL || self->click_tool == NULL) {
    return;
  }

  sys_launch_program(self->click_tool, NULL, false);
}

//------------------------------------------------------------------------------------------------
// Remote host connectivity check thread.
//------------------------------------------------------------------------------------------------

#define REMOTE_HOST "example.com"
#define REMOTE_PORT 80
#define REMOTE_CONNECT_TIMEOUT_MS 3000

static int parse_http_status_code(const char* buf, const char* end) {
  const char* p = buf;
  // skip past "HTTP/1.x "
  while (p < end && *p && *p != ' ') {
    p++;
  }
  if (p < end && *p == ' ') {
    p++;
  }
  if (p + 2 >= end) {
    return 0;
  }
  if (p[0] >= '0' && p[0] <= '9' && p[1] >= '0' && p[1] <= '9' && p[2] >= '0' && p[2] <= '9') {
    return ((p[0] - '0') * 100) + ((p[1] - '0') * 10) + (p[2] - '0');
  }
  return 0;
}

static enum internet_status_t check_remote_host(const char* host, uint16_t port, int timeout_ms) {
  struct addrinfo hints = {0};
  hints.ai_family = AF_UNSPEC;
  hints.ai_socktype = SOCK_STREAM;

  char port_str[8];
  snprintf(port_str, sizeof(port_str), "%d", (int)port);

  struct addrinfo* ai = NULL;
  int ret = getaddrinfo(host, port_str, &hints, &ai);
  if (ret != 0 || !ai) {
    return INET_STAT_LIMITED;
  }

  int fd = -1;
  for (struct addrinfo* rp = ai; rp; rp = rp->ai_next) {
    fd = socket(rp->ai_family, rp->ai_socktype | SOCK_CLOEXEC, rp->ai_protocol);
    if (fd < 0) {
      continue;
    }

    int flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    if (connect(fd, rp->ai_addr, rp->ai_addrlen) == 0) {
      break;
    }

    if (errno == EINPROGRESS) {
      struct pollfd pfd = {.fd = fd, .events = POLLOUT};
      ret = poll(&pfd, 1, timeout_ms);
      if (ret > 0 && (pfd.revents & POLLOUT)) {
        int err = 0;
        socklen_t elen = sizeof(err);
        if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &elen) == 0 && err == 0) {
          break;
        }
      }
    }

    close(fd);
    fd = -1;
  }

  freeaddrinfo(ai);

  if (fd < 0) {
    return INET_STAT_LIMITED;
  }

  // Send HTTP GET request
  char req[1024];
  int req_len = snprintf(req,
                         sizeof(req),
                         "GET / HTTP/1.0\r\n"
                         "Host: %s\r\n"
                         "User-Agent: minibar/" MINIBAR_VERSION
                         " (+https://codeberg.org/mbitsnbites/minibar)\r\n"
                         "Connection: close\r\n"
                         "\r\n",
                         host);

  ssize_t sent = send(fd, req, (size_t)req_len, MSG_NOSIGNAL);
  if (sent != req_len) {
    close(fd);
    return INET_STAT_LIMITED;
  }

  // Read response
  char buf[4096];
  size_t total = 0;

  while (total < sizeof(buf) - 1) {
    struct pollfd pfd = {.fd = fd, .events = POLLIN};
    ret = poll(&pfd, 1, timeout_ms);
    if (ret <= 0) {
      break;
    }

    ssize_t n = recv(fd, buf + total, sizeof(buf) - 1 - total, 0);
    if (n <= 0) {
      break;
    }
    total += (size_t)n;
    // recv() never returns more than requested, so total < sizeof(buf).
    // NOLINTNEXTLINE(clang-analyzer-security.ArrayBound)
    buf[total] = 0;

    if (strstr(buf, "\r\n")) {
      break;
    }
  }

  close(fd);
  buf[total] = 0;

  int status_code = parse_http_status_code(buf, buf + total);
  if (status_code >= 200 && status_code < 300) {
    return INET_STAT_FULL;
  }
  if (status_code >= 300 && status_code < 400) {
    return INET_STAT_PORTAL;
  }
  return INET_STAT_LIMITED;
}

static int worker_thread(void* arg) {
  network_widget_t* self = (network_widget_t*)arg;

  // Thread main loop.
  mtx_lock(&self->check_mtx);
  while (!self->terminate_thread) {
    mtx_unlock(&self->check_mtx);

    // Check if we're connected to the internet.
    enum internet_status_t result =
        check_remote_host(REMOTE_HOST, REMOTE_PORT, REMOTE_CONNECT_TIMEOUT_MS);
    atomic_store(&self->check_result, (int)result);

    // Weit for a message from the main thread (terminate or poll again).
    mtx_lock(&self->check_mtx);
    while (!self->query_pending && !self->terminate_thread) {
      cnd_wait(&self->check_cnd, &self->check_mtx);
    }
    if (self->terminate_thread) {
      break;
    }
    self->query_pending = false;
  }
  mtx_unlock(&self->check_mtx);

  LOG_INFO("internet connectivity check thread exiting");
  return 0;
}

//------------------------------------------------------------------------------------------------
// DBUS query logic.
//------------------------------------------------------------------------------------------------

#ifdef HAS_DBUS

static const char* NM_BUS_NAME = "org.freedesktop.NetworkManager";

static DBusConnection* connect_system_bus(void) {
  DBusError err;
  dbus_error_init(&err);
  DBusConnection* conn = dbus_bus_get(DBUS_BUS_SYSTEM, &err);
  if (!conn) {
    LOG_ERR("failed to connect to system bus: %s\n", err.message);
    dbus_error_free(&err);
  }
  return conn;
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
static void extract_ssid_from_property(DBusMessage* reply, char ssid_str[MAX_SSID_STR_LEN]) {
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
  while (dbus_message_iter_get_arg_type(&array) == DBUS_TYPE_BYTE && (idx + 1) < MAX_SSID_STR_LEN) {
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
                                 char ssid_str[MAX_SSID_STR_LEN]) {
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
static void wifi_networks_add(wifi_network_t* aps,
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

  snprintf(aps[*count].ssid, MAX_SSID_STR_LEN, "%s", ssid);
  snprintf(aps[*count].ap_path, sizeof(aps[*count].ap_path), "%s", ap_path);
  aps[*count].strength = strength;
  aps[*count].connected = connected;
  aps[*count].open = open;
  ++(*count);
}

// Sort networks: connected first, then by signal strength (descending), then by SSID.
static int wifi_network_cmp(const void* pa, const void* pb) {
  const wifi_network_t* a = (const wifi_network_t*)pa;
  const wifi_network_t* b = (const wifi_network_t*)pb;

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
static bool wifi_settings_extract_ssid(DBusMessage* reply, char ssid_str[MAX_SSID_STR_LEN]) {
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
                     (idx + 1) < MAX_SSID_STR_LEN) {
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
static void get_wifi_profiles(DBusConnection* conn, wifi_network_t* aps, int n) {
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
      char ssid[MAX_SSID_STR_LEN] = {0};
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

// Query NetworkManager for the available WiFi networks and store the (up to MAX_WIFI_NETWORKS)
// strongest ones in the widget. Also requests a scan, throttled to WIFI_SCAN_INTERVAL_MS.
static void get_wifi_networks_dbus(network_widget_t* self) {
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

  wifi_network_t aps[WIFI_MAX_APS];
  int n_aps = 0;

  dbus_message_iter_recurse(&iter, &array);
  while (dbus_message_iter_get_arg_type(&array) == DBUS_TYPE_OBJECT_PATH) {
    const char* ap_path;
    dbus_message_iter_get_basic(&array, (void*)&ap_path);

    char ssid[MAX_SSID_STR_LEN] = {0};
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

  int n = n_aps < MAX_WIFI_NETWORKS ? n_aps : MAX_WIFI_NETWORKS;
  for (int i = 0; i < n; ++i) {
    self->wifi_networks[i] = aps[i];
  }
  self->num_wifi_networks = n;

  // Match saved connection profiles against the collected networks.
  get_wifi_profiles(conn, self->wifi_networks, n);
}

static bool get_network_status_dbus(network_widget_t* self, network_status_t* status) {
  DBusConnection* conn = self->conn;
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
        status->internet_status = INET_STAT_FULL;
        break;
      case NM_CONNECTIVITY_LIMITED:
        status->internet_status = INET_STAT_LIMITED;
        break;
      case NM_CONNECTIVITY_PORTAL:
        status->internet_status = INET_STAT_PORTAL;
        break;
      case NM_CONNECTIVITY_NONE:
        status->internet_status = INET_STAT_NONE;
        break;
      case NM_CONNECTIVITY_UNKNOWN:
      default:
        status->internet_status = INET_STAT_UNKNOWN;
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

#endif  // HAS_DBUS

//------------------------------------------------------------------------------------------------
// WiFi network list.
//------------------------------------------------------------------------------------------------

// Refresh the list of available WiFi networks. Only called while the menu is open (from
// get_menu_items), so that we do not query NetworkManager unnecessarily.
static void network_widget_refresh_wifi(network_widget_t* self) {
#ifdef HAS_DBUS
  get_wifi_networks_dbus(self);
#else
  self->num_wifi_networks = 0;
#endif
}

//------------------------------------------------------------------------------------------------
// rtnetlink query logic.
//------------------------------------------------------------------------------------------------

#ifdef HAS_RTNETLINK

static void get_wifi_info_ioctl(const char* ifname, network_status_t* status) {
  int sock = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
  if (sock < 0) {
    return;
  }

  struct iwreq wrq;
  memset(&wrq, 0, sizeof(wrq));
  strncpy(wrq.ifr_name, ifname, IFNAMSIZ - 1);

  // SSID via SIOCGIWESSID.
  char ssid_buf[IW_ESSID_MAX_SIZE + 1] = {0};
  wrq.u.essid.pointer = ssid_buf;
  wrq.u.essid.length = sizeof(ssid_buf);
  if (ioctl(sock, SIOCGIWESSID, &wrq) == 0) {
    size_t len = wrq.u.essid.length;
    if (len > MAX_SSID_STR_LEN - 1) {
      len = MAX_SSID_STR_LEN - 1;
    }
    if (len > 0) {
      memcpy(status->ssid, ssid_buf, len);
      status->ssid[len] = 0;
    }
  }

  // Signal via SIOCGIWSTATS (best-effort).
  struct iw_statistics stats;
  memset(&stats, 0, sizeof(stats));
  wrq.u.data.pointer = &stats;
  wrq.u.data.length = sizeof(stats);
  if (ioctl(sock, SIOCGIWSTATS, &wrq) == 0) {
    if (stats.qual.updated & IW_QUAL_DBM) {
      int dbm = (int)(int8_t)stats.qual.level;
      int percent = ((dbm + 90) * 100) / 60;
      if (percent < 0) {
        percent = 0;
      } else if (percent > 100) {
        percent = 100;
      }
      status->strength = percent;
    }
  }

  close(sock);
}

static bool get_network_status_rtnetlink(network_widget_t* self, network_status_t* status) {
  (void)self;

  int fd = socket(AF_NETLINK, SOCK_RAW | SOCK_CLOEXEC, NETLINK_ROUTE);
  if (fd < 0) {
    return false;
  }

  struct sockaddr_nl sa = {.nl_family = AF_NETLINK};
  if (bind(fd, (struct sockaddr*)&sa, sizeof(sa)) < 0) {
    close(fd);
    return false;
  }

  //--- Link dump ---------------------------------------------------------------

  struct {
    struct nlmsghdr nlh;
    struct ifinfomsg ifi;
  } link_req = {.nlh = {.nlmsg_len = NLMSG_LENGTH(sizeof(struct ifinfomsg)),
                        .nlmsg_type = RTM_GETLINK,
                        .nlmsg_flags = NLM_F_REQUEST | NLM_F_DUMP,
                        .nlmsg_seq = 1}};

  struct sockaddr_nl kernel = {.nl_family = AF_NETLINK};
  struct iovec link_iov = {.iov_base = &link_req, .iov_len = link_req.nlh.nlmsg_len};
  struct msghdr link_msg = {
      .msg_name = &kernel, .msg_namelen = sizeof(kernel), .msg_iov = &link_iov, .msg_iovlen = 1};
  if (sendmsg(fd, &link_msg, 0) < 0) {
    close(fd);
    return false;
  }

  struct {
    int index;
    char name[IFNAMSIZ];
    bool up;
    bool running;
    bool is_wifi;
    bool is_physical;
  } ifaces[32];
  int n_ifaces = 0;

  bool done = false;
  char buf[8192];

  while (!done) {
    struct iovec iov = {.iov_base = buf, .iov_len = sizeof(buf)};
    struct msghdr msg = {
        .msg_name = &kernel, .msg_namelen = sizeof(kernel), .msg_iov = &iov, .msg_iovlen = 1};
    ssize_t len = recvmsg(fd, &msg, 0);
    if (len <= 0) {
      break;
    }

    struct nlmsghdr* nlh;
    for (nlh = (struct nlmsghdr*)buf; NLMSG_OK(nlh, len); nlh = NLMSG_NEXT(nlh, len)) {
      if (nlh->nlmsg_type == NLMSG_DONE) {
        done = true;
        break;
      }
      if (nlh->nlmsg_type == NLMSG_ERROR) {
        continue;
      }
      if (nlh->nlmsg_type != RTM_NEWLINK || n_ifaces >= 32) {
        continue;
      }

      struct ifinfomsg* ifi = (struct ifinfomsg*)NLMSG_DATA(nlh);
      ifaces[n_ifaces].index = ifi->ifi_index;
      ifaces[n_ifaces].up = (ifi->ifi_flags & IFF_UP) != 0;
      ifaces[n_ifaces].running = (ifi->ifi_flags & IFF_RUNNING) != 0;
      ifaces[n_ifaces].name[0] = 0;

      struct rtattr* rta;
      unsigned int alen = IFLA_PAYLOAD(nlh);
      for (rta = IFLA_RTA(ifi); RTA_OK(rta, (int)alen); rta = RTA_NEXT(rta, alen)) {
        if (rta->rta_type == IFLA_IFNAME) {
          size_t nl = RTA_PAYLOAD(rta);
          if (nl >= IFNAMSIZ) {
            nl = IFNAMSIZ - 1;
          }
          memcpy(ifaces[n_ifaces].name, RTA_DATA(rta), nl);
          ifaces[n_ifaces].name[nl] = 0;
          break;
        }
      }

      if (ifaces[n_ifaces].name[0]) {
        char path[300];
        snprintf(path, sizeof(path), "/sys/class/net/%s/wireless", ifaces[n_ifaces].name);
        ifaces[n_ifaces].is_wifi = (access(path, F_OK) == 0);
        snprintf(path, sizeof(path), "/sys/class/net/%s/device", ifaces[n_ifaces].name);
        ifaces[n_ifaces].is_physical = (access(path, F_OK) == 0);
        n_ifaces++;
      }
    }
  }

  //--- Address dump ------------------------------------------------------------

  struct {
    struct nlmsghdr nlh;
    struct ifaddrmsg ifa;
  } addr_req = {.nlh = {.nlmsg_len = NLMSG_LENGTH(sizeof(struct ifaddrmsg)),
                        .nlmsg_type = RTM_GETADDR,
                        .nlmsg_flags = NLM_F_REQUEST | NLM_F_DUMP,
                        .nlmsg_seq = 2},
                .ifa = {.ifa_family = AF_UNSPEC}};

  struct iovec addr_iov = {.iov_base = &addr_req, .iov_len = addr_req.nlh.nlmsg_len};
  struct msghdr addr_msg = {
      .msg_name = &kernel, .msg_namelen = sizeof(kernel), .msg_iov = &addr_iov, .msg_iovlen = 1};
  if (sendmsg(fd, &addr_msg, 0) < 0) {
    close(fd);
    return false;
  }

  bool has_addr[32] = {false};

  done = false;
  while (!done) {
    struct iovec iov = {.iov_base = buf, .iov_len = sizeof(buf)};
    struct msghdr msg = {
        .msg_name = &kernel, .msg_namelen = sizeof(kernel), .msg_iov = &iov, .msg_iovlen = 1};
    ssize_t len = recvmsg(fd, &msg, 0);
    if (len <= 0) {
      break;
    }

    struct nlmsghdr* nlh;
    for (nlh = (struct nlmsghdr*)buf; NLMSG_OK(nlh, len); nlh = NLMSG_NEXT(nlh, len)) {
      if (nlh->nlmsg_type == NLMSG_DONE) {
        done = true;
        break;
      }
      if (nlh->nlmsg_type == NLMSG_ERROR) {
        continue;
      }
      if (nlh->nlmsg_type != RTM_NEWADDR) {
        continue;
      }

      struct ifaddrmsg* ifa = (struct ifaddrmsg*)NLMSG_DATA(nlh);
      if (ifa->ifa_family != AF_INET) {
        continue;
      }

      // Find matching interface
      for (int i = 0; i < n_ifaces; i++) {
        if (ifaces[i].index != (int)ifa->ifa_index) {
          continue;
        }

        struct rtattr* rta;
        unsigned int alen = IFA_PAYLOAD(nlh);
        for (rta = IFA_RTA(ifa); RTA_OK(rta, (int)alen); rta = RTA_NEXT(rta, alen)) {
          if (rta->rta_type == IFA_LOCAL || rta->rta_type == IFA_ADDRESS) {
            struct in_addr* addr = RTA_DATA(rta);
            if (addr->s_addr != 0 && addr->s_addr != htonl(INADDR_LOOPBACK)) {
              has_addr[i] = true;
            }
          }
        }
        break;
      }
    }
  }

  close(fd);

  for (int i = 0; i < n_ifaces; i++) {
    // Track device presence even when the interface is down.
    if (ifaces[i].is_wifi) {
      status->wifi_present = true;
      if (ifaces[i].up) {
        status->wifi_enabled = true;
      }
    } else if (ifaces[i].is_physical) {
      status->lan_present = true;
    }

    if (!ifaces[i].running) {
      continue;
    }
    if (ifaces[i].is_wifi) {
      status->wifi_up = true;
      if (has_addr[i]) {
        status->wifi_conn = true;
      }
    } else if (ifaces[i].is_physical) {
      status->lan_up = true;
      if (has_addr[i]) {
        status->lan_conn = true;
      }
    }
  }

  status->presence_known = true;

  // Get WiFi SSID and signal via ioctl for connected WiFi interfaces.
  for (int i = 0; i < n_ifaces; i++) {
    if (ifaces[i].is_wifi && ifaces[i].running && has_addr[i]) {
      if (status->ssid[0] == 0) {
        get_wifi_info_ioctl(ifaces[i].name, status);
      }
    }
  }

  return true;
}

#endif  // HAS_RTNETLINK

//-------------------------------------------------------------------------------------------------
// Main network status provider entry point.
//-------------------------------------------------------------------------------------------------

static network_status_t get_network_status(network_widget_t* self, bool do_internet_poll) {
  network_status_t status = {
      .strength = -1,
      .internet_status = INET_STAT_UNKNOWN,
  };
  bool got_status = false;

#ifdef HAS_DBUS
  if (!got_status) {
    got_status = get_network_status_dbus(self, &status);
  }
#endif  // HAS_DBUS
#if defined(HAS_RTNETLINK)
  if (!got_status) {
    get_network_status_rtnetlink(self, &status);
  }
#endif  // HAS_RTNETLINK

  // Fallback: If connectivity is UNKNOWN but a device has IP config, determine internet
  // connectivity via a background worker thread that tries to access the internet.
  if (status.internet_status == INET_STAT_UNKNOWN && (status.lan_conn || status.wifi_conn)) {
    // We have a network connection, but we still don't know if it's full internet connectivity.
    status.internet_status = INET_STAT_LIMITED;

    // Start a HTTP polling thread if it has not already been started.
    if (!self->thread_created) {
      if (thrd_create(&self->check_thread, worker_thread, self) == thrd_success) {
        self->thread_created = true;
      }
    }

    if (self->thread_created) {
      if (do_internet_poll) {
        // Request from the thread to query the internet.
        mtx_lock(&self->check_mtx);
        self->query_pending = true;
        cnd_signal(&self->check_cnd);
        mtx_unlock(&self->check_mtx);
      }

      // Get the status, so far, from the thread.
      enum internet_status_t r = (enum internet_status_t)atomic_load(&self->check_result);
      if (r != INET_STAT_UNKNOWN) {
        status.internet_status = r;
      }
    }
  }

  return status;
}

//-------------------------------------------------------------------------------------------------
// WiFi on/off toggle.
//-------------------------------------------------------------------------------------------------

/// @brief Whether the WiFi on/off menu item and the WiFi network list are available.
static bool network_widget_wifi_available(const network_widget_t* self) {
#ifdef HAS_DBUS
  return self->conn != NULL && self->status.wifi_present;
#else
  (void)self;
  return false;
#endif
}

/// @brief Menu action: toggle the global WiFi radio (via NetworkManager).
static void network_widget_action_toggle_wifi(widget_t* base, void* user_data) {
  (void)user_data;
  network_widget_t* self = (network_widget_t*)base;
  if (self == NULL) {
    return;
  }

#ifdef HAS_DBUS
  bool new_state = !self->status.wifi_enabled;
  if (nm_set_bool_property(self->conn,
                           "/org/freedesktop/NetworkManager",
                           "org.freedesktop.NetworkManager",
                           "WirelessEnabled",
                           new_state)) {
    self->status.wifi_enabled = new_state;
  }
#endif
}

/// @brief Whether the Wired on/off menu item is available.
static bool network_widget_lan_available(const network_widget_t* self) {
#ifdef HAS_DBUS
  return self->conn != NULL && self->status.lan_present;
#else
  (void)self;
  return false;
#endif
}

/// @brief Menu action: toggle the wired (Ethernet) connection on/off (via NetworkManager).
static void network_widget_action_toggle_lan(widget_t* base, void* user_data) {
  (void)user_data;
  network_widget_t* self = (network_widget_t*)base;
  if (self == NULL) {
    return;
  }

#ifdef HAS_DBUS
  if (self->status.lan_enabled) {
    // Connected: disconnect the device.
    DBusMessage* msg = nm_call_method(
        self->conn, self->lan_dev_path, "org.freedesktop.NetworkManager.Device", "Disconnect");
    if (msg != NULL) {
      dbus_message_unref(msg);
      self->status.lan_enabled = false;
    }
  } else {
    // Disconnected: re-activate a connection on the device. Prefer the last known profile,
    // otherwise let NetworkManager pick the best connection for the device by passing "/"
    // (NetworkManager picks the best connection to activate for the given path).
    const char* conn_path = self->lan_conn_path[0] != 0 ? self->lan_conn_path : "/";
    if (request_connection_activation(self->conn, conn_path, self->lan_dev_path, "/")) {
      self->status.lan_enabled = true;
    }
  }
#endif
}

/// @brief Menu action: connect to a WiFi network.
///
/// Networks with a saved NM connection profile are activated with that profile (using its stored
/// credentials). Open (no-password) networks are connected with a transient, volatile connection.
/// Other networks have no action and are listed as disabled.
static void network_widget_action_connect_network(widget_t* base, void* user_data) {
  network_widget_t* self = (network_widget_t*)base;
  if (self == NULL || user_data == NULL) {
    return;
  }

  const wifi_network_t* entry = (const wifi_network_t*)user_data;

#ifdef HAS_DBUS
  const char* ap_path = entry->ap_path[0] != 0 ? entry->ap_path : "/";

  if (entry->conn_path[0] != 0) {
    // Connect using the saved connection profile (credentials are stored by NetworkManager).
    request_connection_activation(self->conn, entry->conn_path, self->wifi_dev_path, ap_path);
    return;
  }

  if (entry->open) {
    // Open network: connect with a transient (volatile) connection.
    request_activate_open_network(self->conn, self->wifi_dev_path, ap_path);
  }
#else
  (void)entry;
#endif
}

//-------------------------------------------------------------------------------------------------
// Graphics rendering logic.
//-------------------------------------------------------------------------------------------------

static void network_widget_refresh_masks(network_widget_t* self, int img_height) {
  if (self == NULL) {
    return;
  }

  // Mask height, in pixels.
  int mask_height = (img_height * MASK_HEIGHT_PERC + 50) / 100;

  // Re-generate masks if necessary.
  for (int n = 0; n < NUM_MASKS; ++n) {
    if (self->masks[n] != NULL && self->masks[n]->height != mask_height) {
      mask_destroy(self->masks[n]);
      self->masks[n] = NULL;
    }
  }
  if (self->masks[MASK_NETWORK_DISCONNECTED] == NULL) {
    self->masks[MASK_NETWORK_DISCONNECTED] =
        make_network_icon(mask_height, mask_height, ICON_STYLE_DISCONNECTED);
  }
  if (self->masks[MASK_NETWORK_CONNECTED] == NULL) {
    self->masks[MASK_NETWORK_CONNECTED] =
        make_network_icon(mask_height, mask_height, ICON_STYLE_ACTIVE);
  }
  if (self->masks[MASK_WIFI_OFF] == NULL) {
    self->masks[MASK_WIFI_OFF] = make_wifi_icon(mask_height, mask_height, 0, ICON_STYLE_OFF);
  }
  if (self->masks[MASK_WIFI_DISCONNECTED] == NULL) {
    self->masks[MASK_WIFI_DISCONNECTED] =
        make_wifi_icon(mask_height, mask_height, 0, ICON_STYLE_DISCONNECTED);
  }
  if (self->masks[MASK_WIFI_STRENGTH_0] == NULL) {
    self->masks[MASK_WIFI_STRENGTH_0] =
        make_wifi_icon(mask_height, mask_height, 0, ICON_STYLE_ACTIVE);
  }
  if (self->masks[MASK_WIFI_STRENGTH_1] == NULL) {
    self->masks[MASK_WIFI_STRENGTH_1] =
        make_wifi_icon(mask_height, mask_height, 1, ICON_STYLE_ACTIVE);
  }
  if (self->masks[MASK_WIFI_STRENGTH_2] == NULL) {
    self->masks[MASK_WIFI_STRENGTH_2] =
        make_wifi_icon(mask_height, mask_height, 2, ICON_STYLE_ACTIVE);
  }
  if (self->masks[MASK_WIFI_STRENGTH_3] == NULL) {
    self->masks[MASK_WIFI_STRENGTH_3] =
        make_wifi_icon(mask_height, mask_height, 3, ICON_STYLE_ACTIVE);
  }
}

//-------------------------------------------------------------------------------------------------
// Interface implementation.
//-------------------------------------------------------------------------------------------------

static void network_widget_destroy(widget_t* base) {
  network_widget_t* self = (network_widget_t*)base;
  if (self == NULL) {
    return;
  }

  // Terminate the thread, if any.
  if (self->thread_created) {
    mtx_lock(&self->check_mtx);
    self->terminate_thread = true;
    cnd_signal(&self->check_cnd);
    mtx_unlock(&self->check_mtx);
    thrd_join(self->check_thread, NULL);
  }
  cnd_destroy(&self->check_cnd);
  mtx_destroy(&self->check_mtx);

#ifdef HAS_DBUS
  if (self->conn != NULL) {
    dbus_connection_unref(self->conn);
  }
#endif

  // Free masks.
  for (int n = 0; n < NUM_MASKS; ++n) {
    mask_destroy(self->masks[n]);
  }

  free(self->click_tool);
  menu_items_destroy(self->menu_items);

  free(self);

  LOG_INFO("network widget destroyed");
}

static void network_widget_update(widget_t* base, uint64_t now_ms) {
  network_widget_t* self = (network_widget_t*)base;
  if (self == NULL) {
    return;
  }

  // Throttle polling to reduce system load (network status does not change that often).
  // Special case: Poll quickly during the first few seconds (in order to quickly stabilize on the
  // network status when we are starting fresh).
  if (!self->warmed_up && (now_ms - self->created_ms) >= POLL_WARMUP_MS) {
    self->warmed_up = true;
    throttle_init(&self->poll, POLL_INTERVAL_MS);
    throttle_restart(&self->poll, now_ms);
  }
  if (!throttle_ready(&self->poll, now_ms)) {
    return;
  }

  // Use a longer poll interval for the full internet connectivity check.
  bool do_internet_poll = throttle_ready(&self->internet_poll, now_ms);

  // Get the network status.
  self->status = get_network_status(self, do_internet_poll);
}

// Map a WiFi signal strength to one of the four WiFi icon levels (0-3).
static int network_widget_strength_level(int strength) {
  if (strength <= 20) {
    return 0;
  }
  if (strength <= 50) {
    return 1;
  }
  if (strength <= 70) {
    return 2;
  }
  return 3;
}

static uint64_t network_widget_visual_hash(widget_t* base) {
  network_widget_t* self = (network_widget_t*)base;
  const network_status_t* status = &self->status;

  uint64_t h = hash_combine_int(0, status->internet_status);
  h = hash_combine_bool(h, status->presence_known);
  h = hash_combine_bool(h, status->lan_present);
  h = hash_combine_bool(h, status->wifi_present);
  h = hash_combine_bool(h, status->wifi_enabled);
  h = hash_combine_bool(h, status->lan_conn);
  h = hash_combine_bool(h, status->wifi_conn);
  if (!status->lan_conn && status->wifi_conn) {
    h = hash_combine_int(h, network_widget_strength_level(status->strength));
    if (self->base.cfg->network_show_ssid) {
      h = hash_combine_str(h, status->ssid);
    }
  }

  // Inputs of the clickable state (set by draw()).
  h = hash_combine_bool(h, self->click_tool != NULL);
  h = hash_combine_bool(h, network_widget_wifi_available(self));
  h = hash_combine_bool(h, network_widget_lan_available(self));
  return h;
}

static bool network_widget_draw(widget_t* base, image_t* img, int x_pos) {
  network_widget_t* self = (network_widget_t*)base;

  self->base.x1 = self->base.x2 = -1;
  self->base.clickable = false;

  if (self == NULL || img == NULL) {
    return false;
  }

  const network_status_t* status = &self->status;

  // Hide the widget when we know that there is no network hardware (same as bluetooth).
  if (status->presence_known && !status->lan_present && !status->wifi_present) {
    return false;
  }

  // Re-generate masks if necessary (typically done on first call).
  network_widget_refresh_masks(self, img->height);

  // Pick a text color based on connectivity status.
  const bool connected = status->lan_conn || status->wifi_conn;
  const bool no_internet = connected && (status->internet_status == INET_STAT_LIMITED ||
                                         status->internet_status == INET_STAT_PORTAL);
  const uint32_t color =
      no_internet ? self->base.cfg->network_color_no_internet : self->base.cfg->bar_color_fg;

  char net_str[128];
  net_str[0] = 0;
  mask_t* mask = NULL;
  if (status->lan_conn) {
    mask = self->masks[MASK_NETWORK_CONNECTED];
  } else if (status->wifi_conn) {
    // Show the SSID name.
    if (self->base.cfg->network_show_ssid) {
      snprintf(net_str, sizeof(net_str), "%s", status->ssid);
    }

    // Pick the WiFi mask based on the signal strength.
    switch (network_widget_strength_level(status->strength)) {
      case 0:
        mask = self->masks[MASK_WIFI_STRENGTH_0];
        break;
      case 1:
        mask = self->masks[MASK_WIFI_STRENGTH_1];
        break;
      case 2:
        mask = self->masks[MASK_WIFI_STRENGTH_2];
        break;
      default:
        mask = self->masks[MASK_WIFI_STRENGTH_3];
        break;
    }
  } else if (status->wifi_present) {
    // WiFi is present but not connected: greyed out if the radio is off, otherwise a slash.
    mask = status->wifi_enabled ? self->masks[MASK_WIFI_DISCONNECTED] : self->masks[MASK_WIFI_OFF];
  } else {
    // LAN is present but disconnected, or we do not know the hardware state.
    mask = self->masks[MASK_NETWORK_DISCONNECTED];
  }

  // Update the visual rightmost position of the widget.
  self->base.x2 = x_pos;

  // Draw the text right-aligned at the provided x position.
  if (net_str[0] != 0) {
    int y_pos = widget_text_base_y_pos((widget_t*)self, img);
    int left;
    text_renderer_draw_string(
        self->base.txt, img, net_str, x_pos, y_pos, color, TEXT_ANCHOR_RIGHT, &left, NULL);

    x_pos = left - ((MASK_SPACING_PERC * img->height + 50) / 100);
  }

  // Draw the maks to the left of the text.
  if (mask != NULL) {
    x_pos -= mask->width;
    int y_pos = (img->height - mask->height) / 2;
    gfx_draw_mask(img, x_pos, y_pos, mask, color);
  }

  // Update the visual leftmost position of the widget.
  self->base.x1 = x_pos;

  self->base.clickable = (self->click_tool != NULL) || network_widget_wifi_available(self) ||
                         network_widget_lan_available(self);

  return true;
}

static void network_widget_reconfigure(widget_t* base) {
  network_widget_t* self = (network_widget_t*)base;
  if (self == NULL) {
    return;
  }

  // Re-resolve the configured network tool and invalidate the cached menu.
  free(self->click_tool);
  self->click_tool = resolve_click_tool(self->base.cfg);
  menu_items_destroy(self->menu_items);
  self->menu_items = NULL;
}

static const menu_items_t* network_widget_get_menu_items(widget_t* base) {
  network_widget_t* self = (network_widget_t*)base;
  if (self == NULL) {
    return NULL;
  }

  bool have_settings = (self->click_tool != NULL);
  bool have_wifi = network_widget_wifi_available(self);
  bool have_lan = network_widget_lan_available(self);
  if (!have_settings && !have_wifi && !have_lan) {
    return NULL;
  }

  // Refresh the WiFi network list. This is only called while a menu is open, so we throttle the
  // (more expensive) NetworkManager queries to when the list is actually visible.
  if (have_wifi) {
    if (throttle_ready(&self->wifi_list, time_now_ms())) {
      network_widget_refresh_wifi(self);
    }
  } else {
    self->num_wifi_networks = 0;
  }

  // (Re)build the menu items on each call so that the WiFi symbol reflects the current state.
  if (self->menu_items == NULL) {
    self->menu_items = menu_items_create(5 + MAX_WIFI_NETWORKS);
  } else {
    menu_items_clear(self->menu_items);
  }

  bool any = false;

  if (have_lan) {
    menu_items_append(self->menu_items,
                      _("Wired"),
                      network_widget_action_toggle_lan,
                      NULL,
                      self->status.lan_enabled ? MENU_SYMBOL_ON : MENU_SYMBOL_OFF);
    menu_items_set_behavior(
        self->menu_items, self->menu_items->size - 1, MENU_ITEM_BEHAVIOR_STAY_OPEN);
    any = true;
  }

  if (have_wifi) {
    menu_items_append(self->menu_items,
                      _("WiFi"),
                      network_widget_action_toggle_wifi,
                      NULL,
                      self->status.wifi_enabled ? MENU_SYMBOL_ON : MENU_SYMBOL_OFF);
    menu_items_set_behavior(
        self->menu_items, self->menu_items->size - 1, MENU_ITEM_BEHAVIOR_STAY_OPEN);
    any = true;
  }

  if (self->num_wifi_networks > 0) {
    if (any) {
      menu_items_append(self->menu_items, "-", NULL, NULL, MENU_SYMBOL_NONE);
    }
    for (int i = 0; i < self->num_wifi_networks; ++i) {
      // Mirror the network into a stable slot: the caption and the activation data must always
      // refer to the same network, even across menu refreshes.
      self->menu_entries[i] = self->wifi_networks[i];
      bool enabled = (self->menu_entries[i].conn_path[0] != 0) || self->menu_entries[i].open;
      menu_items_append(self->menu_items,
                        self->menu_entries[i].ssid,
                        enabled ? network_widget_action_connect_network : NULL,
                        &self->menu_entries[i],
                        self->menu_entries[i].connected ? MENU_SYMBOL_CHECK : MENU_SYMBOL_BLANK);
      menu_items_set_enabled(self->menu_items, self->menu_items->size - 1, enabled);
      menu_items_set_behavior(
          self->menu_items, self->menu_items->size - 1, MENU_ITEM_BEHAVIOR_STAY_OPEN);
    }
    any = true;
  }

  if (have_settings) {
    if (any) {
      menu_items_append(self->menu_items, "-", NULL, NULL, MENU_SYMBOL_NONE);
    }
    menu_items_append(self->menu_items,
                      _("Network Settings..."),
                      network_widget_action_open_settings,
                      NULL,
                      MENU_SYMBOL_NONE);
  }

  return self->menu_items;
}

//-------------------------------------------------------------------------------------------------
// Public API.
//-------------------------------------------------------------------------------------------------

widget_t* network_widget_create(const config_t* cfg,
                                text_renderer_t* txt,
                                enum widget_cluster_t cluster) {
  network_widget_t* self = (network_widget_t*)malloc(sizeof(network_widget_t));
  if (self == NULL) {
    return NULL;
  }
  *self = (network_widget_t){.base = (widget_t){
                                 .destroy = network_widget_destroy,
                                 .update = network_widget_update,
                                 .draw = network_widget_draw,
                                 .visual_hash = network_widget_visual_hash,
                                 .get_menu_items = network_widget_get_menu_items,
                                 .reconfigure = network_widget_reconfigure,
                                 .cfg = cfg,
                                 .txt = txt,
                                 .cluster = cluster,
                             }};

  self->created_ms = time_now_ms();
  throttle_init(&self->poll, POLL_WARMUP_INTERVAL_MS);
  throttle_init(&self->internet_poll, INTERNET_POLL_INTERVAL_MS);
  throttle_init(&self->wifi_scan, WIFI_SCAN_INTERVAL_MS);
  throttle_init(&self->wifi_list, WIFI_LIST_REFRESH_INTERVAL_MS);

  self->click_tool = resolve_click_tool(cfg);

#ifdef HAS_DBUS
  self->conn = connect_system_bus();
#endif

  LOG_INFO("network widget created");

  return (widget_t*)self;
}
