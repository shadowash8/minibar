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

#include <widgets/network_widget.h>

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include <base/hash_utils.h>
#include <base/i18n.h>
#include <base/throttle.h>
#include <base/time_utils.h>
#include <config/config.h>
#include <gfx/gfx.h>
#include <gfx/icon_makers.h>
#include <gfx/image.h>
#include <gfx/mask.h>
#include <system/network.h>
#include <system/sys_utils.h>
#include <text/text_renderer.h>
#include <ui/menu_items.h>
#include <ui/widget.h>

#define LOG_MODULE "network_widget"
#define LOG_ENABLE_DBG 0
#include <base/log.h>

#define WIFI_LIST_REFRESH_INTERVAL_MS 5000  // Minimum time between WiFi list refreshes (ms).

// Masks that we generate and use.
#define MASK_NETWORK_OFF 0
#define MASK_NETWORK_DISCONNECTED 1
#define MASK_NETWORK_CONNECTED 2
#define MASK_WIFI_OFF 3
#define MASK_WIFI_DISCONNECTED 4
#define MASK_WIFI_STRENGTH_0 5
#define MASK_WIFI_STRENGTH_1 6
#define MASK_WIFI_STRENGTH_2 7
#define MASK_WIFI_STRENGTH_3 8
#define NUM_MASKS 9

typedef struct {
  widget_t base;

  network_t* network;

  network_wifi_t menu_entries[NETWORK_MAX_WIFI_NETWORKS];  // Stable per-slot menu data.
  throttle_t wifi_list;  // Throttles the WiFi network list refreshes (menu).

  mask_t* masks[NUM_MASKS];

  char* click_tool;
  menu_items_t* menu_items;
} network_widget_t;

//-------------------------------------------------------------------------------------------------
// Configuration.
//-------------------------------------------------------------------------------------------------

#define MASK_HEIGHT_PERC 56   // Height of masks (% of bar height).
#define MASK_SPACING_PERC 10  // Spacing between mask and text (% of the image height).

//-------------------------------------------------------------------------------------------------
// Click tool helpers.
//-------------------------------------------------------------------------------------------------

/// @brief Resolve the click tool command (configured or fallback).
/// @returns A strdup'd command string, or NULL if no tool was found.
static char* resolve_click_tool(const config_t* cfg) {
  // Common network config tools, in priority order.
  static const char* const candidates[] = {
      "nm-connection-editor",
      "lp-connection-editor",
      "kdeconnect-settings",
      "connman-gtk",
      "xfce4-settings-manager",
      "mate-network-properties",
      "nm-tray",
      NULL,
  };
  return sys_find_tool(cfg->network_tool, candidates);
}

/// @brief Menu action: launch the network config tool.
static void network_widget_action_open_settings(widget_t* base, void* user_data) {
  (void)user_data;
  network_widget_t* self = (network_widget_t*)base;
  if (self == NULL || self->click_tool == NULL) {
    return;
  }

  sys_launch_program(self->click_tool, NULL, false);
}

//-------------------------------------------------------------------------------------------------
// Menu actions.
//-------------------------------------------------------------------------------------------------

/// @brief Menu action: toggle the WiFi radio.
static void network_widget_action_toggle_wifi(widget_t* base, void* user_data) {
  (void)user_data;
  network_widget_t* self = (network_widget_t*)base;
  if (self == NULL) {
    return;
  }
  network_set_wifi_enabled(self->network, !network_get_status(self->network)->wifi_enabled);
}

/// @brief Menu action: toggle the wired (Ethernet) connection on/off.
static void network_widget_action_toggle_lan(widget_t* base, void* user_data) {
  (void)user_data;
  network_widget_t* self = (network_widget_t*)base;
  if (self == NULL) {
    return;
  }
  network_set_lan_enabled(self->network, !network_get_status(self->network)->lan_enabled);
}

/// @brief Menu action: connect to a WiFi network.
///
/// Networks that can not be connected to (see network_wifi_can_connect()) have no action and are
/// listed as disabled.
static void network_widget_action_connect_network(widget_t* base, void* user_data) {
  network_widget_t* self = (network_widget_t*)base;
  if (self == NULL || user_data == NULL) {
    return;
  }
  network_connect_wifi(self->network, (const network_wifi_t*)user_data);
}

//-------------------------------------------------------------------------------------------------
// Graphics rendering logic.
//-------------------------------------------------------------------------------------------------

static void network_widget_refresh_masks(network_widget_t* self, int img_height) {
  if (self == NULL) {
    return;
  }

  // Mask height, in pixels.
  int mask_height = (img_height * MASK_HEIGHT_PERC + 50) / 100;

  // Re-generate masks if necessary.
  for (int n = 0; n < NUM_MASKS; ++n) {
    if (self->masks[n] != NULL && self->masks[n]->height != mask_height) {
      mask_destroy(self->masks[n]);
      self->masks[n] = NULL;
    }
  }
  if (self->masks[MASK_NETWORK_OFF] == NULL) {
    self->masks[MASK_NETWORK_OFF] = make_network_icon(mask_height, mask_height, ICON_STYLE_OFF);
  }
  if (self->masks[MASK_NETWORK_DISCONNECTED] == NULL) {
    self->masks[MASK_NETWORK_DISCONNECTED] =
        make_network_icon(mask_height, mask_height, ICON_STYLE_DISCONNECTED);
  }
  if (self->masks[MASK_NETWORK_CONNECTED] == NULL) {
    self->masks[MASK_NETWORK_CONNECTED] =
        make_network_icon(mask_height, mask_height, ICON_STYLE_ACTIVE);
  }
  if (self->masks[MASK_WIFI_OFF] == NULL) {
    self->masks[MASK_WIFI_OFF] = make_wifi_icon(mask_height, mask_height, 0, ICON_STYLE_OFF);
  }
  if (self->masks[MASK_WIFI_DISCONNECTED] == NULL) {
    self->masks[MASK_WIFI_DISCONNECTED] =
        make_wifi_icon(mask_height, mask_height, 0, ICON_STYLE_DISCONNECTED);
  }
  if (self->masks[MASK_WIFI_STRENGTH_0] == NULL) {
    self->masks[MASK_WIFI_STRENGTH_0] =
        make_wifi_icon(mask_height, mask_height, 0, ICON_STYLE_ACTIVE);
  }
  if (self->masks[MASK_WIFI_STRENGTH_1] == NULL) {
    self->masks[MASK_WIFI_STRENGTH_1] =
        make_wifi_icon(mask_height, mask_height, 1, ICON_STYLE_ACTIVE);
  }
  if (self->masks[MASK_WIFI_STRENGTH_2] == NULL) {
    self->masks[MASK_WIFI_STRENGTH_2] =
        make_wifi_icon(mask_height, mask_height, 2, ICON_STYLE_ACTIVE);
  }
  if (self->masks[MASK_WIFI_STRENGTH_3] == NULL) {
    self->masks[MASK_WIFI_STRENGTH_3] =
        make_wifi_icon(mask_height, mask_height, 3, ICON_STYLE_ACTIVE);
  }
}

//-------------------------------------------------------------------------------------------------
// Interface implementation.
//-------------------------------------------------------------------------------------------------

static void network_widget_destroy(widget_t* base) {
  network_widget_t* self = (network_widget_t*)base;
  if (self == NULL) {
    return;
  }

  network_destroy(self->network);

  // Free masks.
  for (int n = 0; n < NUM_MASKS; ++n) {
    mask_destroy(self->masks[n]);
  }

  free(self->click_tool);
  menu_items_destroy(self->menu_items);

  free(self);

  LOG_INFO("network widget destroyed");
}

static void network_widget_update(widget_t* base, uint64_t now_ms) {
  network_widget_t* self = (network_widget_t*)base;
  if (self == NULL) {
    return;
  }
  network_update(self->network, now_ms);
}

// Map a WiFi signal strength to one of the four WiFi icon levels (0-3).
static int network_widget_strength_level(int strength) {
  if (strength <= 20) {
    return 0;
  }
  if (strength <= 50) {
    return 1;
  }
  if (strength <= 70) {
    return 2;
  }
  return 3;
}

static uint64_t network_widget_visual_hash(widget_t* base) {
  network_widget_t* self = (network_widget_t*)base;
  const network_status_t* status = network_get_status(self->network);

  uint64_t h = hash_combine_int(0, status->internet_status);
  h = hash_combine_bool(h, status->presence_known);
  h = hash_combine_bool(h, status->lan_present);
  h = hash_combine_bool(h, status->wifi_present);
  h = hash_combine_bool(h, status->wifi_enabled);
  h = hash_combine_bool(h, status->lan_conn);
  h = hash_combine_bool(h, status->wifi_conn);
  if (!status->lan_conn && status->wifi_conn) {
    h = hash_combine_int(h, network_widget_strength_level(status->strength));
    if (self->base.cfg->network_show_ssid) {
      h = hash_combine_str(h, status->ssid);
    }
  }

  // Inputs of the clickable state (set by draw()).
  h = hash_combine_bool(h, self->click_tool != NULL);
  h = hash_combine_bool(h, network_can_control_wifi(self->network));
  h = hash_combine_bool(h, network_can_control_lan(self->network));
  return h;
}

static bool network_widget_draw(widget_t* base, image_t* img, int x_pos) {
  network_widget_t* self = (network_widget_t*)base;

  self->base.x1 = self->base.x2 = -1;
  self->base.clickable = false;

  if (self == NULL || img == NULL) {
    return false;
  }

  const network_status_t* status = network_get_status(self->network);

  // Hide the widget when we know that there is no network hardware (same as bluetooth).
  if (status->presence_known && !status->lan_present && !status->wifi_present) {
    return false;
  }

  // Re-generate masks if necessary (typically done on first call).
  network_widget_refresh_masks(self, img->height);

  // Pick a text color based on connectivity status.
  const bool connected = status->lan_conn || status->wifi_conn;
  const bool no_internet = connected && (status->internet_status == NETWORK_INTERNET_LIMITED ||
                                         status->internet_status == NETWORK_INTERNET_PORTAL);
  const uint32_t color =
      no_internet ? self->base.cfg->network_color_no_internet : self->base.cfg->bar_color_fg;

  char net_str[128];
  net_str[0] = 0;
  mask_t* mask = NULL;
  if (status->lan_conn) {
    mask = self->masks[MASK_NETWORK_CONNECTED];
  } else if (status->wifi_conn) {
    // Show the SSID name.
    if (self->base.cfg->network_show_ssid) {
      snprintf(net_str, sizeof(net_str), "%s", status->ssid);
    }

    // Pick the WiFi mask based on the signal strength.
    switch (network_widget_strength_level(status->strength)) {
      case 0:
        mask = self->masks[MASK_WIFI_STRENGTH_0];
        break;
      case 1:
        mask = self->masks[MASK_WIFI_STRENGTH_1];
        break;
      case 2:
        mask = self->masks[MASK_WIFI_STRENGTH_2];
        break;
      default:
        mask = self->masks[MASK_WIFI_STRENGTH_3];
        break;
    }
  } else if (status->lan_present && status->lan_enabled) {
    // LAN is enabled but not connected.
    mask = self->masks[MASK_NETWORK_DISCONNECTED];
  } else if (status->wifi_present && status->wifi_enabled) {
    // WiFi is enabled but not connected.
    mask = self->masks[MASK_WIFI_DISCONNECTED];
  } else if (status->lan_present) {
    // LAN is present but off.
    mask = self->masks[MASK_NETWORK_OFF];
  } else if (status->wifi_present) {
    // WiFi is present but off.
    mask = self->masks[MASK_WIFI_OFF];
  } else {
    // We probably do not know the hardware state - show as off.
    mask = self->masks[MASK_NETWORK_OFF];
  }

  // Update the visual rightmost position of the widget.
  self->base.x2 = x_pos;

  // Draw the text right-aligned at the provided x position.
  if (net_str[0] != 0) {
    int y_pos = widget_text_base_y_pos((widget_t*)self, img);
    int left;
    text_renderer_draw_string(
        self->base.txt, img, net_str, x_pos, y_pos, color, TEXT_ANCHOR_RIGHT, &left, NULL);

    x_pos = left - ((MASK_SPACING_PERC * img->height + 50) / 100);
  }

  // Draw the maks to the left of the text.
  if (mask != NULL) {
    x_pos -= mask->width;
    int y_pos = (img->height - mask->height) / 2;
    gfx_draw_mask(img, x_pos, y_pos, mask, color);
  }

  // Update the visual leftmost position of the widget.
  self->base.x1 = x_pos;

  self->base.clickable = (self->click_tool != NULL) || network_can_control_wifi(self->network) ||
                         network_can_control_lan(self->network);

  return true;
}

static void network_widget_reconfigure(widget_t* base) {
  network_widget_t* self = (network_widget_t*)base;
  if (self == NULL) {
    return;
  }

  // Re-resolve the configured network tool and invalidate the cached menu.
  free(self->click_tool);
  self->click_tool = resolve_click_tool(self->base.cfg);
  menu_items_destroy(self->menu_items);
  self->menu_items = NULL;
}

static const menu_items_t* network_widget_get_menu_items(widget_t* base) {
  network_widget_t* self = (network_widget_t*)base;
  if (self == NULL) {
    return NULL;
  }

  bool have_settings = (self->click_tool != NULL);
  bool have_wifi = network_can_control_wifi(self->network);
  bool have_lan = network_can_control_lan(self->network);
  if (!have_settings && !have_wifi && !have_lan) {
    return NULL;
  }

  // Refresh the WiFi network list. This is only called while a menu is open, so we throttle the
  // (more expensive) NetworkManager queries to when the list is actually visible.
  int num_wifi_networks = 0;
  const network_wifi_t* wifi_networks = NULL;
  if (have_wifi) {
    if (throttle_ready(&self->wifi_list, time_now_ms())) {
      network_refresh_wifi_networks(self->network);
    }
    wifi_networks = network_get_wifi_networks(self->network, &num_wifi_networks);
  }
  const network_status_t* status = network_get_status(self->network);

  // (Re)build the menu items on each call so that the WiFi symbol reflects the current state.
  if (self->menu_items == NULL) {
    self->menu_items = menu_items_create(5 + NETWORK_MAX_WIFI_NETWORKS);
  } else {
    menu_items_clear(self->menu_items);
  }

  bool any = false;

  if (have_lan) {
    menu_items_append(self->menu_items,
                      _("Wired"),
                      network_widget_action_toggle_lan,
                      NULL,
                      status->lan_enabled ? MENU_SYMBOL_ON : MENU_SYMBOL_OFF);
    menu_items_set_behavior(
        self->menu_items, self->menu_items->size - 1, MENU_ITEM_BEHAVIOR_STAY_OPEN);
    any = true;
  }

  if (have_wifi) {
    menu_items_append(self->menu_items,
                      _("WiFi"),
                      network_widget_action_toggle_wifi,
                      NULL,
                      status->wifi_enabled ? MENU_SYMBOL_ON : MENU_SYMBOL_OFF);
    menu_items_set_behavior(
        self->menu_items, self->menu_items->size - 1, MENU_ITEM_BEHAVIOR_STAY_OPEN);
    any = true;
  }

  if (num_wifi_networks > 0) {
    if (any) {
      menu_items_append(self->menu_items, "-", NULL, NULL, MENU_SYMBOL_NONE);
    }
    for (int i = 0; i < num_wifi_networks; ++i) {
      // Mirror the network into a stable slot: the caption and the activation data must always
      // refer to the same network, even across menu refreshes.
      self->menu_entries[i] = wifi_networks[i];
      bool enabled = network_wifi_can_connect(&self->menu_entries[i]);
      menu_items_append(self->menu_items,
                        self->menu_entries[i].ssid,
                        enabled ? network_widget_action_connect_network : NULL,
                        &self->menu_entries[i],
                        self->menu_entries[i].connected ? MENU_SYMBOL_CHECK : MENU_SYMBOL_BLANK);
      menu_items_set_enabled(self->menu_items, self->menu_items->size - 1, enabled);
      menu_items_set_behavior(
          self->menu_items, self->menu_items->size - 1, MENU_ITEM_BEHAVIOR_STAY_OPEN);
    }
    any = true;
  }

  if (have_settings) {
    if (any) {
      menu_items_append(self->menu_items, "-", NULL, NULL, MENU_SYMBOL_NONE);
    }
    menu_items_append(self->menu_items,
                      _("Network Settings..."),
                      network_widget_action_open_settings,
                      NULL,
                      MENU_SYMBOL_NONE);
  }

  return self->menu_items;
}

//-------------------------------------------------------------------------------------------------
// Public API.
//-------------------------------------------------------------------------------------------------

widget_t* network_widget_create(const config_t* cfg,
                                text_renderer_t* txt,
                                enum widget_cluster_t cluster) {
  network_widget_t* self = (network_widget_t*)malloc(sizeof(network_widget_t));
  if (self == NULL) {
    return NULL;
  }
  *self = (network_widget_t){.base = (widget_t){
                                 .destroy = network_widget_destroy,
                                 .update = network_widget_update,
                                 .draw = network_widget_draw,
                                 .visual_hash = network_widget_visual_hash,
                                 .get_menu_items = network_widget_get_menu_items,
                                 .reconfigure = network_widget_reconfigure,
                                 .cfg = cfg,
                                 .txt = txt,
                                 .cluster = cluster,
                             }};

  self->network = network_create();
  if (self->network == NULL) {
    free(self);
    return NULL;
  }
  throttle_init(&self->wifi_list, WIFI_LIST_REFRESH_INTERVAL_MS);

  self->click_tool = resolve_click_tool(cfg);

  LOG_INFO("network widget created");

  return (widget_t*)self;
}
