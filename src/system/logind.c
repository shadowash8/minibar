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

#include <system/logind.h>

#ifdef HAS_DBUS
#include <dbus/dbus.h>
#include <system/dbus_source.h>
#endif
#include <stdlib.h>

#include <base/time_utils.h>

#define LOG_MODULE "logind"
#define LOG_ENABLE_DBG 0
#include <base/log.h>

#ifdef HAS_DBUS

static const char* LOGIND_BUS_NAME = "org.freedesktop.login1";
static const char* LOGIND_OBJECT_PATH = "/org/freedesktop/login1";
static const char* LOGIND_MANAGER_IFACE = "org.freedesktop.login1.Manager";
static const char* LOGIND_SESSION_IFACE = "org.freedesktop.login1.Session";

// The session that the caller belongs to.
static const char* LOGIND_OWN_SESSION_PATH = "/org/freedesktop/login1/session/auto";

#define RETRY_INTERVAL_MS 5000  // Time between attempts to connect to the system bus.

static logind_t* s_instance;
#endif

struct logind_s {
  int ref_count;
#ifdef HAS_DBUS
  dbus_source_t bus;
  bool terminate_pending;
#endif
};

#ifdef HAS_DBUS

static bool reply_ok(DBusMessage* reply) {
  return reply != NULL && dbus_message_get_type(reply) != DBUS_MESSAGE_TYPE_ERROR;
}

static void on_terminate_reply(DBusPendingCall* pending, void* user_data) {
  logind_t* self = (logind_t*)user_data;
  DBusMessage* reply = pending != NULL ? dbus_pending_call_steal_reply(pending) : NULL;
  dbus_source_log_reply_error(reply, "logind session terminate request");
  self->terminate_pending = false;
  if (reply != NULL) {
    dbus_message_unref(reply);
  }
}

static void on_session_reply(DBusPendingCall* pending, void* user_data) {
  logind_t* self = (logind_t*)user_data;
  DBusMessage* reply = pending != NULL ? dbus_pending_call_steal_reply(pending) : NULL;

  bool started = false;
  if (self->terminate_pending && reply_ok(reply)) {
    const char* path = NULL;
    if (dbus_message_get_args(reply, NULL, DBUS_TYPE_OBJECT_PATH, &path, DBUS_TYPE_INVALID) &&
        path != NULL) {
      DBusMessage* msg =
          dbus_message_new_method_call(LOGIND_BUS_NAME, path, LOGIND_SESSION_IFACE, "Terminate");
      if (msg != NULL) {
        started = dbus_source_call(
            &self->bus, msg, DBUS_TIMEOUT_USE_DEFAULT, on_terminate_reply, self, NULL);
      }
    }
  }

  if (!started) {
    dbus_source_log_reply_error(reply, "logind session lookup");
    self->terminate_pending = false;
  }

  if (reply != NULL) {
    dbus_message_unref(reply);
  }
}

static void on_set_brightness_reply(DBusPendingCall* pending, void* user_data) {
  (void)user_data;
  if (pending == NULL) {
    return;
  }
  DBusMessage* reply = dbus_pending_call_steal_reply(pending);
  dbus_source_log_reply_error(reply, "logind brightness request");
  if (reply != NULL) {
    dbus_message_unref(reply);
  }
}

static bool request_action(logind_t* self, const char* method) {
  if (self->bus.conn == NULL) {
    dbus_source_update(&self->bus, time_now_ms());
  }
  if (self->bus.conn == NULL) {
    LOG_WARN("no D-Bus connection, cannot call %s", method);
    return false;
  }

  DBusMessage* msg = dbus_message_new_method_call(
      LOGIND_BUS_NAME, LOGIND_OBJECT_PATH, LOGIND_MANAGER_IFACE, method);
  if (msg == NULL) {
    LOG_ERR("failed to create D-Bus message for %s", method);
    return false;
  }

  DBusMessageIter args;
  dbus_message_iter_init_append(msg, &args);
  const dbus_bool_t interactive = FALSE;
  if (!dbus_message_iter_append_basic(&args, DBUS_TYPE_BOOLEAN, &interactive)) {
    LOG_ERR("failed to append args for %s", method);
    dbus_message_unref(msg);
    return false;
  }

  if (!dbus_source_send(&self->bus, msg)) {
    LOG_WARN("failed to send %s", method);
    return false;
  }
  return true;
}

static void on_disconnected(void* user_data) {
  logind_t* self = (logind_t*)user_data;
  self->terminate_pending = false;
}

static const dbus_source_desc_t BUS_DESC = {
    .bus_type = DBUS_BUS_SYSTEM,
    .on_disconnected = on_disconnected,
    .retry_interval_ms = RETRY_INTERVAL_MS,
};

#endif  // HAS_DBUS

logind_t* logind_create(void) {
#ifdef HAS_DBUS
  if (s_instance == NULL) {
    s_instance = (logind_t*)calloc(1, sizeof(logind_t));
    if (s_instance == NULL) {
      return NULL;
    }
    dbus_source_init(&s_instance->bus, &BUS_DESC, s_instance);
  }
  ++s_instance->ref_count;
  return s_instance;
#else
  return NULL;
#endif
}

void logind_destroy(logind_t* self) {
#ifdef HAS_DBUS
  if (self == NULL || --self->ref_count > 0) {
    return;
  }
  s_instance = NULL;
  dbus_source_close(&self->bus);
  free(self);
#else
  (void)self;
#endif
}

void logind_update(logind_t* self, uint64_t now_ms) {
#ifdef HAS_DBUS
  if (self != NULL) {
    dbus_source_update(&self->bus, now_ms);
  }
#else
  (void)self;
  (void)now_ms;
#endif
}

void logind_suspend(logind_t* self) {
#ifdef HAS_DBUS
  if (self != NULL) {
    (void)request_action(self, "Suspend");
  }
#else
  (void)self;
#endif
}

void logind_reboot(logind_t* self) {
#ifdef HAS_DBUS
  if (self != NULL) {
    (void)request_action(self, "Reboot");
  }
#else
  (void)self;
#endif
}

void logind_power_off(logind_t* self) {
#ifdef HAS_DBUS
  if (self != NULL) {
    (void)request_action(self, "PowerOff");
  }
#else
  (void)self;
#endif
}

bool logind_terminate_session(logind_t* self) {
#ifdef HAS_DBUS
  if (self == NULL || self->terminate_pending) {
    return false;
  }
  if (self->bus.conn == NULL) {
    dbus_source_update(&self->bus, time_now_ms());
  }
  if (self->bus.conn == NULL) {
    return false;
  }

  DBusMessage* msg = dbus_message_new_method_call(
      LOGIND_BUS_NAME, LOGIND_OBJECT_PATH, LOGIND_MANAGER_IFACE, "GetSession");
  if (msg == NULL) {
    return false;
  }

  DBusMessageIter args;
  dbus_message_iter_init_append(msg, &args);
  const char* session = "auto";
  if (!dbus_message_iter_append_basic(&args, DBUS_TYPE_STRING, (const void*)&session)) {
    dbus_message_unref(msg);
    return false;
  }

  self->terminate_pending = true;
  const bool ok =
      dbus_source_call(&self->bus, msg, DBUS_TIMEOUT_USE_DEFAULT, on_session_reply, self, NULL);
  if (!ok) {
    self->terminate_pending = false;
  }
  return ok;
#else
  (void)self;
  return false;
#endif
}

bool logind_is_connected(const logind_t* self) {
#ifdef HAS_DBUS
  return self != NULL && self->bus.conn != NULL;
#else
  (void)self;
  return false;
#endif
}

bool logind_set_brightness(logind_t* self, const char* device, uint32_t value) {
#ifdef HAS_DBUS
  if (self == NULL || self->bus.conn == NULL) {
    return false;
  }

  DBusMessage* msg = dbus_message_new_method_call(
      LOGIND_BUS_NAME, LOGIND_OWN_SESSION_PATH, LOGIND_SESSION_IFACE, "SetBrightness");
  if (msg == NULL) {
    return false;
  }

  DBusMessageIter args;
  dbus_message_iter_init_append(msg, &args);
  const char* subsystem = "backlight";
  if (!dbus_message_iter_append_basic(&args, DBUS_TYPE_STRING, (const void*)&subsystem) ||
      !dbus_message_iter_append_basic(&args, DBUS_TYPE_STRING, (const void*)&device) ||
      !dbus_message_iter_append_basic(&args, DBUS_TYPE_UINT32, &value)) {
    dbus_message_unref(msg);
    return false;
  }

  // The reply is only used for logging a rejected request.
  return dbus_source_call(
      &self->bus, msg, DBUS_TIMEOUT_USE_DEFAULT, on_set_brightness_reply, NULL, NULL);
#else
  (void)self;
  (void)device;
  (void)value;
  return false;
#endif
}
