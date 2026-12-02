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

#include <widgets/bluetooth_widget.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>

#include <base/color.h>
#include <base/hash_utils.h>
#include <base/i18n.h>
#include <base/string_utils.h>
#include <base/time_utils.h>
#include <config/config.h>
#include <gfx/gfx.h>
#include <gfx/icon_makers.h>
#include <gfx/image.h>
#include <gfx/mask.h>
#include <system/bluetooth.h>
#include <system/sys_utils.h>
#include <ui/menu_items.h>
#include <ui/widget.h>

#define LOG_MODULE "bluetooth_widget"
#define LOG_ENABLE_DBG 0
#include <base/log.h>

#define MASK_HEIGHT_PERC 56  // Height of masks (% of bar height).
#define MASK_WIDTH_PERC 38   // Width of masks (% of bar height).

enum {
  MASK_ON = 0,
  MASK_OFF,
  NUM_MASKS,
};

// A device, as shown in the menu.
typedef struct {
  char name[sizeof(((bluetooth_device_t*)0)->name)];
  int index;       // Index of the device in the bluetooth state.
  bool connected;  // True if the device was connected when the menu item was built.
} menu_entry_t;

typedef struct {
  widget_t base;

  bluetooth_t* bluetooth;
  mask_t* masks[NUM_MASKS];

  char* click_tool;
  menu_items_t* menu_items;
  menu_entry_t menu_entries[BLUETOOTH_MAX_DEVICES];  // Stable per-slot menu data.
} bluetooth_widget_t;

//-------------------------------------------------------------------------------------------------
// Helpers.
//-------------------------------------------------------------------------------------------------

/// @brief Resolve the click tool command (configured or fallback).
/// @returns A strdup'd command string, or NULL if no tool was found.
static char* resolve_click_tool(const config_t* cfg) {
  // Common bluetooth config tools, in priority order.
  static const char* const candidates[] = {
      "blueman-manager",
      "blueberry",
      "kcmshell6 kcm_bluetooth",
      "overskride",
      NULL,
  };
  return sys_find_tool(cfg->bluetooth_tool, candidates);
}

// True if the adapter is shown as turned on: it is turned on, or it is being turned on (which can
// take a while, so the switch reacts right away).
static bool is_shown_as_on(const bluetooth_state_t* state) {
  return state->powered || state->powering_on;
}

static void bluetooth_widget_refresh_masks(bluetooth_widget_t* self, int img_height) {
  // Mask size, in pixels.
  const int mask_height = ((img_height * MASK_HEIGHT_PERC) + 50) / 100;
  const int mask_width = ((img_height * MASK_WIDTH_PERC) + 50) / 100;

  // Re-generate masks if necessary.
  for (int n = 0; n < NUM_MASKS; ++n) {
    if (self->masks[n] != NULL &&
        (self->masks[n]->height != mask_height || self->masks[n]->width != mask_width)) {
      mask_destroy(self->masks[n]);
      self->masks[n] = NULL;
    }
    if (self->masks[n] == NULL) {
      self->masks[n] = make_bluetooth_icon(
          mask_width, mask_height, n == MASK_ON ? ICON_STYLE_ACTIVE : ICON_STYLE_OFF);
    }
  }
}

//-------------------------------------------------------------------------------------------------
// Menu actions.
//-------------------------------------------------------------------------------------------------

static void bluetooth_widget_action_toggle_power(widget_t* base, void* user_data) {
  (void)user_data;
  bluetooth_widget_t* self = (bluetooth_widget_t*)base;
  const bluetooth_state_t* state = bluetooth_get_state(self->bluetooth);
  if (state->present) {
    bluetooth_set_powered(self->bluetooth, !is_shown_as_on(state));
  }
}

static void bluetooth_widget_action_toggle_device(widget_t* base, void* user_data) {
  bluetooth_widget_t* self = (bluetooth_widget_t*)base;
  const menu_entry_t* entry = (const menu_entry_t*)user_data;
  bluetooth_set_connected(self->bluetooth, entry->index, !entry->connected);
}

static void bluetooth_widget_action_open_settings(widget_t* base, void* user_data) {
  (void)user_data;
  bluetooth_widget_t* self = (bluetooth_widget_t*)base;
  if (self->click_tool == NULL) {
    return;
  }

  sys_launch_program(self->click_tool, NULL, false);
}

//-------------------------------------------------------------------------------------------------
// Widget interface.
//-------------------------------------------------------------------------------------------------

static void bluetooth_widget_destroy(widget_t* base) {
  bluetooth_widget_t* self = (bluetooth_widget_t*)base;
  if (self == NULL) {
    return;
  }

  bluetooth_destroy(self->bluetooth);
  for (int n = 0; n < NUM_MASKS; ++n) {
    mask_destroy(self->masks[n]);
  }
  free(self->click_tool);
  menu_items_destroy(self->menu_items);
  free(self);
}

static void bluetooth_widget_update(widget_t* base, uint64_t now_ms) {
  bluetooth_widget_t* self = (bluetooth_widget_t*)base;
  bluetooth_update(self->bluetooth, now_ms);
}

static uint64_t bluetooth_widget_visual_hash(widget_t* base) {
  bluetooth_widget_t* self = (bluetooth_widget_t*)base;
  const bluetooth_state_t* state = bluetooth_get_state(self->bluetooth);

  uint64_t h = hash_combine_bool(0, state->present);
  if (!state->present) {
    return h;
  }
  return hash_combine_bool(h, is_shown_as_on(state));
}

static bool bluetooth_widget_draw(widget_t* base, image_t* img, int x_pos) {
  bluetooth_widget_t* self = (bluetooth_widget_t*)base;

  self->base.x1 = self->base.x2 = -1;
  self->base.has_menu = false;

  // The widget is only shown when there is a bluetooth adapter.
  const bluetooth_state_t* state = bluetooth_get_state(self->bluetooth);
  if (img == NULL || !state->present) {
    return false;
  }

  // Re-generate masks if necessary (typically done on first call).
  bluetooth_widget_refresh_masks(self, img->height);
  const mask_t* mask = self->masks[is_shown_as_on(state) ? MASK_ON : MASK_OFF];
  if (mask == NULL) {
    return false;
  }
  const color_t color = self->base.cfg->bar_color_fg;

  self->base.x2 = x_pos;
  x_pos -= mask->width;
  gfx_draw_mask(img, x_pos, (img->height - mask->height) / 2, mask, color);
  self->base.x1 = x_pos;

  // The menu always has at least the on/off item.
  self->base.has_menu = true;

  return true;
}

static void bluetooth_widget_reconfigure(widget_t* base) {
  bluetooth_widget_t* self = (bluetooth_widget_t*)base;

  // Re-resolve the configured bluetooth tool.
  free(self->click_tool);
  self->click_tool = resolve_click_tool(self->base.cfg);
}

static const menu_items_t* bluetooth_widget_get_menu_items(widget_t* base) {
  bluetooth_widget_t* self = (bluetooth_widget_t*)base;
  const bluetooth_state_t* state = bluetooth_get_state(self->bluetooth);
  if (!state->present) {
    return NULL;
  }

  // (Re)build the menu items on each call so that they reflect the current state. This is cheap,
  // since the state is cached by the bluetooth controller.
  if (self->menu_items == NULL) {
    self->menu_items = menu_items_create(5 + BLUETOOTH_MAX_DEVICES);
    if (self->menu_items == NULL) {
      return NULL;
    }
  } else {
    menu_items_clear(self->menu_items);
  }
  menu_items_t* items = self->menu_items;

  menu_items_append(items,
                    _("Bluetooth"),
                    bluetooth_widget_action_toggle_power,
                    NULL,
                    is_shown_as_on(state) ? MENU_SYMBOL_ON : MENU_SYMBOL_OFF);
  menu_items_set_behavior(items, items->size - 1, MENU_ITEM_BEHAVIOR_STAY_OPEN);

  // List the known devices. Devices can only be connected while bluetooth is turned on. Nearby
  // devices are searched for while the menu is open (this function is called once per frame).
  if (state->powered) {
    bluetooth_request_discovery(self->bluetooth, time_now_ms());
  }
  if (state->powered && (state->num_devices > 0 || state->discovering)) {
    menu_items_append(items, "-", NULL, NULL, MENU_SYMBOL_NONE);
    for (int i = 0; i < state->num_devices && i < BLUETOOTH_MAX_DEVICES; ++i) {
      // Mirror the device into a stable slot: the caption and the action data must stay valid
      // until the next call.
      const bluetooth_device_t* dev = &state->devices[i];
      menu_entry_t* entry = &self->menu_entries[i];
      (void)str_copy(entry->name, dev->name, sizeof(entry->name));
      entry->index = i;
      entry->connected = dev->connected;

      // Unpaired (nearby) devices are shown disabled: they must be paired with the settings tool.
      menu_items_append(items,
                        entry->name,
                        dev->paired ? bluetooth_widget_action_toggle_device : NULL,
                        entry,
                        dev->connected ? MENU_SYMBOL_CHECK : MENU_SYMBOL_BLANK);
      menu_items_set_enabled(items, items->size - 1, dev->paired && !dev->busy);
      menu_items_set_behavior(items, items->size - 1, MENU_ITEM_BEHAVIOR_STAY_OPEN);
    }
    if (state->discovering) {
      menu_items_append(items, _("Searching..."), NULL, NULL, MENU_SYMBOL_NONE);
      menu_items_set_enabled(items, items->size - 1, false);
    }
  }

  if (self->click_tool != NULL) {
    menu_items_append(items, "-", NULL, NULL, MENU_SYMBOL_NONE);
    menu_items_append(items,
                      _("Bluetooth Settings..."),
                      bluetooth_widget_action_open_settings,
                      NULL,
                      MENU_SYMBOL_NONE);
  }

  return items;
}

//-------------------------------------------------------------------------------------------------
// Public API.
//-------------------------------------------------------------------------------------------------

widget_t* bluetooth_widget_create(const config_t* cfg,
                                  text_renderer_t* txt,
                                  enum widget_cluster_t cluster) {
  bluetooth_widget_t* self = (bluetooth_widget_t*)malloc(sizeof(bluetooth_widget_t));
  if (self == NULL) {
    return NULL;
  }
  *self = (bluetooth_widget_t){.base = (widget_t){
                                   .destroy = bluetooth_widget_destroy,
                                   .update = bluetooth_widget_update,
                                   .draw = bluetooth_widget_draw,
                                   .visual_hash = bluetooth_widget_visual_hash,
                                   .get_menu_items = bluetooth_widget_get_menu_items,
                                   .reconfigure = bluetooth_widget_reconfigure,
                                   .cfg = cfg,
                                   .txt = txt,
                                   .cluster = cluster,
                               }};

  self->bluetooth = bluetooth_create();
  if (self->bluetooth == NULL) {
    free(self);
    return NULL;
  }
  self->click_tool = resolve_click_tool(cfg);

  LOG_INFO("bluetooth widget created");

  return (widget_t*)self;
}
