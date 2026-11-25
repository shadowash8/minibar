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

#include <widgets/session_widget.h>

#include <signal.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <unistd.h>

#include <base/i18n.h>
#include <config/config.h>
#include <gfx/gfx.h>
#include <gfx/icon_makers.h>
#include <gfx/image.h>
#include <gfx/mask.h>
#include <system/logind.h>
#include <system/sys_utils.h>
#include <system/wayland_peer.h>
#include <text/text_renderer.h>
#include <ui/dialog_factory.h>
#include <ui/menu_items.h>
#include <ui/widget.h>

#define LOG_MODULE "session_widget"
#define LOG_ENABLE_DBG 0
#include <base/log.h>

typedef struct {
  widget_t base;
  mask_t* mask;
  char* lock_tool;
  menu_items_t* menu_items;
  logind_t* logind;
} session_widget_t;

//-------------------------------------------------------------------------------------------------
// Configuration.
//-------------------------------------------------------------------------------------------------

#define MASK_HEIGHT_PERC 56  // Height of masks (% of bar height).

//-------------------------------------------------------------------------------------------------
// Screen lock tool helpers.
//-------------------------------------------------------------------------------------------------

static char* resolve_lock_tool(const config_t* cfg) {
  // Common screen lock tools, in priority order.
  static const char* const candidates[] = {
      "swaylock",
      "waylock",
      NULL,
  };
  return sys_find_tool(cfg->session_lock_tool, candidates);
}

/// @brief Menu action: launch the network config tool.
static void session_widget_action_lock_screen(widget_t* base, void* user_data) {
  (void)user_data;
  session_widget_t* self = (session_widget_t*)base;
  if (self == NULL || self->lock_tool == NULL) {
    return;
  }

  sys_launch_program(self->lock_tool, NULL, false);
}

//-------------------------------------------------------------------------------------------------
// Menu actions.
//-------------------------------------------------------------------------------------------------

static void session_widget_logout(session_widget_t* self) {
  // Graceful: ask the compositor to exit, which ends the session.
  pid_t compositor_pid = 0;
  if (wayland_compositor_pid(&compositor_pid)) {
    if (kill(compositor_pid, SIGTERM) == 0) {
      LOG_INFO("logout: sent SIGTERM to compositor (pid %d)", (int)compositor_pid);
      return;
    }
    LOG_WARN("failed to send SIGTERM to compositor (pid %d)", (int)compositor_pid);
  }

  // Fallback: ask logind to terminate the session.
  if (logind_terminate_session(self->logind)) {
    return;
  }

  LOG_ERR("logout: all methods failed");
}

static void session_widget_do_logout(session_widget_t* self) {
  session_widget_logout(self);
}

static void session_widget_action_suspend(widget_t* base, void* user_data) {
  (void)user_data;
  session_widget_t* self = (session_widget_t*)base;
  if (self != NULL) {
    logind_suspend(self->logind);
  }
}

static void session_widget_do_restart(session_widget_t* self) {
  logind_reboot(self->logind);
}

static void session_widget_do_poweroff(session_widget_t* self) {
  logind_power_off(self->logind);
}

static void restart_dialog_cb(void* user_data, enum dialog_response_t response) {
  if (response != DIALOG_RESPONSE_OK) {
    return;
  }
  widget_t* base = (widget_t*)user_data;
  session_widget_do_restart((session_widget_t*)base);
}

static void poweroff_dialog_cb(void* user_data, enum dialog_response_t response) {
  if (response != DIALOG_RESPONSE_OK) {
    return;
  }
  widget_t* base = (widget_t*)user_data;
  session_widget_do_poweroff((session_widget_t*)base);
}

static void logout_dialog_cb(void* user_data, enum dialog_response_t response) {
  if (response != DIALOG_RESPONSE_OK) {
    return;
  }
  widget_t* base = (widget_t*)user_data;
  session_widget_do_logout((session_widget_t*)base);
}

static void session_widget_action_restart(widget_t* base, void* user_data) {
  (void)user_data;
  base->dialog_factory.open(
      &base->dialog_factory, DIALOG_KIND_OK_CANCEL, _("Restart system?"), restart_dialog_cb, base);
}

static void session_widget_action_poweroff(widget_t* base, void* user_data) {
  (void)user_data;
  base->dialog_factory.open(&base->dialog_factory,
                            DIALOG_KIND_OK_CANCEL,
                            _("Power off system?"),
                            poweroff_dialog_cb,
                            base);
}

static void session_widget_action_logout(widget_t* base, void* user_data) {
  (void)user_data;
  base->dialog_factory.open(
      &base->dialog_factory, DIALOG_KIND_OK_CANCEL, _("Log out?"), logout_dialog_cb, base);
}

//-------------------------------------------------------------------------------------------------
// Graphics rendering logic.
//-------------------------------------------------------------------------------------------------

static void session_widget_refresh_masks(session_widget_t* self, int img_height) {
  if (self == NULL) {
    return;
  }

  // Mask height, in pixels.
  int mask_height = (img_height * MASK_HEIGHT_PERC + 50) / 100;

  // Re-generate masks if necessary.
  if (self->mask != NULL && self->mask->height != mask_height) {
    mask_destroy(self->mask);
    self->mask = NULL;
  }
  if (self->mask == NULL) {
    self->mask = make_power_icon(mask_height, mask_height);
  }
}

//-------------------------------------------------------------------------------------------------
// Interface implementation.
//-------------------------------------------------------------------------------------------------

static void session_widget_destroy(widget_t* base) {
  session_widget_t* self = (session_widget_t*)base;
  if (self == NULL) {
    return;
  }

  mask_destroy(self->mask);
  menu_items_destroy(self->menu_items);
  logind_destroy(self->logind);

  free(self);

  LOG_INFO("session widget destroyed");
}

static void session_widget_update(widget_t* base, uint64_t now_ms) {
  // The logind service handles its own connection, retries and replies.
  session_widget_t* self = (session_widget_t*)base;
  if (self != NULL) {
    logind_update(self->logind, now_ms);
  }
}

static uint64_t session_widget_visual_hash(widget_t* base) {
  // The session widget has no state that affects how it is drawn.
  (void)base;
  return 0;
}

static bool session_widget_draw(widget_t* base, image_t* img, int x_pos) {
  session_widget_t* self = (session_widget_t*)base;

  self->base.x1 = self->base.x2 = -1;
  self->base.has_menu = false;

  if (self == NULL || img == NULL) {
    return false;
  }

  // Re-generate masks if necessary (typically done on first call).
  session_widget_refresh_masks(self, img->height);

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
  self->base.has_menu = true;

  return true;
}

static const menu_items_t* session_widget_get_menu_items(widget_t* base) {
  session_widget_t* self = (session_widget_t*)base;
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
                      session_widget_action_lock_screen,
                      NULL,
                      MENU_SYMBOL_LOCK);
    menu_items_append(self->menu_items, "-", NULL, NULL, MENU_SYMBOL_NONE);
  }
  if (logind_has_power_actions(self->logind)) {
    menu_items_append(
        self->menu_items, _("Suspend"), session_widget_action_suspend, NULL, MENU_SYMBOL_SUSPEND);
    menu_items_append(self->menu_items,
                      _("Restart..."),
                      session_widget_action_restart,
                      NULL,
                      MENU_SYMBOL_RESTART);
    menu_items_append(self->menu_items,
                      _("Power Off..."),
                      session_widget_action_poweroff,
                      NULL,
                      MENU_SYMBOL_POWER);
    menu_items_append(self->menu_items, "-", NULL, NULL, MENU_SYMBOL_NONE);
  }
  menu_items_append(
      self->menu_items, _("Log Out..."), session_widget_action_logout, NULL, MENU_SYMBOL_NONE);

  return self->menu_items;
}

//-------------------------------------------------------------------------------------------------
// Public API.
//-------------------------------------------------------------------------------------------------

widget_t* session_widget_create(const config_t* cfg,
                                text_renderer_t* txt,
                                enum widget_cluster_t cluster) {
  session_widget_t* self = (session_widget_t*)malloc(sizeof(session_widget_t));
  if (self == NULL) {
    return NULL;
  }
  *self = (session_widget_t){
      .base =
          (widget_t){
              .destroy = session_widget_destroy,
              .update = session_widget_update,
              .draw = session_widget_draw,
              .visual_hash = session_widget_visual_hash,
              .get_menu_items = session_widget_get_menu_items,
              .cfg = cfg,
              .txt = txt,
              .cluster = cluster,
          },
  };

  self->logind = logind_create();

  LOG_INFO("session widget created");

  return (widget_t*)self;
}
