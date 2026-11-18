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

#define LOG_MODULE "power_widget"
#define LOG_ENABLE_DBG 0
#include <base/log.h>

typedef struct {
  widget_t base;
  mask_t* mask;
  char* lock_tool;
  menu_items_t* menu_items;
  logind_t* logind;
} power_widget_t;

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
  return sys_find_tool(cfg->power_lock_tool, candidates);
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

  // Fallback: ask logind to terminate the session.
  if (logind_terminate_session(self->logind)) {
    return;
  }

  LOG_ERR("logout: all methods failed");
}

static void power_widget_do_logout(power_widget_t* self) {
  power_widget_logout(self);
}

#ifdef HAS_DBUS
static void power_widget_action_suspend(widget_t* base, void* user_data) {
  (void)user_data;
  power_widget_t* self = (power_widget_t*)base;
  if (self != NULL) {
    logind_suspend(self->logind);
  }
}

static void power_widget_do_restart(power_widget_t* self) {
  logind_reboot(self->logind);
}

static void power_widget_do_poweroff(power_widget_t* self) {
  logind_power_off(self->logind);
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
#endif

static void logout_dialog_cb(void* user_data, enum dialog_response_t response) {
  if (response != DIALOG_RESPONSE_OK) {
    return;
  }
  widget_t* base = (widget_t*)user_data;
  power_widget_do_logout((power_widget_t*)base);
}

#ifdef HAS_DBUS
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
#endif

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
    self->mask = NULL;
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
  logind_destroy(self->logind);

  free(self);

  LOG_INFO("power widget destroyed");
}

static void power_widget_update(widget_t* base, uint64_t now_ms) {
  // The logind service handles its own connection, retries and replies.
  power_widget_t* self = (power_widget_t*)base;
  if (self != NULL) {
    logind_update(self->logind, now_ms);
  }
}

static uint64_t power_widget_visual_hash(widget_t* base) {
  // The power widget has no state that affects how it is drawn.
  (void)base;
  return 0;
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
#ifdef HAS_DBUS
  menu_items_append(
      self->menu_items, _("Suspend"), power_widget_action_suspend, NULL, MENU_SYMBOL_NONE);
  menu_items_append(
      self->menu_items, _("Restart..."), power_widget_action_restart, NULL, MENU_SYMBOL_NONE);
  menu_items_append(
      self->menu_items, _("Power Off..."), power_widget_action_poweroff, NULL, MENU_SYMBOL_NONE);
  menu_items_append(self->menu_items, "-", NULL, NULL, MENU_SYMBOL_NONE);
#endif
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
              .visual_hash = power_widget_visual_hash,
              .get_menu_items = power_widget_get_menu_items,
              .cfg = cfg,
              .txt = txt,
              .cluster = cluster,
          },
  };

  self->logind = logind_create();

  LOG_INFO("power widget created");

  return (widget_t*)self;
}
