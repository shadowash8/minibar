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

#include <widgets/battery_widget.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include <base/color.h>
#include <base/hash_utils.h>
#include <base/i18n.h>
#include <base/wake.h>
#include <config/config.h>
#include <gfx/gfx.h>
#include <gfx/image.h>
#include <system/battery.h>
#include <system/performance_profile.h>
#include <text/text_renderer.h>
#include <ui/menu_items.h>
#include <ui/widget.h>

#define LOG_MODULE "battery_widget"
#define LOG_ENABLE_DBG 0
#include <base/log.h>

typedef struct {
  widget_t base;
  battery_t* battery;
  battery_status_t status;  // The battery status, picked up in update().
  performance_profile_t* profile;
  menu_items_t* menu_items;
  performance_profile_level_t menu_levels[PERFORMANCE_PROFILE_COUNT];  // Stable action data.
  bool charge_blink_state;
} battery_widget_t;

//-------------------------------------------------------------------------------------------------
// Configuration.
//-------------------------------------------------------------------------------------------------

#define PERCENT_LOW 20                 // Percentage below which the battery is considered low.
#define ICON_SPACING_PERC 10           // Spacing between icon and text (% of the image height).
#define ICON_HEIGHT_PERC 40            // Height of the icon (% of the image height).
#define ICON_WIDTH_PERC 200            // Width of the icon (% of the icon height).
#define CHARGE_BLINK_INTERVAL_MS 2500  // Icon blink period when charging (ms).

enum blink_kind_t {
  BLINK_NONE = 0,
  BLINK_CHARGING,
  BLINK_LOW,
};

//-------------------------------------------------------------------------------------------------
// Helpers.
//-------------------------------------------------------------------------------------------------

static void draw_battery_icon(battery_widget_t* self, image_t* img, color_t color, int* right) {
  // Calculate battery icon size based on the image height.
  // (The +50 before division is for rounding)
  int body_height = (img->height * ICON_HEIGHT_PERC + 50) / 100;
  int full_width = (body_height * ICON_WIDTH_PERC + 50) / 100;
  int top_height = (body_height * 50 + 50) / 100;
  int top_width = (top_height * 50 + 50) / 100;
  int body_width = full_width - top_width;

  // Determine the blink kind.
  enum blink_kind_t blink_kind = BLINK_NONE;
  if (self->status.charging) {
    blink_kind = BLINK_CHARGING;
  } else if (self->status.percent < PERCENT_LOW) {
    blink_kind = BLINK_LOW;
  }

  // Body.
  int body_x1 = *right - full_width;
  int body_y1 = (img->height - body_height + 1) / 2;
  gfx_draw_rect(img, body_x1, body_y1, body_width, body_height, color);

  // The top.
  int top_x1 = body_x1 + body_width;
  int top_y1 = (img->height - top_height + 1) / 2;
  gfx_draw_rect(img, top_x1, top_y1, top_width, top_height, color);

  // The charge (fill).
  int charge_x1 = body_x1 + 2;
  int charge_y1 = body_y1 + 2;
  int charge_width = ((body_width - 4) * self->status.percent + 50) / 100;
  int charge_height = body_height - 4;
  gfx_blend_rect(img, charge_x1, charge_y1, charge_width, charge_height, color);

  // Draw a blink charging.
  if (self->charge_blink_state) {
    color_t col_bg =
        color_mean(self->base.cfg->bar_color_bg_top, self->base.cfg->bar_color_bg_bottom);
    color_t col_blink = color_mean(col_bg, color);
    int blink_x1 = (blink_kind == BLINK_LOW) ? charge_x1 : charge_x1 + charge_width;
    int blink_y1 = charge_y1;
    int blink_width = (blink_kind == BLINK_LOW) ? charge_width : (body_width - 4) - charge_width;
    int blink_height = charge_height;
    gfx_blend_rect(img, blink_x1, blink_y1, blink_width, blink_height, col_blink);
  }

  // Update the right value.
  *right = body_x1;
}

//-------------------------------------------------------------------------------------------------
// Menu helpers.
//-------------------------------------------------------------------------------------------------

static const char* performance_profile_caption(performance_profile_level_t level) {
  switch (level) {
    case PERFORMANCE_PROFILE_PERFORMANCE:
      return _("Performance");
    case PERFORMANCE_PROFILE_BALANCED:
      return _("Balanced");
    case PERFORMANCE_PROFILE_POWER_SAVER:
      return _("Power Saver");
    default:
      return NULL;
  }
}

static bool battery_widget_has_profile_menu(const battery_widget_t* self) {
  const performance_profile_state_t* state = performance_profile_get_state(self->profile);
  if (!state->available) {
    return false;
  }
  for (int level = PERFORMANCE_PROFILE_PERFORMANCE; level < PERFORMANCE_PROFILE_COUNT; ++level) {
    if (state->supported[level]) {
      return true;
    }
  }
  return false;
}

//-------------------------------------------------------------------------------------------------
// Menu actions.
//-------------------------------------------------------------------------------------------------

static void battery_widget_action_set_profile(widget_t* base, void* user_data) {
  battery_widget_t* self = (battery_widget_t*)base;
  const performance_profile_level_t* level = (const performance_profile_level_t*)user_data;
  performance_profile_set_active(self->profile, *level);
}

//-------------------------------------------------------------------------------------------------
// Interface implementation.
//-------------------------------------------------------------------------------------------------

static void battery_widget_destroy(widget_t* base) {
  battery_widget_t* self = (battery_widget_t*)base;
  if (self == NULL) {
    return;
  }

  battery_destroy(self->battery);
  performance_profile_destroy(self->profile);
  menu_items_destroy(self->menu_items);
  free(self);

  LOG_INFO("battery widget destroyed");
}

static void battery_widget_update(widget_t* base, uint64_t now_ms) {
  battery_widget_t* self = (battery_widget_t*)base;
  if (self == NULL) {
    return;
  }

  battery_update(self->battery, now_ms);
  self->status = *battery_get_status(self->battery);

  performance_profile_update(self->profile, now_ms);

  // Blink the icon while charging (until full) or when the battery is low.
  const bool should_blink =
      self->status.present && ((self->status.charging && (self->status.percent < 100)) ||
                               (self->status.percent < PERCENT_LOW));
  const uint64_t blink_phase = now_ms / (CHARGE_BLINK_INTERVAL_MS / 2);
  self->charge_blink_state = should_blink && ((blink_phase & 1U) != 0U);
  if (should_blink) {
    // Come back when the blink state changes.
    wake_at((blink_phase + 1U) * (CHARGE_BLINK_INTERVAL_MS / 2));
  }
}

static uint64_t battery_widget_visual_hash(widget_t* base) {
  battery_widget_t* self = (battery_widget_t*)base;
  uint64_t h = hash_combine_bool(0, self->status.present);
  if (!self->status.present) {
    return h;
  }
  h = hash_combine_int(h, self->status.percent);
  h = hash_combine_bool(h, self->status.charging);
  h = hash_combine_bool(h, self->charge_blink_state);
  h = hash_combine_bool(h, battery_widget_has_profile_menu(self));
  return h;
}

static bool battery_widget_draw(widget_t* base, image_t* img, int x_pos) {
  battery_widget_t* self = (battery_widget_t*)base;

  self->base.x1 = self->base.x2 = -1;
  self->base.has_menu = false;

  if (self == NULL || img == NULL) {
    return false;
  }

  // Don't draw the widget if the battery isn't present.
  if (!self->status.present) {
    return false;
  }

  // The menu is only available when a performance profile daemon is present.
  self->base.has_menu = battery_widget_has_profile_menu(self);

  // Update the visual rightmost position of the widget.
  self->base.x2 = x_pos;

  // Generate a battery percentage string.
  char bat_str[128];
  snprintf(bat_str, sizeof(bat_str), "%d%%", self->status.percent);

  // Select color based on status.
  color_t color = self->base.cfg->bar_color_fg;
  if (self->status.percent < PERCENT_LOW) {
    color = self->base.cfg->battery_color_low;
  }
  if (self->status.charging) {
    color = self->base.cfg->battery_color_charging;
  }

  // Draw the text right-aligned at the provided x position.
  if (self->base.cfg->battery_show_percent) {
    int y_pos = widget_text_base_y_pos((widget_t*)self, img);
    int left;
    text_renderer_draw_string(
        self->base.txt, img, bat_str, x_pos, y_pos, color, TEXT_ANCHOR_RIGHT, &left, NULL);

    // Adjust the new rightmost position.
    x_pos = left - ((img->height * ICON_SPACING_PERC + 50) / 100);
  }

  // Draw a battery icon programatically.
  draw_battery_icon(self, img, color, &x_pos);

  // Update the visual leftmost position of the widget.
  self->base.x1 = x_pos;

  return true;
}

static const menu_items_t* battery_widget_get_menu_items(widget_t* base) {
  battery_widget_t* self = (battery_widget_t*)base;
  if (!battery_widget_has_profile_menu(self)) {
    return NULL;
  }

  const performance_profile_state_t* state = performance_profile_get_state(self->profile);

  // (Re)build the menu items on each call so that the check mark reflects the active profile.
  if (self->menu_items == NULL) {
    self->menu_items = menu_items_create(PERFORMANCE_PROFILE_COUNT);
    if (self->menu_items == NULL) {
      return NULL;
    }
  } else {
    menu_items_clear(self->menu_items);
  }

  for (int level = PERFORMANCE_PROFILE_PERFORMANCE; level < PERFORMANCE_PROFILE_COUNT; ++level) {
    const char* caption = performance_profile_caption((performance_profile_level_t)level);
    if (!state->supported[level] || caption == NULL) {
      continue;
    }
    self->menu_levels[level] = (performance_profile_level_t)level;
    menu_items_append(self->menu_items,
                      caption,
                      battery_widget_action_set_profile,
                      &self->menu_levels[level],
                      state->active == (performance_profile_level_t)level ? MENU_SYMBOL_CHECK
                                                                          : MENU_SYMBOL_BLANK);
    menu_items_set_behavior(
        self->menu_items, self->menu_items->size - 1, MENU_ITEM_BEHAVIOR_STAY_OPEN);
  }

  return self->menu_items;
}

//-------------------------------------------------------------------------------------------------
// Public API.
//-------------------------------------------------------------------------------------------------

widget_t* battery_widget_create(const config_t* cfg,
                                text_renderer_t* txt,
                                enum widget_cluster_t cluster) {
  battery_widget_t* self = (battery_widget_t*)malloc(sizeof(battery_widget_t));
  if (self == NULL) {
    return NULL;
  }
  *self = (battery_widget_t){.base = (widget_t){
                                 .destroy = battery_widget_destroy,
                                 .update = battery_widget_update,
                                 .draw = battery_widget_draw,
                                 .visual_hash = battery_widget_visual_hash,
                                 .get_menu_items = battery_widget_get_menu_items,
                                 .cfg = cfg,
                                 .txt = txt,
                                 .cluster = cluster,
                             }};

  self->battery = battery_create();
  self->profile = performance_profile_create();
  if (self->battery == NULL || self->profile == NULL) {
    battery_destroy(self->battery);
    performance_profile_destroy(self->profile);
    free(self);
    return NULL;
  }

  LOG_INFO("battery widget created");

  return (widget_t*)self;
}
