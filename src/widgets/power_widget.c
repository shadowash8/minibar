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

#include <widgets/power_widget.h>

#include <signal.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <unistd.h>

#ifdef HAS_DBUS
#include <dbus/dbus.h>
#endif

#include <base/i18n.h>
#include <config/config.h>
#include <gfx/gfx.h>
#include <gfx/icon_makers.h>
#include <gfx/image.h>
#include <gfx/mask.h>
#include <system/sys_utils.h>
#include <system/wayland_peer.h>
#include <text/text_renderer.h>
#include <ui/dialog_factory.h>
#include <ui/menu_items.h>
#include <ui/widget.h>

#define LOG_MODULE "power_widget"
#define LOG_ENABLE_DBG 0
#include <base/log.h>

typedef struct {
  widget_t base;
  mask_t* mask;
  char* lock_tool;
  menu_items_t* menu_items;
#ifdef HAS_DBUS
  DBusConnection* conn;
#endif
} power_widget_t;

//-------------------------------------------------------------------------------------------------
// Configuration.
//-------------------------------------------------------------------------------------------------

#define MASK_HEIGHT_PERC 56  // Height of masks (% of bar height).

//-------------------------------------------------------------------------------------------------
// Screen lock tool helpers.
//-------------------------------------------------------------------------------------------------

static char* resolve_lock_tool(const config_t* cfg) {
  // User-configured tool takes precedence.
  if (cfg->power_lock_tool != NULL && cfg->power_lock_tool[0] != 0) {
    return strdup(cfg->power_lock_tool);
  }

  // Fallback: try common network config tools in priority order.
  // Each entry is either a bare command or "cmd arg..." (args are passed as-is).
  static const char* fallbacks[] = {
      "swaylock",
      "waylock",
      NULL,
  };

  for (int i = 0; fallbacks[i] != NULL; i++) {
    // Extract the binary name (first token) for PATH lookup.
    const char* cmd = fallbacks[i];
    const char* space = strchr(cmd, ' ');
    size_t name_len = space ? (size_t)(space - cmd) : strlen(cmd);

    if (name_len > 0) {
      char binary[256];
      if (name_len < sizeof(binary)) {
        memcpy(binary, cmd, name_len);
        binary[name_len] = 0;
        if (sys_find_on_path(binary)) {
          return strdup(cmd);
        }
      }
    }
  }

  return NULL;
}

/// @brief Menu action: launch the network config tool.
static void power_widget_action_lock_screen(widget_t* base, void* user_data) {
  (void)user_data;
  power_widget_t* self = (power_widget_t*)base;
  if (self == NULL || self->lock_tool == NULL) {
    return;
  }

  sys_launch_program(self->lock_tool, NULL, false);
}

//-------------------------------------------------------------------------------------------------
// Menu actions.
//-------------------------------------------------------------------------------------------------

#ifdef HAS_DBUS

static DBusMessage* login1_msg(const char* method) {
  DBusMessage* msg = dbus_message_new_method_call("org.freedesktop.login1",
                                                  "/org/freedesktop/login1",
                                                  "org.freedesktop.login1.Manager",
                                                  method);
  if (msg == NULL) {
    LOG_ERR("failed to create D-Bus message for %s", method);
  }
  return msg;
}

static DBusMessage* login1_call(DBusConnection* conn, DBusMessage* msg) {
  if (msg == NULL) {
    return NULL;
  }
  DBusError err;
  dbus_error_init(&err);
  DBusMessage* reply = dbus_connection_send_with_reply_and_block(conn, msg, -1, &err);
  dbus_message_unref(msg);
  if (reply == NULL) {
    LOG_ERR("D-Bus call failed: %s", err.message);
    dbus_error_free(&err);
  }
  return reply;
}

static void dbus_login1_method_call(DBusConnection* conn, const char* method) {
  if (conn == NULL) {
    LOG_ERR("no D-Bus connection, cannot call %s", method);
    return;
  }

  DBusMessage* msg = login1_msg(method);
  if (msg == NULL) {
    return;
  }

  DBusMessageIter args;
  dbus_message_iter_init_append(msg, &args);
  int interactive = 0;
  if (!dbus_message_iter_append_basic(&args, DBUS_TYPE_BOOLEAN, &interactive)) {
    LOG_ERR("failed to append args for %s", method);
    dbus_message_unref(msg);
    return;
  }

  DBusMessage* reply = login1_call(conn, msg);
  if (reply != NULL) {
    dbus_message_unref(reply);
  }
}

/// Parse an object path reply (e.g. from GetSessionByPID). Returns a copy, or NULL.
static char* parse_object_path(DBusMessage* reply) {
  DBusMessageIter iter;
  if (!dbus_message_iter_init(reply, &iter) ||
      dbus_message_iter_get_arg_type(&iter) != DBUS_TYPE_OBJECT_PATH) {
    LOG_ERR("unexpected D-Bus reply signature: %s", dbus_message_get_signature(reply));
    return NULL;
  }
  const char* path = NULL;
  dbus_message_iter_get_basic(&iter, (void*)&path);
  return (path != NULL && path[0] != 0) ? strdup(path) : NULL;
}

/// Call a login1 manager method with a single argument that returns a session object path.
static char* dbus_session_path(DBusConnection* conn, const char* method, int arg_type, void* arg) {
  DBusMessage* msg = login1_msg(method);
  if (msg == NULL) {
    return NULL;
  }

  DBusMessageIter args;
  dbus_message_iter_init_append(msg, &args);
  if (!dbus_message_iter_append_basic(&args, arg_type, arg)) {
    LOG_ERR("failed to append args for %s", method);
    dbus_message_unref(msg);
    return NULL;
  }

  DBusMessage* reply = login1_call(conn, msg);
  if (reply == NULL) {
    return NULL;
  }
  char* path = parse_object_path(reply);
  dbus_message_unref(reply);
  return path;
}

static char* dbus_session_path_by_pid(DBusConnection* conn, pid_t pid) {
  uint32_t upid = (uint32_t)pid;
  return dbus_session_path(conn, "GetSessionByPID", DBUS_TYPE_UINT32, &upid);
}

/// Terminate the logind session that this process (or the compositor) belongs to.
static bool dbus_login1_terminate_session(DBusConnection* conn, pid_t compositor_pid) {
  if (conn == NULL) {
    LOG_ERR("no D-Bus connection, cannot terminate session");
    return false;
  }

  // Resolve the session object path.
  char* session_path = dbus_session_path_by_pid(conn, getpid());
  if (session_path == NULL && compositor_pid > 0) {
    session_path = dbus_session_path_by_pid(conn, compositor_pid);
  }
  if (session_path == NULL) {
    const char* session_id = getenv("XDG_SESSION_ID");
    if (session_id != NULL && session_id[0] != 0) {
      session_path = dbus_session_path(conn, "GetSession", DBUS_TYPE_STRING, (void*)&session_id);
    }
  }
  if (session_path == NULL) {
    LOG_ERR("unable to determine the logind session");
    return false;
  }

  DBusMessage* msg = dbus_message_new_method_call(
      "org.freedesktop.login1", session_path, "org.freedesktop.login1.Session", "Terminate");
  bool success = false;
  if (msg != NULL) {
    DBusMessage* reply = login1_call(conn, msg);
    if (reply != NULL) {
      dbus_message_unref(reply);
      LOG_INFO("logout: terminated session %s", session_path);
      success = true;
    }
  } else {
    LOG_ERR("failed to create D-Bus message for Session.Terminate");
  }

  free(session_path);
  return success;
}

#endif  // HAS_DBUS

static void power_widget_logout(power_widget_t* self) {
  // Graceful: ask the compositor to exit, which ends the session.
  pid_t compositor_pid = 0;
  if (wayland_compositor_pid(&compositor_pid)) {
    if (kill(compositor_pid, SIGTERM) == 0) {
      LOG_INFO("logout: sent SIGTERM to compositor (pid %d)", (int)compositor_pid);
      return;
    }
    LOG_WARN("failed to send SIGTERM to compositor (pid %d)", (int)compositor_pid);
  }

#ifdef HAS_DBUS
  // Fallback: ask logind to terminate the session.
  if (dbus_login1_terminate_session(self->conn, compositor_pid)) {
    return;
  }
#else
  (void)self;
#endif

  LOG_ERR("logout: all methods failed");
}

static void power_widget_action_suspend(widget_t* base, void* user_data) {
  (void)user_data;
  power_widget_t* self = (power_widget_t*)base;
  if (self == NULL) {
    return;
  }
#ifdef HAS_DBUS
  dbus_login1_method_call(self->conn, "Suspend");
#else
  (void)self;
  LOG_WARN("suspend action - not yet implemented");
#endif
}

static void power_widget_do_restart(power_widget_t* self) {
#ifdef HAS_DBUS
  dbus_login1_method_call(self->conn, "Reboot");
#else
  (void)self;
  LOG_WARN("reboot action - not yet implemented");
#endif
}

static void power_widget_do_poweroff(power_widget_t* self) {
#ifdef HAS_DBUS
  dbus_login1_method_call(self->conn, "PowerOff");
#else
  (void)self;
  LOG_WARN("shutdown action - not yet implemented");
#endif
}

static void power_widget_do_logout(power_widget_t* self) {
  power_widget_logout(self);
}

static void restart_dialog_cb(void* user_data, enum dialog_response_t response) {
  if (response != DIALOG_RESPONSE_OK) {
    return;
  }
  widget_t* base = (widget_t*)user_data;
  power_widget_do_restart((power_widget_t*)base);
}

static void poweroff_dialog_cb(void* user_data, enum dialog_response_t response) {
  if (response != DIALOG_RESPONSE_OK) {
    return;
  }
  widget_t* base = (widget_t*)user_data;
  power_widget_do_poweroff((power_widget_t*)base);
}

static void logout_dialog_cb(void* user_data, enum dialog_response_t response) {
  if (response != DIALOG_RESPONSE_OK) {
    return;
  }
  widget_t* base = (widget_t*)user_data;
  power_widget_do_logout((power_widget_t*)base);
}

static void power_widget_action_restart(widget_t* base, void* user_data) {
  (void)user_data;
  base->dialog_factory.open(
      &base->dialog_factory, DIALOG_KIND_OK_CANCEL, _("Restart system?"), restart_dialog_cb, base);
}

static void power_widget_action_poweroff(widget_t* base, void* user_data) {
  (void)user_data;
  base->dialog_factory.open(&base->dialog_factory,
                            DIALOG_KIND_OK_CANCEL,
                            _("Power off system?"),
                            poweroff_dialog_cb,
                            base);
}

static void power_widget_action_logout(widget_t* base, void* user_data) {
  (void)user_data;
  base->dialog_factory.open(
      &base->dialog_factory, DIALOG_KIND_OK_CANCEL, _("Log out?"), logout_dialog_cb, base);
}

//-------------------------------------------------------------------------------------------------
// Graphics rendering logic.
//-------------------------------------------------------------------------------------------------

static void power_widget_refresh_masks(power_widget_t* self, int img_height) {
  if (self == NULL) {
    return;
  }

  // Mask height, in pixels.
  int mask_height = (img_height * MASK_HEIGHT_PERC + 50) / 100;

  // Re-generate masks if necessary.
  if (self->mask != NULL && self->mask->height != mask_height) {
    mask_destroy(self->mask);
  }
  if (self->mask == NULL) {
    self->mask = make_power_icon(mask_height, mask_height);
  }
}

//-------------------------------------------------------------------------------------------------
// Interface implementation.
//-------------------------------------------------------------------------------------------------

static void power_widget_destroy(widget_t* base) {
  power_widget_t* self = (power_widget_t*)base;
  if (self == NULL) {
    return;
  }

  mask_destroy(self->mask);
  menu_items_destroy(self->menu_items);

#ifdef HAS_DBUS
  if (self->conn != NULL) {
    dbus_connection_unref(self->conn);
  }
#endif

  free(self);

  LOG_INFO("power widget destroyed");
}

static bool power_widget_update(widget_t* base) {
  // The power widget does not have any state and thus never needs to be updated.
  // Note: The widget will still be drawn every time the bar is redrawn.
  (void)base;
  return false;
}

static bool power_widget_draw(widget_t* base, image_t* img, int x_pos) {
  power_widget_t* self = (power_widget_t*)base;

  self->base.x1 = self->base.x2 = -1;
  self->base.clickable = false;

  if (self == NULL || img == NULL) {
    return false;
  }

  // Re-generate masks if necessary (typically done on first call).
  power_widget_refresh_masks(self, img->height);

  // Update the visual rightmost position of the widget.
  self->base.x2 = x_pos;

  // Draw the mask.
  if (self->mask != NULL) {
    x_pos -= self->mask->width;
    int y_pos = (img->height - self->mask->height) / 2;
    gfx_draw_mask(img, x_pos, y_pos, self->mask, self->base.cfg->bar_color_fg);
  }

  // Update the visual leftmost position of the widget.
  self->base.x1 = x_pos;

  // This widget is clickable.
  self->base.clickable = true;

  return true;
}

static const menu_items_t* power_widget_get_menu_items(widget_t* base) {
  power_widget_t* self = (power_widget_t*)base;
  if (self == NULL) {
    return NULL;
  }

  if (self->menu_items != NULL) {
    return self->menu_items;
  }

  // Resolve the screen lock tool.
  free(self->lock_tool);
  self->lock_tool = resolve_lock_tool(self->base.cfg);

  // Create the menu items on first call (cached for subsequent calls).
  self->menu_items = menu_items_create(7);
  if (self->lock_tool != NULL && self->lock_tool[0] != 0) {
    menu_items_append(self->menu_items,
                      _("Lock Screen"),
                      power_widget_action_lock_screen,
                      NULL,
                      MENU_SYMBOL_LOCK);
    menu_items_append(self->menu_items, "-", NULL, NULL, MENU_SYMBOL_NONE);
  }
  menu_items_append(
      self->menu_items, _("Suspend"), power_widget_action_suspend, NULL, MENU_SYMBOL_NONE);
  menu_items_append(
      self->menu_items, _("Restart..."), power_widget_action_restart, NULL, MENU_SYMBOL_NONE);
  menu_items_append(
      self->menu_items, _("Power Off..."), power_widget_action_poweroff, NULL, MENU_SYMBOL_NONE);
  menu_items_append(self->menu_items, "-", NULL, NULL, MENU_SYMBOL_NONE);
  menu_items_append(
      self->menu_items, _("Log Out..."), power_widget_action_logout, NULL, MENU_SYMBOL_NONE);

  return self->menu_items;
}

//-------------------------------------------------------------------------------------------------
// Public API.
//-------------------------------------------------------------------------------------------------

widget_t* power_widget_create(const config_t* cfg,
                              text_renderer_t* txt,
                              enum widget_cluster_t cluster) {
  power_widget_t* self = (power_widget_t*)malloc(sizeof(power_widget_t));
  if (self == NULL) {
    return NULL;
  }
  *self = (power_widget_t){
      .base =
          (widget_t){
              .destroy = power_widget_destroy,
              .update = power_widget_update,
              .draw = power_widget_draw,
              .get_menu_items = power_widget_get_menu_items,
              .cfg = cfg,
              .txt = txt,
              .cluster = cluster,
          },
  };

#ifdef HAS_DBUS
  {
    DBusError err;
    dbus_error_init(&err);
    self->conn = dbus_bus_get(DBUS_BUS_SYSTEM, &err);
    if (self->conn == NULL) {
      LOG_ERR("failed to connect to system bus: %s", err.message);
      dbus_error_free(&err);
    } else {
      LOG_INFO("connected to system bus");
    }
  }
#endif

  LOG_INFO("power widget created");

  return (widget_t*)self;
}
