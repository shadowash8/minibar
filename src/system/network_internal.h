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

#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <threads.h>

#include <base/throttle.h>

#ifdef __linux__
#define HAS_RTNETLINK
#endif

struct DBusConnection;

struct network_s {
  int ref_count;

#ifdef HAS_DBUS
  struct DBusConnection* conn;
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

  network_wifi_t wifi_networks[NETWORK_MAX_WIFI_NETWORKS];
  int num_wifi_networks;
  throttle_t wifi_scan;
  char wifi_dev_path[256];
  char lan_dev_path[256];   // Object path of the wired (Ethernet) device.
  char lan_conn_path[256];  // Last active connection path on the wired device.
};

#ifdef HAS_DBUS

// NetworkManager backend (network_nm.c).

// Connect to the system bus (self->conn is NULL on failure).
void network_nm_connect(network_t* self);

void network_nm_disconnect(network_t* self);

// Query the network status. Returns false if NetworkManager could not be queried.
bool network_nm_get_status(network_t* self, network_status_t* status);

void network_nm_refresh_wifi_networks(network_t* self);
void network_nm_set_wifi_enabled(network_t* self, bool enabled);
void network_nm_set_lan_enabled(network_t* self, bool enabled);
void network_nm_connect_wifi(network_t* self, const network_wifi_t* network);

#endif  // HAS_DBUS

#ifdef HAS_RTNETLINK

// Kernel backend (network_rtnetlink.c). Query the network status. Returns false on failure.
bool network_rtnetlink_get_status(network_status_t* status);

#endif  // HAS_RTNETLINK

#endif  // MINIBAR_NETWORK_INTERNAL_H_
