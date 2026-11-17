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
#include "dbus_source.h"
#endif

#ifdef __linux__
#define HAS_RTNETLINK
#endif

struct network_s {
  int ref_count;

#ifdef HAS_DBUS
  dbus_source_t bus;         // The system bus connection (for NetworkManager).
  bool nm_tracked;           // The status comes from NetworkManager (which signals changes).
  bool nm_dirty;             // NetworkManager has signalled a change since the last refresh.
  char active_ap_path[256];  // Object path of the active access point ("" if none).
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
  char wifi_dev_path[256];
  char lan_dev_path[256];   // Object path of the wired (Ethernet) device.
  char lan_conn_path[256];  // Last active connection path on the wired device.
};

#ifdef HAS_DBUS

// NetworkManager backend (network_nm.c).

// Set up the system bus connection (self->bus), which subscribes to the signals of NetworkManager.
// It is connected by network_nm_update().
void network_nm_init(network_t* self);

void network_nm_close(network_t* self);

// Connect to the system bus when needed, and handle the signals that have been received (sets
// nm_dirty if the status has changed).
void network_nm_update(network_t* self, uint64_t now_ms);

// Handle the signals that have been received (sets nm_dirty if the status has changed). Signals
// may be received while waiting for the reply of a blocking call, so this must be called after
// such calls (it is cheap when there is nothing to handle).
void network_nm_dispatch(network_t* self);

// Check if a PropertiesChanged signal is about a property that the network status depends on.
//  path           - The object that the signal is from.
//  iface          - The interface that the changed properties belong to.
//  active_ap_path - The access point that we are connected to ("" if none).
bool network_nm_is_status_change(const char* path, const char* iface, const char* active_ap_path);

// Query the network status. Returns false if NetworkManager could not be queried.
bool network_nm_get_status(network_t* self, network_status_t* status);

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
