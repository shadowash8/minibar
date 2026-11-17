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

#include "dbus_source.h"

#include <stdlib.h>

#include <base/fd_watch.h>
#include <base/time_utils.h>
#include <base/wake.h>

#define LOG_MODULE "dbus_source"
#define LOG_ENABLE_DBG 0
#include <base/log.h>

// Time between checks of the connection while a call is pending. libdbus only notices that a call
// has timed out when the connection is serviced.
#define PENDING_CHECK_MS 250

// A method call that is waiting for its reply.
typedef struct {
  dbus_source_t* source;
  DBusPendingCallNotifyFunction notify;
  void* user_data;
  DBusFreeFunction free_user_data;
} call_t;

static void on_call_done(DBusPendingCall* pending, void* data) {
  call_t* call = (call_t*)data;
  if (call->source->num_pending > 0) {
    --call->source->num_pending;
  }
  call->notify(pending, call->user_data);
}

static void free_call(void* data) {
  call_t* call = (call_t*)data;
  if (call->free_user_data != NULL) {
    call->free_user_data(call->user_data);
  }
  free(call);
}

static void close_connection(dbus_source_t* self) {
  if (self->watch_fd >= 0) {
    fd_watch_remove(self->watch_fd);
    self->watch_fd = -1;
  }
  DBusConnection* conn = self->conn;
  if (conn == NULL) {
    return;
  }

  // The pending calls may complete (as failed) when the connection is closed. Their reply handlers
  // see that the source is disconnected.
  self->conn = NULL;
  dbus_connection_close(conn);
  dbus_connection_unref(conn);
  self->num_pending = 0;

  if (self->desc->on_disconnected != NULL) {
    self->desc->on_disconnected(self->user_data);
  }
}

// Receive and handle incoming messages without blocking.
static void service(dbus_source_t* self, uint64_t now_ms) {
  if (self->conn == NULL) {
    return;
  }
  if (!dbus_connection_read_write(self->conn, 0)) {
    LOG_WARN("disconnected from the system bus");
    close_connection(self);
    throttle_restart(&self->retry, now_ms);
    return;
  }
  dbus_source_dispatch(self);
}

// Called by the main loop when the connection is readable.
static void on_readable(void* user_data) {
  service((dbus_source_t*)user_data, time_now_ms());
}

static void open_connection(dbus_source_t* self) {
  // Use a private connection, so that other users of the shared system bus connection (which use
  // blocking calls) never dispatch the messages that are meant for us.
  DBusError err;
  dbus_error_init(&err);
  DBusConnection* conn = dbus_bus_get_private(DBUS_BUS_SYSTEM, &err);
  if (conn == NULL) {
    LOG_DBG("failed to connect to the system bus: %s", err.message);
    dbus_error_free(&err);
    return;
  }
  dbus_connection_set_exit_on_disconnect(conn, FALSE);

  // Note: The message filter is removed when the connection is finalized.
  if (!dbus_connection_add_filter(conn, self->desc->filter, self->user_data, NULL)) {
    dbus_connection_close(conn);
    dbus_connection_unref(conn);
    return;
  }
  for (int i = 0; i < self->desc->num_match_rules; ++i) {
    // No error is requested, so that the call does not block.
    dbus_bus_add_match(conn, self->desc->match_rules[i], NULL);
  }
  dbus_connection_flush(conn);

  // Let the main loop call us when there are incoming messages.
  int fd = -1;
  if (dbus_connection_get_unix_fd(conn, &fd) && fd >= 0) {
    fd_watch_add(fd, on_readable, self);
    self->watch_fd = fd;
  }
  self->conn = conn;

  if (self->desc->on_connected != NULL) {
    self->desc->on_connected(self->user_data);
  }
}

void dbus_source_init(dbus_source_t* self, const dbus_source_desc_t* desc, void* user_data) {
  *self = (dbus_source_t){
      .desc = desc,
      .user_data = user_data,
      .watch_fd = -1,
  };
  throttle_init(&self->retry, desc->retry_interval_ms);
}

void dbus_source_close(dbus_source_t* self) {
  close_connection(self);
}

void dbus_source_update(dbus_source_t* self, uint64_t now_ms) {
  if (self->conn == NULL) {
    if (throttle_ready(&self->retry, now_ms)) {
      open_connection(self);
    }
    if (self->conn == NULL) {
      wake_at(self->retry.next_ms);
    }
  } else if (self->num_pending > 0) {
    service(self, now_ms);
    wake_at(now_ms + PENDING_CHECK_MS);
  }
}

void dbus_source_dispatch(dbus_source_t* self) {
  while (self->conn != NULL && dbus_connection_dispatch(self->conn) == DBUS_DISPATCH_DATA_REMAINS) {
  }
}

bool dbus_source_call(dbus_source_t* self,
                      DBusMessage* msg,
                      int timeout_ms,
                      DBusPendingCallNotifyFunction notify,
                      void* user_data,
                      DBusFreeFunction free_user_data) {
  call_t* call = self->conn != NULL ? (call_t*)malloc(sizeof(call_t)) : NULL;
  if (call == NULL) {
    dbus_message_unref(msg);
    if (free_user_data != NULL) {
      free_user_data(user_data);
    }
    return false;
  }
  *call = (call_t){
      .source = self,
      .notify = notify,
      .user_data = user_data,
      .free_user_data = free_user_data,
  };

  bool ok = false;
  DBusPendingCall* pending = NULL;
  if (dbus_connection_send_with_reply(self->conn, msg, &pending, timeout_ms) && pending != NULL) {
    ok = dbus_pending_call_set_notify(pending, on_call_done, call, free_call) != FALSE;
    // The connection keeps the pending call alive until it has completed.
    dbus_pending_call_unref(pending);
  }
  dbus_message_unref(msg);
  if (!ok) {
    free_call(call);
    return false;
  }

  ++self->num_pending;
  // Send the call right away (the connection is only serviced when there is something to read).
  dbus_connection_flush(self->conn);
  return true;
}
