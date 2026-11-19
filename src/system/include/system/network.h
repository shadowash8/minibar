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
#ifndef MINIBAR_NETWORK_H_
#define MINIBAR_NETWORK_H_

#include <stdbool.h>
#include <stdint.h>

/// @brief The size of an SSID string buffer (including the zero termination).
#define NETWORK_SSID_SIZE 33

/// @brief The maximum number of WiFi networks that are reported.
#define NETWORK_MAX_WIFI_NETWORKS 10

/// @brief The internet connectivity.
typedef enum {
  NETWORK_INTERNET_NONE,     ///< There is no connectivity.
  NETWORK_INTERNET_FULL,     ///< The internet can be reached.
  NETWORK_INTERNET_LIMITED,  ///< There is a network connection, but the internet can not be
                             ///< reached.
  NETWORK_INTERNET_PORTAL,   ///< The connection is behind a captive portal.
  NETWORK_INTERNET_UNKNOWN,  ///< The connectivity is not known.
} network_internet_t;

/// @brief The state of a kind of network link (wired or WiFi).
///
/// The states are ordered: a link is on if its state is greater than NETWORK_LINK_OFF, and with
/// several devices of the same kind the state of the link is the greatest state of the devices.
typedef enum {
  NETWORK_LINK_UNKNOWN,       ///< The state is not known (yet).
  NETWORK_LINK_ABSENT,        ///< There is no such device.
  NETWORK_LINK_OFF,           ///< The link is turned off.
  NETWORK_LINK_DISCONNECTED,  ///< The link is on, but not connected (e.g. the cable is unplugged,
                              ///< no network is in range or it is connecting).
  NETWORK_LINK_CONNECTED,     ///< The link is connected (it has an IP configuration).
} network_link_t;

/// @brief The network status.
typedef struct {
  int strength;                        ///< WiFi signal strength in percent (-1 if not known).
  network_internet_t internet_status;  ///< The internet connectivity.
  char ssid[NETWORK_SSID_SIZE];        ///< The SSID of the connected WiFi network (may be empty).
  network_link_t lan;                  ///< The state of the wired (Ethernet) link.
  network_link_t wifi;                 ///< The state of the WiFi link.
} network_status_t;

/// @brief A WiFi network that is in range.
typedef struct {
  int strength;                  ///< Signal strength in percent.
  bool connected;                ///< True if this is the network that we are connected to.
  bool open;                     ///< True if the network requires no password.
  char ssid[NETWORK_SSID_SIZE];  ///< The SSID of the network.
  char conn_path[256];  ///< Backend ID of the saved connection profile ("" if there is none).
  char ap_path[256];    ///< Backend ID of the access point.
} network_wifi_t;

typedef struct network_s network_t;

/// @brief Create a network monitor.
///
/// The monitor tracks the wired and wireless network devices of the system and the internet
/// connectivity, through NetworkManager when it is available and otherwise through the kernel.
/// Controlling the network (WiFi on/off, wired on/off and connecting to WiFi networks) requires
/// NetworkManager.
///
/// All users share a single, reference counted instance.
/// @returns the network monitor instance, or NULL on failure.
network_t* network_create(void);

/// @brief Destroy a network monitor.
/// @param self The network monitor instance (may be NULL).
void network_destroy(network_t* self);

/// @brief Refresh the cached network status.
///
/// Call it whenever the main loop has been woken up. With NetworkManager, the status is queried
/// asynchronously when NetworkManager has signalled a change (its connection is registered as an
/// event source of the main loop, see base/fd_watch.h), and now and then as a safety net. Otherwise
/// the status is polled. A wake-up of the main loop is requested for the next time that this
/// function needs to be called (see base/wake.h).
/// @param self The network monitor instance.
/// @param now_ms The current monotonic time in milliseconds (see time_now_ms()).
void network_update(network_t* self, uint64_t now_ms);

/// @brief Get the most recently known network status.
///
/// A control request is reflected immediately, and its value is kept until the backend confirms
/// the change (or the request fails).
/// @param self The network monitor instance.
/// @returns the cached status (see network_update()). The pointer is valid until the monitor is
/// destroyed.
const network_status_t* network_get_status(const network_t* self);

/// @brief Check if the WiFi radio can be controlled, and WiFi networks can be listed.
/// @param self The network monitor instance.
/// @returns true if there is a WiFi device that can be controlled.
bool network_can_control_wifi(const network_t* self);

/// @brief Check if the wired connection can be controlled.
/// @param self The network monitor instance.
/// @returns true if there is a wired device that can be controlled.
bool network_can_control_lan(const network_t* self);

/// @brief Turn the WiFi radio on or off.
/// @param self The network monitor instance.
/// @param enabled true to turn the radio on.
void network_set_wifi_enabled(network_t* self, bool enabled);

/// @brief Turn the wired connection on or off.
///
/// This applies to all wired devices. A wired link that is off stays off when its cable is
/// plugged in, and a link that is on connects by itself.
/// @param self The network monitor instance.
/// @param enabled true to turn the wired link on, false to disconnect it and keep it off.
void network_set_lan_enabled(network_t* self, bool enabled);

/// @brief Refresh the list of WiFi networks that are in range.
///
/// This talks to the backend asynchronously, so it shall only be called (now and then) while the
/// list is shown. It also requests a new scan, which is throttled internally.
/// @param self The network monitor instance.
void network_refresh_wifi_networks(network_t* self);

/// @brief Get the WiFi networks that were found by network_refresh_wifi_networks().
/// @param self The network monitor instance.
/// @param[out] count The number of networks (at most NETWORK_MAX_WIFI_NETWORKS).
/// @returns the networks: the connected network first, then by signal strength. The pointer is
/// valid until the monitor is destroyed, and the contents change when the list is refreshed.
const network_wifi_t* network_get_wifi_networks(const network_t* self, int* count);

/// @brief Check if a WiFi network can be connected to with network_connect_wifi().
/// @param network The network.
/// @returns true if the network has a saved connection profile, or requires no password.
bool network_wifi_can_connect(const network_wifi_t* network);

/// @brief Connect to a WiFi network.
///
/// A network with a saved connection profile is connected with that profile (using its stored
/// credentials). An open network is connected with a temporary connection, that is not saved.
/// @param self The network monitor instance.
/// @param network The network (see network_get_wifi_networks() and network_wifi_can_connect()).
void network_connect_wifi(network_t* self, const network_wifi_t* network);

#endif  // MINIBAR_NETWORK_H_
