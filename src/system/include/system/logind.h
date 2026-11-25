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

#ifndef MINIBAR_LOGIND_H_
#define MINIBAR_LOGIND_H_

#include <stdbool.h>
#include <stdint.h>

typedef struct logind_s logind_t;

/// @brief Create a logind controller.
///
/// All controllers share a single backend connection, so it is cheap to create several of them.
/// The requests are issued asynchronously and never block the main thread. Without D-Bus support,
/// the requests are made with command-line tools instead: the power actions with systemctl
/// (systemd) or loginctl (elogind), and the session termination with loginctl.
///
/// @returns a logind controller instance, or NULL on allocation failure.
logind_t* logind_create(void);

/// @brief Destroy a logind controller.
/// @param self The logind controller instance (may be NULL).
void logind_destroy(logind_t* self);

/// @brief Handle what is driven by time.
///
/// Non-blocking and cheap: call it whenever the main loop has been woken up. It handles the
/// connection and the replies to pending requests.
/// @param self The logind controller instance.
/// @param now_ms The current monotonic time in milliseconds (see time_now_ms()).
void logind_update(logind_t* self, uint64_t now_ms);

/// @brief Suspend the system.
/// @param self The logind controller instance.
void logind_suspend(logind_t* self);

/// @brief Reboot the system.
/// @param self The logind controller instance.
void logind_reboot(logind_t* self);

/// @brief Power off the system.
/// @param self The logind controller instance.
void logind_power_off(logind_t* self);

/// @brief Terminate the current login session.
///
/// The session is resolved and terminated asynchronously. Only one request is active at a time.
/// @param self The logind controller instance.
/// @returns true if the request was started.
bool logind_terminate_session(logind_t* self);

/// @brief Check if the system can be suspended, rebooted and powered off.
///
/// This is always possible with D-Bus support. Without it, it requires systemctl or loginctl.
/// @param self The logind controller instance (may be NULL).
/// @returns true if logind_suspend(), logind_reboot() and logind_power_off() can be used.
bool logind_has_power_actions(const logind_t* self);

/// @brief Check if there is a connection to the system bus.
///
/// The connection is made by logind_update(). Without it no request can be issued.
/// @param self The logind controller instance (may be NULL).
/// @returns true if requests can be sent.
bool logind_is_connected(const logind_t* self);

/// @brief Set the brightness of a backlight device.
///
/// logind sets the brightness with the privileges of the session, so no write access to the
/// device is needed. The request is asynchronous: a request that logind rejects (e.g. when the
/// session is not active) is only logged.
/// @param self The logind controller instance (may be NULL).
/// @param device The name of the device (as found in /sys/class/backlight).
/// @param value The new brightness, in the range of the device (0 to its max_brightness).
/// @returns true if the request was sent.
bool logind_set_brightness(logind_t* self, const char* device, uint32_t value);

#endif  // MINIBAR_LOGIND_H_
