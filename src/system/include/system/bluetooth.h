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

#ifndef MINIBAR_BLUETOOTH_H_
#define MINIBAR_BLUETOOTH_H_

#include <stdbool.h>
#include <stdint.h>

/// @brief The maximum number of devices that are reported in the bluetooth state.
#define BLUETOOTH_MAX_DEVICES 10

/// @brief A known bluetooth device (paired, or found nearby by a discovery).
typedef struct {
  char name[64];   ///< The user-facing name of the device (UTF-8).
  bool paired;     ///< True if the device is paired. Only paired devices can be connected.
  bool connected;  ///< True if the device is connected.
  bool busy;       ///< True while a connect or disconnect request is in progress.
} bluetooth_device_t;

/// @brief The state of the bluetooth adapter and its known devices.
typedef struct {
  bool present;      ///< True if there is a bluetooth adapter.
  bool powered;      ///< True if the adapter is turned on. Only valid if present.
  bool powering_on;  ///< True while bluetooth_set_powered() is turning the adapter on.
  bool discovering;  ///< True while a discovery requested by bluetooth_request_discovery() runs.
  int num_devices;   ///< Number of valid entries in devices.
  /// The known devices of the adapter: connected devices first, then paired devices, then sorted
  /// by name. Unpaired devices are only reported if they have a name.
  bluetooth_device_t devices[BLUETOOTH_MAX_DEVICES];
} bluetooth_state_t;

typedef struct bluetooth_s bluetooth_t;

/// @brief Create a bluetooth controller.
///
/// The controller tracks the first bluetooth adapter of the system and its known devices. It
/// connects to the backend asynchronously: the state becomes available through bluetooth_update()
/// / bluetooth_get_state() once the backend has reported it.
///
/// All controllers share a single backend connection, so it is cheap to create several of them.
/// If minibar was built without a bluetooth backend, the state never reports an adapter.
///
/// @returns a bluetooth controller instance, or NULL on failure.
bluetooth_t* bluetooth_create(void);

/// @brief Destroy a bluetooth controller.
/// @param self The bluetooth controller instance (may be NULL).
void bluetooth_destroy(bluetooth_t* self);

/// @brief Refresh the cached state and handle what is driven by time.
///
/// Non-blocking and cheap: call it whenever the main loop has been woken up. Backend events are
/// received by an event source that the controller registers with the main loop (see
/// base/fd_watch.h), so a state change shows up right away. This function handles timed work
/// (reconnection, the end of a discovery and requests that are never answered), and requests a
/// wake-up of the main loop for the next time that it needs to be called (see base/wake.h).
/// @param self The bluetooth controller instance.
/// @param now_ms The current monotonic time in milliseconds (see time_now_ms()).
void bluetooth_update(bluetooth_t* self, uint64_t now_ms);

/// @brief Get the most recently known bluetooth state.
///
/// Returns the cached state (see bluetooth_update()) and never talks to the backend.
/// @param self The bluetooth controller instance.
/// @returns the current state. The pointer is valid until the controller is destroyed, and the
/// contents may change in the next call to bluetooth_update().
const bluetooth_state_t* bluetooth_get_state(const bluetooth_t* self);

/// @brief Keep a discovery of nearby devices running.
///
/// Starts a discovery (if the adapter is turned on), so that nearby unpaired devices show up in
/// the state. The discovery keeps running for a short while after the last call, so call this
/// function repeatedly (e.g. once per frame) for as long as the devices are shown. A discovery is
/// stopped after a minute even if this function is still being called, and a new discovery is
/// not started until the calls have paused. Non-blocking.
/// @param self The bluetooth controller instance.
/// @param now_ms The current monotonic time in milliseconds (see time_now_ms()).
void bluetooth_request_discovery(bluetooth_t* self, uint64_t now_ms);

/// @brief Turn the bluetooth adapter on or off.
///
/// The request is issued asynchronously. The cached state changes when the backend reports the
/// new adapter state.
/// @param self The bluetooth controller instance.
/// @param powered True to turn the adapter on, false to turn it off.
void bluetooth_set_powered(bluetooth_t* self, bool powered);

/// @brief Connect or disconnect a paired device.
///
/// Requests for unpaired devices are ignored. The request is issued asynchronously. The device is
/// reported as busy until the request has finished, and the cached state changes when the backend
/// reports the new connection state.
/// @param self The bluetooth controller instance.
/// @param device_index Index of the device in the current state (see bluetooth_get_state()).
/// @param connected True to connect the device, false to disconnect it.
void bluetooth_set_connected(bluetooth_t* self, int device_index, bool connected);

#endif  // MINIBAR_BLUETOOTH_H_
