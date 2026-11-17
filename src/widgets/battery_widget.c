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
#include <stdlib.h>
#ifdef __linux__
#include <dirent.h>
#include <stdio.h>
#include <string.h>
#endif  // __linux__

#include <base/hash_utils.h>
#include <base/i18n.h>
#include <base/string_utils.h>
#include <base/wake.h>
#include <config/config.h>
#include <gfx/gfx.h>
#include <gfx/image.h>
#include <system/performance_profile.h>
#include <text/text_renderer.h>
#include <ui/menu_items.h>
#include <ui/widget.h>

#define LOG_MODULE "battery_widget"
#define LOG_ENABLE_DBG 0
#include <base/log.h>

#ifdef __linux__
#define POWER_SUPPLY_DIR "/sys/class/power_supply"
#define SYSFS_PATH_MAX 256
#endif

typedef struct {
  bool present;   // true if a battery was detected
  bool charging;  // true when status is "Charging" or "Full"
  int percent;    // charge level 0-100 (valid only when present == true)
} battery_status_t;

typedef struct {
  widget_t base;
#ifdef __linux__
  char path[SYSFS_PATH_MAX];  // sysfs directory for the battery, or "" if none found
#endif
  battery_status_t status;
  performance_profile_t* profile;
  menu_items_t* menu_items;
  performance_profile_level_t menu_levels[PERFORMANCE_PROFILE_COUNT];  // Stable action data.
  uint64_t next_poll_ms;  // Time of the next battery status read.
  bool charge_blink_state;
} battery_widget_t;

//-------------------------------------------------------------------------------------------------
// Configuration.
//-------------------------------------------------------------------------------------------------

#define PERCENT_LOW 20                   // Percentage below which the battery is considered low.
#define ICON_SPACING_PERC 10             // Spacing between icon and text (% of the image height).
#define ICON_HEIGHT_PERC 40              // Height of the icon (% of the image height).
#define ICON_WIDTH_PERC 200              // Width of the icon (% of the icon height).
#define CHARGE_BLINK_INTERVAL_MS 2500    // Icon blink period when charging (ms).
#define BATTERY_POLL_INTERVAL_MS 2000    // Battery status poll interval (ms).
#define BATTERY_PROBE_INTERVAL_MS 30000  // Poll interval when there is no battery (ms).

enum blink_kind_t {
  BLINK_NONE = 0,
  BLINK_CHARGING,
  BLINK_LOW,
};

//-------------------------------------------------------------------------------------------------
// Helpers.
//-------------------------------------------------------------------------------------------------

#ifdef __linux__

// Reads the first line of a sysfs file into buf (up to buf_size bytes, NUL-terminated).
// Returns true on success.
static bool read_sysfs_file(const char* dir, const char* filename, char* buf, size_t buf_size) {
  char path[SYSFS_PATH_MAX];
  if (snprintf(path, sizeof(path), "%s/%s", dir, filename) >= (int)sizeof(path)) {
    return false;
  }

  FILE* f = fopen(path, "r");
  if (f == NULL) {
    return false;
  }

  bool ok = (fgets(buf, (int)buf_size, f) != NULL);
  fclose(f);

  if (ok) {
    // Strip trailing newline.
    size_t len = strlen(buf);
    if (len > 0 && buf[len - 1] == '\n') {
      buf[len - 1] = 0;
    }
  }

  return ok;
}

#endif  // __linux__

static battery_status_t get_battery_status(battery_widget_t* self) {
  battery_status_t status = {.present = false, .charging = false, .percent = 0};

#ifdef __linux__
  if (self->path[0] == 0) {
    return status;
  }

  // Check whether the battery is physically present.
  char buf[32];
  if (read_sysfs_file(self->path, "present", buf, sizeof(buf))) {
    if (strcmp(buf, "1") == 0) {
      status.present = true;
    }
  }

  // Read charge percentage.
  if (read_sysfs_file(self->path, "capacity", buf, sizeof(buf))) {
    int32_t cap = 0;
    (void)string_to_int32(buf, &cap, NULL);
    if (cap < 0) {
      cap = 0;
    } else if (cap > 100) {
      cap = 100;
    }
    status.percent = (int)cap;
  }

  // Determine charging state.
  if (read_sysfs_file(self->path, "status", buf, sizeof(buf))) {
    status.charging = (strcmp(buf, "Charging") == 0 || strcmp(buf, "Full") == 0);
  }
#endif  // __linux__

  return status;
}

static void draw_battery_icon(battery_widget_t* self, image_t* img, uint32_t color, int* right) {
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
  gfx_fill_rect(img, charge_x1, charge_y1, charge_width, charge_height, color);

  // Draw a blink charging.
  if (self->charge_blink_state) {
    uint32_t col_bg = gfx_mean_color(self->base.cfg->bar_color_bg1, self->base.cfg->bar_color_bg2);
    uint32_t col_blink = gfx_mean_color(col_bg, color);
    int blink_x1 = (blink_kind == BLINK_LOW) ? charge_x1 : charge_x1 + charge_width;
    int blink_y1 = charge_y1;
    int blink_width = (blink_kind == BLINK_LOW) ? charge_width : (body_width - 4) - charge_width;
    int blink_height = charge_height;
    gfx_fill_rect(img, blink_x1, blink_y1, blink_width, blink_height, col_blink);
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

  // Read the battery status (sysfs) now and then. Without a battery we only look for one to
  // appear.
  if (now_ms >= self->next_poll_ms) {
    self->status = get_battery_status(self);
    self->next_poll_ms =
        now_ms + (self->status.present ? BATTERY_POLL_INTERVAL_MS : BATTERY_PROBE_INTERVAL_MS);
  }
  wake_at(self->next_poll_ms);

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
  self->base.clickable = false;

  if (self == NULL || img == NULL) {
    return false;
  }

  // Don't draw the widget if the battery isn't present.
  if (!self->status.present) {
    return false;
  }

  // The menu is only available when a performance profile daemon is present.
  self->base.clickable = battery_widget_has_profile_menu(self);

  // Update the visual rightmost position of the widget.
  self->base.x2 = x_pos;

  // Generate a battery percentage string.
  char bat_str[128];
  snprintf(bat_str, sizeof(bat_str), "%d%%", self->status.percent);

  // Select color based on status.
  uint32_t color = self->base.cfg->bar_color_fg;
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

  self->profile = performance_profile_create();
  if (self->profile == NULL) {
    free(self);
    return NULL;
  }

#ifdef __linux__
  self->path[0] = 0;

  DIR* dir = opendir(POWER_SUPPLY_DIR);
  if (dir == NULL) {
    LOG_WARN("could not open " POWER_SUPPLY_DIR);
    return (widget_t*)self;
  }

  struct dirent* entry;
  while ((entry = readdir(dir)) != NULL) {
    if (strncmp(entry->d_name, "BAT", 3) == 0) {
      if (snprintf(self->path, sizeof(self->path), "%s/%s", POWER_SUPPLY_DIR, entry->d_name) >=
          (int)sizeof(self->path)) {
        self->path[0] = 0;
        LOG_WARN("battery sysfs path too long, ignoring");
      } else {
        LOG_DBG("found battery at %s", self->path);
      }
      break;
    }
  }

  closedir(dir);

  if (self->path[0] == 0) {
    LOG_WARN("no battery found in " POWER_SUPPLY_DIR);
  }
#endif  // __linux__

  LOG_INFO("battery widget created");

  return (widget_t*)self;
}
