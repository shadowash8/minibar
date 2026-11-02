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

/// Parse session_id from a GetSessionByPID reply (expected as struct (so)).
static const char* parse_session_id(DBusMessage* reply) {
  DBusMessageIter iter;
  if (!dbus_message_iter_init(reply, &iter)) {
    return NULL;
  }
  if (dbus_message_iter_get_arg_type(&iter) == DBUS_TYPE_STRUCT) {
    DBusMessageIter sub;
    dbus_message_iter_recurse(&iter, &sub);
    if (dbus_message_iter_get_arg_type(&sub) == DBUS_TYPE_STRING) {
      const char* session_id;
      dbus_message_iter_get_basic(&sub, (void*)&session_id);
      return session_id;
    }
  }
  return NULL;
}

/// Try GetSessionByPID(pid).  Returns reply (keeps session_id alive) or NULL.
static DBusMessage* dbus_session_by_pid(DBusConnection* conn,
                                        uint32_t pid,
                                        const char** out_session_id) {
  DBusMessage* msg = login1_msg("GetSessionByPID");
  if (msg == NULL) {
    return NULL;
  }

  DBusMessageIter args;
  dbus_message_iter_init_append(msg, &args);
  if (!dbus_message_iter_append_basic(&args, DBUS_TYPE_UINT32, &pid)) {
    LOG_ERR("failed to append PID to GetSessionByPID");
    dbus_message_unref(msg);
    return NULL;
  }

  DBusMessage* reply = login1_call(conn, msg);
  if (reply == NULL) {
    return NULL;
  }

  *out_session_id = parse_session_id(reply);
  if (*out_session_id == NULL || (*out_session_id)[0] == 0) {
    dbus_message_unref(reply);
    return NULL;
  }
  return reply;
}

static void dbus_login1_logout(DBusConnection* conn) {
  if (conn == NULL) {
    LOG_ERR("no D-Bus connection, cannot log out");
    return;
  }

  // Resolve the session ID via a chain of strategies.
  const char* session_id = NULL;
  DBusMessage* session_msg = NULL;

  // Strategy 1: GetSessionByPID for this process.
  session_msg = dbus_session_by_pid(conn, (uint32_t)getpid(), &session_id);

  // Strategy 2: GetSessionByPID for the parent process (compositor).
  if (session_msg == NULL) {
    session_msg = dbus_session_by_pid(conn, (uint32_t)getppid(), &session_id);
  }

  // Strategy 3: Enumerate sessions via ListSessions and match by UID.
  if (session_msg == NULL) {
    DBusMessage* reply = login1_call(conn, login1_msg("ListSessions"));
    if (reply != NULL) {
      DBusMessageIter iter;
      if (dbus_message_iter_init(reply, &iter) &&
          dbus_message_iter_get_arg_type(&iter) == DBUS_TYPE_ARRAY) {
        DBusMessageIter array;
        dbus_message_iter_recurse(&iter, &array);
        uint32_t uid = (uint32_t)getuid();
        while (dbus_message_iter_get_arg_type(&array) == DBUS_TYPE_STRUCT) {
          DBusMessageIter sub;
          dbus_message_iter_recurse(&array, &sub);
          if (dbus_message_iter_get_arg_type(&sub) == DBUS_TYPE_STRING) {
            const char* sid;
            dbus_message_iter_get_basic(&sub, (void*)&sid);
            if (dbus_message_iter_next(&sub) &&
                dbus_message_iter_get_arg_type(&sub) == DBUS_TYPE_UINT32) {
              uint32_t u;
              dbus_message_iter_get_basic(&sub, &u);
              if (u == uid) {
                session_id = sid;
                session_msg = reply;
                break;
              }
            }
          }
          dbus_message_iter_next(&array);
        }
      }
      if (session_msg == NULL) {
        dbus_message_unref(reply);
      }
    }
  }

  if (session_msg != NULL) {
    // KillSession (leader, SIGTERM) — gentlest: signals only the compositor.
    {
      DBusMessage* msg = login1_msg("KillSession");
      if (msg != NULL) {
        DBusMessageIter args;
        dbus_message_iter_init_append(msg, &args);
        const char* who = "leader";
        int32_t sig = SIGTERM;
        if (dbus_message_iter_append_basic(&args, DBUS_TYPE_STRING, (const void*)&session_id) &&
            dbus_message_iter_append_basic(&args, DBUS_TYPE_STRING, (const void*)&who) &&
            dbus_message_iter_append_basic(&args, DBUS_TYPE_INT32, &sig)) {
          DBusMessage* reply = login1_call(conn, msg);
          if (reply != NULL) {
            dbus_message_unref(reply);
            dbus_message_unref(session_msg);
            LOG_INFO("logout: sent SIGTERM to session leader");
            return;
          }
        } else {
          dbus_message_unref(msg);
        }
      }
    }

    // Fallback: TerminateSession — logind terminates the session cgroup.
    LOG_WARN("KillSession failed; trying TerminateSession");
    {
      DBusMessage* msg = login1_msg("TerminateSession");
      if (msg != NULL) {
        DBusMessageIter args;
        dbus_message_iter_init_append(msg, &args);
        if (dbus_message_iter_append_basic(&args, DBUS_TYPE_STRING, (const void*)&session_id)) {
          DBusMessage* reply = login1_call(conn, msg);
          if (reply != NULL) {
            dbus_message_unref(reply);
            dbus_message_unref(session_msg);
            LOG_INFO("logout: session terminated via TerminateSession");
            return;
          }
        } else {
          dbus_message_unref(msg);
        }
      }
    }

    dbus_message_unref(session_msg);
  }

  // Strategy 4: KillUser as last resort (sends SIGTERM to all user processes).
  LOG_WARN("session lookup failed; falling back to KillUser");
  {
    DBusMessage* msg = login1_msg("KillUser");
    if (msg != NULL) {
      DBusMessageIter args;
      dbus_message_iter_init_append(msg, &args);
      uint32_t uid = (uint32_t)getuid();
      int32_t sig = SIGTERM;
      if (dbus_message_iter_append_basic(&args, DBUS_TYPE_UINT32, &uid) &&
          dbus_message_iter_append_basic(&args, DBUS_TYPE_INT32, &sig)) {
        DBusMessage* reply = login1_call(conn, msg);
        if (reply != NULL) {
          dbus_message_unref(reply);
          LOG_INFO("logout: sent SIGTERM via KillUser");
          return;
        }
      } else {
        dbus_message_unref(msg);
      }
    }
  }

  LOG_ERR("logout: all methods failed");
}

#endif  // HAS_DBUS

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
#ifdef HAS_DBUS
  dbus_login1_logout(self->conn);
#else
  (void)self;
  LOG_WARN("logout action - not yet implemented");
#endif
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
    gfx_draw_mask(img, x_pos, y_pos, self->mask, self->base.cfg->theme_color_fg);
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

  // Create the menu items on first call (cached for subsequent calls).
  self->menu_items = menu_items_create(5);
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
