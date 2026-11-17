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
#ifndef MINIBAR_DBUS_SOURCE_H_
#define MINIBAR_DBUS_SOURCE_H_

#include <stdbool.h>
#include <stdint.h>

#include <dbus/dbus.h>

#include <base/throttle.h>

// A private D-Bus system bus connection that is an event source of the main loop (see
// base/fd_watch.h), for a process-wide service that tracks a daemon through signals.
//
// The connection is opened by dbus_source_update(), and opened again (throttled) when it has been
// lost. Incoming messages are dispatched (to the message filter) as soon as they arrive. Method
// calls are sent with dbus_source_call(), and their replies are handled by the same dispatch. A
// call that is never answered times out after its timeout.
//
// The callbacks are only called from the main loop thread: from dbus_source_update(), and when the
// connection is readable.

typedef void (*dbus_source_fn_t)(void* user_data);

typedef struct {
  const char* const* match_rules;    // The signals to receive.
  int num_match_rules;               //
  DBusHandleMessageFunction filter;  // Called for every incoming message (required).
  dbus_source_fn_t on_connected;     // Called when connected (may be NULL).
  dbus_source_fn_t on_disconnected;  // Called when the connection is lost or closed (may be NULL).
  uint32_t retry_interval_ms;        // The time between connection attempts.
} dbus_source_desc_t;

typedef struct {
  const dbus_source_desc_t* desc;
  void* user_data;       // Passed to the functions of desc.
  DBusConnection* conn;  // NULL while disconnected.
  int watch_fd;          // The watched connection file descriptor (-1 if none).
  int num_pending;       // The number of method calls that are waiting for a reply.
  throttle_t retry;
} dbus_source_t;

// Initialize a source (it is not connected until dbus_source_update() is called). The description
// must outlive the source. user_data is passed to the functions of the description.
void dbus_source_init(dbus_source_t* self, const dbus_source_desc_t* desc, void* user_data);

// Close the connection (on_disconnected is called if it was open).
void dbus_source_close(dbus_source_t* self);

// Handle what is driven by time: connecting, and the timeouts of the method calls. Requests a
// wake-up of the main loop for the next time that it needs to be called (see base/wake.h).
void dbus_source_update(dbus_source_t* self, uint64_t now_ms);

// Dispatch the messages that have already been received (e.g. while waiting for the reply of a
// blocking call).
void dbus_source_dispatch(dbus_source_t* self);

// Send a method call without waiting for the reply. Takes
// ownership of msg. When the reply has arrived (or the call has failed or timed out), notify is
// called. free_user_data (may be NULL) is called for user_data when the call is done, also if it
// could not be sent. Returns false if the call could not be sent.
bool dbus_source_call(dbus_source_t* self,
                      DBusMessage* msg,
                      int timeout_ms,
                      DBusPendingCallNotifyFunction notify,
                      void* user_data,
                      DBusFreeFunction free_user_data);

#endif  // MINIBAR_DBUS_SOURCE_H_
