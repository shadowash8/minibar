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

#ifndef MINIBAR_NETWORK_INTERNAL_H_
#define MINIBAR_NETWORK_INTERNAL_H_

#include <system/network.h>

#include <stdbool.h>
#include <stdint.h>

#include <base/throttle.h>

#ifdef HAS_DBUS
#include <system/dbus_source.h>

#define NM_PATH_SIZE 256
#define NM_MAX_DEVICES 16
#define NM_WIFI_MAX_APS 64
#define NM_WIFI_MAX_CONNECTIONS 32

// The kind of the active connection of a NetworkManager device.
typedef enum {
  NM_CONNECTION_NONE,      // The device has no active connection.
  NM_CONNECTION_MANAGED,   // The connection was activated by NetworkManager (or not known yet).
  NM_CONNECTION_EXTERNAL,  // NetworkManager only mirrors an interface that someone else has
                           // configured (e.g. a link-local address that the kernel has assigned).
} nm_connection_kind_t;

// A NetworkManager device. The path and the type are immutable. The other fields mirror the
// properties of the device, and are refreshed by every status query.
typedef struct {
  char path[NM_PATH_SIZE];
  uint32_t type;        // NM_DEVICE_TYPE_*, or 0 if not known yet.
  uint32_t state;       // NM_DEVICE_STATE_*, or 0 if not known.
  bool autoconnect;     // The device may connect by itself (false when turned off by the user).
  bool ip4_configured;  // The device has an IPv4 configuration.
  nm_connection_kind_t connection;     // The kind of the active connection.
  char connection_path[NM_PATH_SIZE];  // The active connection ("" if none).
  char profile_path[NM_PATH_SIZE];     // The latest connection profile of ours ("" if none).
  network_link_t link;  // The state of the link (of the latest completed status query).
} nm_device_t;

// The context of one reply in a pipelined query.
typedef struct {
  network_t* self;
  int index;
} nm_call_t;

// The SSID of a NetworkManager connection profile. Profiles are immutable until NetworkManager
// signals a change, so they are cached between WiFi list refreshes.
typedef struct {
  char path[NM_PATH_SIZE];
  char ssid[NETWORK_SSID_SIZE];
  bool valid;
} nm_connection_cache_t;

typedef enum {
  NM_STATUS_OBJECT_PROPERTIES,
  NM_STATUS_DEVICE_PROPERTIES,
  NM_STATUS_WIRELESS_PROPERTIES,
  NM_STATUS_AP_PROPERTIES,
  NM_STATUS_ACTIVE_CONNECTION_PROPERTIES,
} nm_status_step_t;

typedef enum {
  NM_CONTROL_NONE,
  NM_CONTROL_WIFI,
  NM_CONTROL_LAN,
} nm_control_target_t;

// A user-requested power state that is shown immediately, but kept until NetworkManager confirms
// it. This hides stale replies from status queries that were started before the request.
typedef struct {
  bool pending;
  nm_control_target_t target;
  bool value;
  uint64_t generation;
  uint64_t deadline_ms;
} nm_control_t;

// State of an in-flight, asynchronous status query. The result is written to self->raw_status only
// when the whole query has completed.
typedef struct {
  bool pending;
  nm_status_step_t step;
  int device_pending;  // The number of per-device queries that are still in flight.
  nm_call_t device_calls[NM_MAX_DEVICES];
  network_status_t status;
  uint64_t control_generation;  // Only this generation can confirm a pending control request.
  bool wireless_enabled;
  char wifi_dev_path[NM_PATH_SIZE];
  char ap_path[NM_PATH_SIZE];
} nm_status_query_t;

typedef enum {
  NM_WIFI_SCAN,
  NM_WIFI_ACCESS_POINTS,
  NM_WIFI_AP_PROPERTIES,
  NM_WIFI_CONNECTIONS,
  NM_WIFI_CONNECTION_SETTINGS,
} nm_wifi_step_t;

// State of an in-flight, asynchronous WiFi list query.
typedef struct {
  bool pending;
  bool again;  // A new request arrived while a query was in flight.
  nm_wifi_step_t step;
  char active_ap_path[NM_PATH_SIZE];
  char ap_paths[NM_WIFI_MAX_APS][NM_PATH_SIZE];
  network_wifi_t aps[NM_WIFI_MAX_APS];
  int num_aps;     // Number of AP paths in ap_paths.
  int ap_pending;  // The number of AP queries that are still in flight.
  nm_call_t ap_calls[NM_WIFI_MAX_APS];
  int num_collected;  // Number of unique networks in aps.
  char conn_paths[NM_WIFI_MAX_CONNECTIONS][NM_PATH_SIZE];
  int num_conns;
  int conn_pending;  // The number of connection settings queries that are still in flight.
  bool issuing_connections;
  nm_call_t conn_calls[NM_WIFI_MAX_CONNECTIONS];
} nm_wifi_query_t;
#endif

#ifdef __linux__
#define HAS_RTNETLINK
#endif

struct network_s {
  int ref_count;

#ifdef HAS_DBUS
  dbus_source_t bus;  // The system bus connection (for NetworkManager).
  bool nm_tracked;    // The status comes from NetworkManager (which signals changes).
  bool nm_dirty;      // NetworkManager has signalled a change since the last refresh.
  char active_ap_path[NM_PATH_SIZE];  // Object path of the active access point ("" if none).

  nm_device_t nm_devices[NM_MAX_DEVICES];  // Cached device paths and types.
  int nm_num_devices;
  nm_connection_cache_t nm_connections[NM_WIFI_MAX_CONNECTIONS];  // Cached profile SSIDs.

  nm_status_query_t nm_status;
  nm_control_t nm_control;
  nm_wifi_query_t nm_wifi;
#endif

  bool check_running;               // An internet connectivity check is running.
  network_internet_t check_result;  // The result of the latest internet connectivity check.

#ifdef HAS_RTNETLINK
  int rtnl_fd;      // The watched netlink socket for link and address notifications (or -1).
  bool rtnl_dirty;  // The kernel has reported a change since the last refresh.
#endif

  throttle_t event_refresh;  // Throttles the status refreshes that are triggered by events.
  uint64_t next_refresh_ms;  // Time of the next periodic status refresh.
  throttle_t internet_poll;

  network_status_t raw_status;  // The status as reported by the system.
  network_status_t status;      // The status that is reported (with our own internet check).

  network_wifi_t wifi_networks[NETWORK_MAX_WIFI_NETWORKS];
  int num_wifi_networks;
  throttle_t wifi_scan;
  char wifi_dev_path[256];  // Object path of the WiFi device ("" if none).
};

#ifdef HAS_DBUS

// NetworkManager backend (network_nm.c).

// Set up the system bus connection (self->bus), which subscribes to the signals of NetworkManager.
// It is connected by network_nm_update().
void network_nm_init(network_t* self);

void network_nm_close(network_t* self);

// Connect to the system bus when needed, and handle the signals that have been received (sets
// nm_dirty if the status has changed). Also expires pending control requests.
void network_nm_update(network_t* self, uint64_t now_ms);

// Apply the value of a pending control request to a status that is about to be reported. This keeps
// the user-visible state stable until NetworkManager has confirmed the change.
void network_nm_apply_control(const network_t* self, network_status_t* status);

// Get the state of the link of a wired device from the properties of the device. Whether the user
// has turned the link off is told by the autoconnect property: NetworkManager clears it when the
// device is disconnected on request, and it stays cleared when the cable is unplugged or plugged
// in.
//  state          - The state of the device (NM_DEVICE_STATE_*).
//  autoconnect    - The device may connect by itself.
//  connection     - The kind of the active connection of the device.
//  ip4_configured - The device has an IPv4 configuration.
network_link_t network_nm_lan_link(uint32_t state,
                                   bool autoconnect,
                                   nm_connection_kind_t connection,
                                   bool ip4_configured);

// Check if a PropertiesChanged signal is about a property that the network status depends on.
//  path           - The object that the signal is from.
//  iface          - The interface that the changed properties belong to.
//  active_ap_path - The access point that we are connected to ("" if none).
bool network_nm_is_status_change(const char* path, const char* iface, const char* active_ap_path);

// Start an asynchronous status query. The result is written into self->raw_status when the query
// completes. If NetworkManager is unavailable, fall back to the kernel backend right away.
void network_nm_request_status(network_t* self);

void network_nm_refresh_wifi_networks(network_t* self);
void network_nm_set_wifi_enabled(network_t* self, bool enabled);
void network_nm_set_lan_enabled(network_t* self, bool enabled);
void network_nm_connect_wifi(network_t* self, const network_wifi_t* network);

#endif  // HAS_DBUS

#ifdef HAS_RTNETLINK

// Kernel backend (network_rtnetlink.c).

// Query the network status. Returns false on failure.
bool network_rtnetlink_get_status(network_status_t* status);

// Start listening for link and address changes (self->rtnl_fd is -1 on failure). The socket is
// registered as an event source of the main loop, and rtnl_dirty is set when there is a change.
void network_rtnetlink_listen(network_t* self);

void network_rtnetlink_unlisten(network_t* self);

#endif  // HAS_RTNETLINK

#endif  // MINIBAR_NETWORK_INTERNAL_H_
