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

#include <menu/menu.h>

#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <viewporter.h>
#include <wayland-client.h>
#include <wlr-layer-shell-unstable-v1.h>

#include <base/color.h>
#include <base/hash_utils.h>
#include <config/config.h>
#include <gfx/gfx.h>
#include <icons/icon_cache.h>
#include <input/events.h>
#include <text/text_bidi.h>
#include <text/text_renderer.h>
#include <ui/menu_items.h>
#include <ui/slider.h>
#include <ui/widget.h>
#include <wayland/popup_frame.h>
#include <wayland/scale.h>
#include <wayland/shm.h>

#define LOG_MODULE "menu"
#define LOG_ENABLE_DBG 0
#include <base/log.h>

#define MENU_MAX_SUBMENU_DEPTH 8

struct menu_s {
  struct wl_compositor* compositor;
  struct zwlr_layer_shell_v1* layer_shell;
  struct wl_output* output;
  struct wl_shm* shm;

  int x;
  int y;
  popup_frame_t frame;  // The content size and the shadow around it.

  int output_width;

  text_renderer_t* txt;
  const config_t* cfg;
  const menu_items_t* root_items;  // The items that the widget reports.
  const menu_items_t* items;       // The items that are currently shown.
  uint64_t items_hash;             // Hash of the applied menu items (see menu_items_hash()).
  const menu_items_t* submenu_parents[MENU_MAX_SUBMENU_DEPTH];
  int submenu_selections[MENU_MAX_SUBMENU_DEPTH];
  int submenu_depth;
  const mask_t* const* symbol_masks;
  icon_cache_t* icons;
  widget_t* widget;
  int item_height;
  int pad_x;           // Horizontal padding around the menu contents.
  int pad_y;           // Vertical padding around the menu contents.
  int content_width;   // Width of the custom content (0 if none).
  int content_height;  // Height of the custom content (0 if none).

  struct wl_surface* surf;
  struct wp_viewport* viewport;
  struct zwlr_layer_surface_v1* layer;
  int scale_120;
  int logical_width;
  int logical_height;
  bool configured;
  bool resize_pending;
  bool mapped;  // True once a buffer has been attached (frame callbacks are only sent then).

  struct wl_callback* frame_callback;

  shm_pool_t* shm_pool;
  int pool_width;
  int pool_height;
  uint64_t last_drawn_hash;  // Visual hash of the last drawn frame.

  int mouse_x;
  int mouse_y;
  bool mouse_inside;
  int selected_index;
  bool keyboard_selection;  // True if the selection was last moved with the keyboard.
  bool content_focused;     // True if an element of the custom content has the keyboard focus.
  int drag_index;           // The slider item that is being dragged (-1 if none).
  slider_t* slider;         // Shared by all slider items.
};

typedef struct {
  int font_size;
  int item_height;
  int pad_x;
  int pad_y;
  int icon_w;
  int icon_gap;
  bool has_icons;
  int symbol_w;
  int symbol_gap;
  int menu_width;
  int menu_height;
} menu_layout_t;

static void menu_apply_layout(menu_t* self, bool recenter);
static menu_activation_t menu_enter_submenu(menu_t* self, int index);

//-------------------------------------------------------------------------------------------------
// Layout computation.
//-------------------------------------------------------------------------------------------------

static int calc_menu_item_height(int font_size) {
  return font_size * 3 / 2;
}

// Padding between a detached menu and the bar / display edges. Returns 0 when menus are attached
// flush to the bar.
static int calc_menu_margin(const config_t* cfg, int item_height) {
  return cfg->popup_detached ? (item_height / 2) : 0;
}

// Clamp the horizontal position of a menu to the output, keeping edge_margin pixels clear on both
// sides when the output is wide enough. The shadow may still extend beyond the output edge.
static int menu_clamp_x(int menu_x, int menu_width, int output_width, int edge_margin) {
  const int max_x = output_width - menu_width - edge_margin;
  if (max_x < edge_margin) {
    menu_x = (output_width - menu_width) / 2;
    return menu_x > 0 ? menu_x : 0;
  }
  if (menu_x < edge_margin) {
    return edge_margin;
  }
  if (menu_x > max_x) {
    return max_x;
  }
  return menu_x;
}

// Position the menu surface relative to the bar and the left edge of the output. The margins apply
// to the surface, so they are offset by the shadow extents on the corresponding edges so that the
// menu content sits at (self->x, margin) from the left edge and the bar.
static void menu_apply_margin(menu_t* self, int margin) {
  const int left_margin = wayland_scale_to_logical(self->x - self->frame.left, self->scale_120);
  if (self->cfg->bar_position == BAR_POSITION_BOTTOM) {
    const int bottom_margin =
        wayland_scale_to_logical(margin - self->frame.bottom, self->scale_120);
    zwlr_layer_surface_v1_set_margin(self->layer, 0, 0, bottom_margin, left_margin);
  } else {
    const int top_margin = wayland_scale_to_logical(margin - self->frame.top, self->scale_120);
    zwlr_layer_surface_v1_set_margin(self->layer, top_margin, 0, 0, left_margin);
  }
}

// When detached, all four corners are rounded and the shadow wraps around the entire menu.
// Otherwise, only the two corners that face away from the bar are rounded, and the sharp edge that
// attaches to the bar has no shadow.
static unsigned menu_corner_flags(const config_t* cfg) {
  if (cfg->popup_detached) {
    return GFX_CORNERS_ALL;
  }
  return cfg->bar_position == BAR_POSITION_BOTTOM ? GFX_CORNERS_TOP : GFX_CORNERS_BOTTOM;
}

static bool menu_item_is_selectable(const menu_item_t* item) {
  if (!item->enabled) {
    return false;
  }
  switch (item->type) {
    case MENU_ITEM_TEXT:
      return item->action != NULL || item->submenu != NULL;
    case MENU_ITEM_SLIDER:
      return item->slider_action != NULL;
    case MENU_ITEM_SEPARATOR:
      break;
  }
  return false;
}

// Change the selected item and notify the new item. The callback must not destroy the menu.
static void menu_set_selected_index(menu_t* self, int index) {
  if (self->selected_index == index) {
    return;
  }
  self->selected_index = index;
  if (index < 0 || self->items == NULL || index >= self->items->size) {
    return;
  }
  const menu_item_t* item = &self->items->items[index];
  if (item->select_action != NULL && menu_item_is_selectable(item)) {
    item->select_action(self->widget, item->user_data);
  }
}

// Invoke the action of a menu item and report what the menu should do afterwards.
//
// Note: The action may destroy the menu (e.g. by opening a dialog), so do not touch `self` after
// the action has been invoked.
static menu_activation_t menu_activate_item(menu_t* self, const menu_item_t* item) {
  if (item->type != MENU_ITEM_TEXT) {
    return MENU_ACTIVATION_NONE;
  }
  if (item->submenu != NULL) {
    const int index = (int)(item - self->items->items);
    return menu_enter_submenu(self, index);
  }
  if (item->action == NULL) {
    return MENU_ACTIVATION_NONE;
  }
  const menu_item_behavior_t behavior = item->behavior;
  const menu_action_t action = item->action;
  void* user_data = item->user_data;
  widget_t* widget = self->widget;

  // Note: With MENU_ITEM_BEHAVIOR_STAY_OPEN the items are re-queried on the next frame (see
  // menu_refresh_items()), so toggles and checked items reflect the new state immediately.
  action(widget, user_data);

  return (behavior == MENU_ITEM_BEHAVIOR_STAY_OPEN) ? MENU_ACTIVATION_STAY_OPEN
                                                    : MENU_ACTIVATION_CLOSE;
}

// Return the symbol mask to render for a menu item, or NULL if it has no (usable) symbol.
static const mask_t* menu_symbol_mask(const menu_item_t* item, const mask_t* const* symbol_masks) {
  if (item->symbol == MENU_SYMBOL_NONE || symbol_masks == NULL) {
    return NULL;
  }
  return symbol_masks[item->symbol];
}

static bool menu_item_has_icon(const menu_item_t* item) {
  return item->type == MENU_ITEM_TEXT && item->show_icon;
}

// The custom content is only shown on the top level (not in submenus).
static int menu_content_width(const menu_t* self) {
  return self->submenu_depth == 0 ? self->content_width : 0;
}

static int menu_content_height(const menu_t* self) {
  return self->submenu_depth == 0 ? self->content_height : 0;
}

// Return the index of the menu item at the given y-coordinate (relative to the menu content), or
// -1 if the position is outside the item area.
static int menu_item_index_at_pos(const menu_t* self, int y) {
  const int items_y = self->pad_y + menu_content_height(self);
  if (y < items_y) {
    return -1;
  }
  int index = (y - items_y) / self->item_height;
  if (index < 0 || index >= self->items->size) {
    return -1;
  }
  return index;
}

// Width of the slider of a slider item. The slider fills the row, from pad_x.
static int menu_slider_width(const menu_t* self) {
  return self->frame.width - (2 * self->pad_x);
}

// Get the value of a slider item at the pointer x-coordinate.
static int menu_slider_value_at(const menu_t* self, const menu_item_t* item, int x) {
  return slider_value_at(
      self->slider, self->pad_x, menu_slider_width(self), x, item->min_value, item->max_value);
}

// Set the value of a slider item (clamped to its range) by invoking its action. The value is also
// stored in the item right away, so that further changes within the same frame (e.g. several
// wheel steps) build on it; the widget reports the actual value on the next frame.
//
// Note: The action may destroy the menu, so do not touch `self` after the action has been
// invoked.
static bool menu_set_slider_value(menu_t* self, menu_item_t* item, int value) {
  if (item->type != MENU_ITEM_SLIDER || !menu_item_is_selectable(item)) {
    return false;
  }
  if (value < item->min_value) {
    value = item->min_value;
  } else if (value > item->max_value) {
    value = item->max_value;
  }
  if (value == item->value) {
    return false;
  }
  item->value = value;
  item->slider_action(self->widget, item->user_data, value);
  return true;
}

// Check whether the custom content has focusable elements.
static bool menu_content_focusable(const menu_t* self) {
  if (self->submenu_depth > 0) {
    return false;
  }
  const menu_content_t* content = self->widget->menu_content;
  return content != NULL && content->focus != NULL && content->activate != NULL;
}

// Remove the keyboard focus from the custom content (if it has it).
static void menu_blur_content(menu_t* self) {
  if (self->content_focused) {
    self->content_focused = false;
    (void)self->widget->menu_content->focus(self->widget, 0);
  }
}

// Check if a position (relative to the menu content) is inside the custom content area.
static bool menu_pos_in_content(const menu_t* self, int x, int y) {
  if (self->submenu_depth > 0 || self->widget->menu_content == NULL || !self->mouse_inside) {
    return false;
  }
  return x >= self->pad_x && x < self->frame.width - self->pad_x && y >= self->pad_y &&
         y < self->pad_y + self->content_height;
}

static menu_layout_t menu_compute_layout(text_renderer_t* txt,
                                         const slider_t* slider,
                                         const menu_items_t* items,
                                         const mask_t* const* symbol_masks,
                                         int icon_size,
                                         int content_width,
                                         int content_height) {
  int font_size = text_renderer_font_size(txt);
  int item_height = calc_menu_item_height(font_size);
  int pad_x = (item_height * 2) / 3;
  int pad_y = item_height / 3;

  // Determine the width of the (left-aligned) icon column. The column is reserved for every text
  // item as soon as any item has an icon, so that the captions stay aligned.
  bool has_icons = false;
  for (int i = 0; i < items->size; i++) {
    if (menu_item_has_icon(&items->items[i])) {
      has_icons = true;
      break;
    }
  }
  has_icons = has_icons && icon_size > 0;
  int icon_w = has_icons ? icon_size : 0;
  int icon_gap = has_icons ? item_height / 3 : 0;

  // Determine the width of the (right-aligned) symbol column.
  int symbol_w = 0;
  for (int i = 0; i < items->size; i++) {
    const mask_t* mask = menu_symbol_mask(&items->items[i], symbol_masks);
    if (mask != NULL && mask->width > symbol_w) {
      symbol_w = mask->width;
    }
  }
  int symbol_gap = (symbol_w > 0) ? item_height / 4 : 0;

  int max_item_w = content_width;
  for (int i = 0; i < items->size; i++) {
    const menu_item_t* item = &items->items[i];
    int w = 0;
    if (item->type == MENU_ITEM_SLIDER) {
      w = slider_min_width(slider);
    } else {
      w = text_renderer_measure_string(txt, item->caption != NULL ? item->caption : "");
      if (has_icons) {
        w += icon_gap + icon_w;
      }
      if (menu_symbol_mask(item, symbol_masks) != NULL) {
        w += symbol_gap + symbol_w;
      }
    }
    if (w > max_item_w) {
      max_item_w = w;
    }
  }

  return (menu_layout_t){
      .font_size = font_size,
      .item_height = item_height,
      .pad_x = pad_x,
      .pad_y = pad_y,
      .icon_w = icon_w,
      .icon_gap = icon_gap,
      .has_icons = has_icons,
      .symbol_w = symbol_w,
      .symbol_gap = symbol_gap,
      .menu_width = max_item_w + (2 * pad_x),
      .menu_height = content_height + (items->size * item_height) + (2 * pad_y),
  };
}

// Re-layout the current menu items and resize the menu surface if necessary.
static void menu_apply_layout(menu_t* self, bool recenter) {
  menu_layout_t layout = menu_compute_layout(self->txt,
                                             self->slider,
                                             self->items,
                                             self->symbol_masks,
                                             icon_cache_pixel_size(self->icons),
                                             menu_content_width(self),
                                             menu_content_height(self));
  int logical_w = 0;
  int logical_h = 0;
  if (!popup_frame_set_content_size_aligned(
          &self->frame, layout.menu_width, layout.menu_height, &logical_w, &logical_h)) {
    return;
  }

  const int margin = calc_menu_margin(self->cfg, layout.item_height);
  int menu_x = self->x;
  if (recenter) {
    // Keep the menu centered on the widget, clamped to the output (with a margin when detached).
    menu_x = (self->widget->x1 + self->widget->x2 - self->frame.width) / 2;
  }
  menu_x = menu_clamp_x(menu_x, self->frame.width, self->output_width, margin);

  self->x = menu_x;
  self->logical_width = logical_w;
  self->logical_height = logical_h;
  zwlr_layer_surface_v1_set_size(self->layer, (uint32_t)logical_w, (uint32_t)logical_h);
  menu_apply_margin(self, margin);
  self->resize_pending = true;
}

// Open the submenu of the item at the given index.
static menu_activation_t menu_enter_submenu(menu_t* self, int index) {
  if (index < 0 || index >= self->items->size || self->submenu_depth >= MENU_MAX_SUBMENU_DEPTH) {
    return MENU_ACTIVATION_NONE;
  }
  const menu_item_t* item = &self->items->items[index];
  if (item->submenu == NULL) {
    return MENU_ACTIVATION_NONE;
  }

  menu_blur_content(self);
  self->submenu_parents[self->submenu_depth] = self->items;
  self->submenu_selections[self->submenu_depth] = self->selected_index;
  ++self->submenu_depth;
  self->items = item->submenu;
  self->selected_index = -1;
  self->keyboard_selection = false;
  self->drag_index = -1;
  menu_apply_layout(self, false);
  return MENU_ACTIVATION_STAY_OPEN;
}

bool menu_back(menu_t* self) {
  if (self == NULL || self->submenu_depth <= 0) {
    return false;
  }

  --self->submenu_depth;
  self->items = self->submenu_parents[self->submenu_depth];
  self->selected_index = self->submenu_selections[self->submenu_depth];
  self->keyboard_selection = false;
  self->drag_index = -1;
  menu_apply_layout(self, false);
  return true;
}

// Compute a hash of the menu items (everything that the layout and rendering depend on).
static uint64_t menu_items_hash(const menu_items_t* items) {
  uint64_t h = hash_combine_int(0, items->size);
  for (int i = 0; i < items->size; ++i) {
    const menu_item_t* item = &items->items[i];
    h = hash_combine_int(h, item->type);
    h = hash_combine_str(h, item->caption != NULL ? item->caption : "");
    h = hash_combine_str(h, item->icon != NULL ? item->icon : "");
    h = hash_combine_bool(h, item->show_icon);
    h = hash_combine_bool(h, item->enabled);
    h = hash_combine_int(h, item->symbol);
    h = hash_combine_bool(h, item->action != NULL);
    if (item->submenu != NULL) {
      h = hash_combine64(h, menu_items_hash(item->submenu));
    } else {
      h = hash_combine_int(h, 0);
    }
    if (item->type == MENU_ITEM_SLIDER) {
      h = hash_combine_bool(h, item->slider_action != NULL);
      h = hash_combine_int(h, item->value);
      h = hash_combine_int(h, item->min_value);
      h = hash_combine_int(h, item->max_value);
      h = hash_combine_int(h, item->step);
    }
  }
  return h;
}

// Re-query the widget for menu items and re-layout the menu if they changed. Called once per
// frame while the menu is open, so that the items follow the widget state (e.g. enabled flags,
// toggles) without delay. Widgets build their items from cached state and throttle any expensive
// refresh themselves, so this is cheap.
static void menu_refresh_items(menu_t* self) {
  if (self->widget == NULL || self->widget->get_menu_items == NULL) {
    return;
  }

  const menu_items_t* items = self->widget->get_menu_items(self->widget);
  if (items == NULL) {
    return;
  }

  // A new root menu replaces an open submenu.
  const bool root_changed = items != self->root_items;
  if (root_changed) {
    self->root_items = items;
    self->submenu_depth = 0;
    self->items = items;
    self->selected_index = -1;
    self->keyboard_selection = false;
  }

  const uint64_t hash = menu_items_hash(self->root_items);
  if (!root_changed && hash == self->items_hash) {
    return;
  }
  self->items_hash = hash;

  // A slider drag ends if the dragged item is gone.
  if (self->drag_index >= self->items->size ||
      (self->drag_index >= 0 && self->items->items[self->drag_index].type != MENU_ITEM_SLIDER)) {
    self->drag_index = -1;
  }

  // Keep a pointer selection in sync with the pointer, since the item under the pointer may have
  // changed (e.g. after the list was re-sorted). A keyboard selection is kept as long as it is
  // still valid. A dragged slider stays selected.
  if (self->drag_index >= 0) {
    menu_set_selected_index(self, self->drag_index);
  } else if (self->mouse_inside && !self->keyboard_selection) {
    menu_set_selected_index(self, menu_item_index_at_pos(self, self->mouse_y));
  } else if (self->selected_index >= self->items->size ||
             (self->selected_index >= 0 &&
              !menu_item_is_selectable(&self->items->items[self->selected_index]))) {
    menu_set_selected_index(self, -1);
  }

  menu_apply_layout(self, true);
}

// Compute a hash of everything that the menu rendering depends on.
static uint64_t menu_visual_hash(const menu_t* self) {
  uint64_t h = hash_combine_int(0, self->frame.width);
  h = hash_combine_int(h, self->frame.height);
  h = hash_combine_int(h, self->selected_index);

  // Menu items.
  h = hash_combine64(h, self->items_hash);
  h = hash_combine64(h, menu_items_hash(self->items));
  h = hash_combine_int(h, self->submenu_depth);

  // Custom content (if any), including its pointer hover state.
  const menu_content_t* content = self->widget->menu_content;
  if (content != NULL && self->submenu_depth == 0) {
    int content_mouse_x = -1;
    int content_mouse_y = -1;
    if (menu_pos_in_content(self, self->mouse_x, self->mouse_y)) {
      content_mouse_x = self->mouse_x - self->pad_x;
      content_mouse_y = self->mouse_y - self->pad_y;
    }
    if (content->visual_hash != NULL) {
      h = hash_combine64(h, content->visual_hash(self->widget, content_mouse_x, content_mouse_y));
    } else {
      h = hash_combine_int(h, content_mouse_x);
      h = hash_combine_int(h, content_mouse_y);
    }
  }

  return h;
}

//-------------------------------------------------------------------------------------------------
// Frame callback.
//-------------------------------------------------------------------------------------------------

static void menu_render(menu_t* self);

static void menu_frame_callback(void* data, struct wl_callback* cb, uint32_t time) {
  (void)time;

  menu_t* self = (menu_t*)data;

  wl_callback_destroy(cb);
  self->frame_callback = NULL;

  menu_render(self);
}

static const struct wl_callback_listener menu_frame_listener = {
    .done = &menu_frame_callback,
};

static void menu_render(menu_t* self) {
  if (self == NULL || !self->configured) {
    return;
  }

  if (self->frame_callback != NULL) {
    return;
  }

  // Let the menu items follow the widget state (re-layouts and redraws only if they changed).
  menu_refresh_items(self);

  // Only re-draw the menu if its visual state differs from the last drawn frame. If a resize was
  // requested, wait for the new configure before drawing.
  const uint64_t hash = menu_visual_hash(self);
  if (!self->resize_pending && ((self->shm_pool == NULL) || (hash != self->last_drawn_hash))) {
    const int buf_width = self->frame.surface_width;
    const int buf_height = self->frame.surface_height;

    if (self->shm_pool == NULL || self->pool_width != buf_width ||
        self->pool_height != buf_height) {
      shm_pool_destroy(self->shm_pool);
      self->shm_pool = shm_pool_create(self->shm, buf_width, buf_height);
      self->pool_width = buf_width;
      self->pool_height = buf_height;
    }

    shm_buffer_t* buf = shm_pool_acquire(self->shm_pool, (uintptr_t)self);
    if (buf != NULL) {
      if (self->viewport != NULL && self->logical_width > 0 && self->logical_height > 0) {
        wp_viewport_set_destination(self->viewport, self->logical_width, self->logical_height);
      }
      wl_surface_attach(self->surf, buf->wl_buf, 0, 0);

      // Render the menu into the content area, inside the shadow.
      image_t view = popup_frame_content(&self->frame, buf->img);

      // Fill background with vertical gradient.
      gfx_fill_vertical_gradient(
          &view, self->cfg->popup_color_bg_top, self->cfg->popup_color_bg_bottom);

      // Compute dimensions.
      menu_layout_t layout = menu_compute_layout(self->txt,
                                                 self->slider,
                                                 self->items,
                                                 self->symbol_masks,
                                                 icon_cache_pixel_size(self->icons),
                                                 menu_content_width(self),
                                                 menu_content_height(self));
      int text_y_base = (layout.item_height * 4 + layout.font_size * 3) / 8;

      // Draw the custom content (if any).
      const menu_content_t* content = self->widget->menu_content;
      if (content != NULL && self->submenu_depth == 0) {
        int content_mouse_x = -1;
        int content_mouse_y = -1;
        if (menu_pos_in_content(self, self->mouse_x, self->mouse_y)) {
          content_mouse_x = self->mouse_x - layout.pad_x;
          content_mouse_y = self->mouse_y - layout.pad_y;
        }
        content->draw(self->widget,
                      &view,
                      self->txt,
                      layout.pad_x,
                      layout.pad_y,
                      self->frame.width - (2 * layout.pad_x),
                      content_mouse_x,
                      content_mouse_y);
      }

      // Draw menu items.
      for (int i = 0; i < self->items->size; i++) {
        int y = layout.pad_y + menu_content_height(self) + (i * layout.item_height);
        menu_item_t* item = &self->items->items[i];

        // Highlight the selected item. The selection follows the pointer, and can also be moved
        // with the keyboard.
        bool selected = (self->selected_index == i);
        if (menu_item_is_selectable(item) && selected) {
          gfx_blend_rect(
              &view, 0, y, self->frame.width, layout.item_height, self->cfg->popup_color_focus);
        }

        if (item->type == MENU_ITEM_SEPARATOR) {
          // Draw a separator line.
          int sep_x = layout.pad_x;
          int sep_y = y + ((layout.item_height + 1) / 2);
          int sep_w = self->frame.width - (sep_x * 2);
          color_t sep_color =
              color_mean(self->cfg->popup_color_fg, self->cfg->popup_color_bg_bottom);
          gfx_blend_rect(&view, sep_x, sep_y, sep_w, 1, sep_color);
          continue;
        }

        // Disabled items are drawn dimmed.
        const color_t dim_color =
            color_mean(self->cfg->popup_color_fg, self->cfg->popup_color_bg_bottom);
        const color_t item_color = item->enabled ? self->cfg->popup_color_fg : dim_color;

        if (item->type == MENU_ITEM_SLIDER) {
          slider_draw(self->slider,
                      &view,
                      layout.pad_x,
                      y,
                      menu_slider_width(self),
                      item->value,
                      item->min_value,
                      item->max_value,
                      item_color,
                      dim_color);
        } else {
          // Draw the icon (left-aligned), if any. Icons are centered in the reserved column.
          if (layout.has_icons && menu_item_has_icon(item) && self->icons != NULL) {
            const image_t* icon = icon_cache_get(self->icons, item->icon);
            if (icon != NULL) {
              int icon_x = layout.pad_x + ((layout.icon_w - icon->width) / 2);
              int icon_y = y + ((layout.item_height - icon->height) / 2);
              gfx_draw_image(&view, icon_x, icon_y, icon);
            }
          }

          // Draw the symbol (right-aligned), if any.
          int content_right = self->frame.width - layout.pad_x;
          const mask_t* symbol = menu_symbol_mask(item, self->symbol_masks);
          if (symbol != NULL) {
            int symbol_x = content_right - symbol->width;
            int symbol_y = y + ((layout.item_height - symbol->height) / 2);
            gfx_draw_mask(&view, symbol_x, symbol_y, symbol, item_color);
            content_right = symbol_x - layout.symbol_gap;
          }

          // Draw the caption text.
          enum text_direction_t dir = primary_text_dir(item->caption);
          enum text_anchor_t anchor = (dir == TEXT_DIR_RTL) ? TEXT_ANCHOR_RIGHT : TEXT_ANCHOR_LEFT;
          int caption_x = (anchor == TEXT_ANCHOR_RIGHT)
                              ? content_right
                              : layout.pad_x + layout.icon_w + layout.icon_gap;
          text_renderer_draw_string(self->txt,
                                    &view,
                                    item->caption != NULL ? item->caption : "",
                                    caption_x,
                                    text_y_base + y,
                                    item_color,
                                    anchor,
                                    NULL,
                                    NULL);
        }
      }

      // Round the corners and draw the shadow.
      popup_frame_finish(&self->frame, buf->img);

      wl_surface_damage_buffer(self->surf, 0, 0, buf_width, buf_height);
      self->last_drawn_hash = hash;
      self->mapped = true;
    }
  }

  // Request another frame callback. An unmapped surface never gets one, so before the first buffer
  // has been attached (e.g. if the items changed before the first draw, and a resize is pending)
  // we are called again by the next configure instead.
  if (self->mapped) {
    self->frame_callback = wl_surface_frame(self->surf);
    wl_callback_add_listener(self->frame_callback, &menu_frame_listener, self);
  }

  // We need to commit the surface in order to get new frame callbacks.
  wl_surface_commit(self->surf);
}

//-------------------------------------------------------------------------------------------------
// Layer-surface callbacks.
//-------------------------------------------------------------------------------------------------

static void menu_layer_surface_configure(void* data,
                                         struct zwlr_layer_surface_v1* surface,
                                         uint32_t serial,
                                         uint32_t w,
                                         uint32_t h) {
  menu_t* self = (menu_t*)data;
  zwlr_layer_surface_v1_ack_configure(surface, serial);

  // Only the menu content takes pointer input, not the shadow.
  self->logical_width = (int)w;
  self->logical_height = (int)h;
  popup_frame_set_logical_surface_size(&self->frame, (int)w, (int)h);
  popup_frame_set_input_region(&self->frame, self->compositor, self->surf, true);

  self->configured = true;
  self->resize_pending = false;

  menu_render(self);
}

static void menu_layer_surface_closed(void* data, struct zwlr_layer_surface_v1* surface) {
  (void)surface;
  menu_t* self = (menu_t*)data;
  self->configured = false;
}

static const struct zwlr_layer_surface_v1_listener menu_layer_surface_listener = {
    .configure = &menu_layer_surface_configure,
    .closed = &menu_layer_surface_closed,
};

//-------------------------------------------------------------------------------------------------
// Public API.
//-------------------------------------------------------------------------------------------------

menu_t* menu_create(struct wl_compositor* compositor,
                    struct zwlr_layer_shell_v1* layer_shell,
                    struct wp_viewporter* viewporter,
                    struct wl_output* output,
                    struct wl_shm* shm,
                    widget_t* widget,
                    int output_width,
                    int scale_120,
                    text_renderer_t* txt,
                    box_shadow_t* shadow,
                    const config_t* cfg,
                    const mask_t* const* symbol_masks,
                    icon_cache_t* icons) {
  if (compositor == NULL || layer_shell == NULL || viewporter == NULL || txt == NULL ||
      cfg == NULL || widget == NULL || widget->get_menu_items == NULL) {
    return NULL;
  }

  const menu_items_t* items = widget->get_menu_items(widget);
  if (items == NULL) {
    return NULL;
  }

  scale_120 = wayland_scale_normalize(scale_120);
  const int output_buf_width = wayland_scale_to_buffer(output_width, scale_120);

  // Start the custom content (if any) from its initial state.
  int content_width = 0;
  int content_height = 0;
  if (widget->menu_content != NULL) {
    widget->menu_content->reset(widget);
    widget->menu_content->measure(widget, txt, &content_width, &content_height);
  }

  // All slider items share one slider object.
  slider_t* slider = slider_create(calc_menu_item_height(text_renderer_font_size(txt)));
  if (slider == NULL) {
    return NULL;
  }

  menu_layout_t layout = menu_compute_layout(txt,
                                             slider,
                                             items,
                                             symbol_masks,
                                             icon_cache_pixel_size(icons),
                                             content_width,
                                             content_height);

  menu_t* self = (menu_t*)malloc(sizeof(menu_t));
  if (self == NULL) {
    slider_destroy(slider);
    return NULL;
  }

  *self = (menu_t){
      .compositor = compositor,
      .layer_shell = layer_shell,
      .output = output,
      .shm = shm,
      .output_width = output_buf_width,
      .txt = txt,
      .cfg = cfg,
      .root_items = items,
      .items = items,
      .items_hash = menu_items_hash(items),
      .symbol_masks = symbol_masks,
      .icons = icons,
      .widget = widget,
      .item_height = layout.item_height,
      .pad_x = layout.pad_x,
      .pad_y = layout.pad_y,
      .content_width = content_width,
      .content_height = content_height,
      .scale_120 = scale_120,
      .configured = false,
      .selected_index = -1,
      .drag_index = -1,
      .slider = slider,
  };
  popup_frame_init(&self->frame, shadow, menu_corner_flags(cfg));
  popup_frame_set_scale(&self->frame, scale_120);
  int logical_w = 0;
  int logical_h = 0;
  (void)popup_frame_set_content_size_aligned(
      &self->frame, layout.menu_width, layout.menu_height, &logical_w, &logical_h);
  self->logical_width = logical_w;
  self->logical_height = logical_h;

  // Center the menu on the widget, clamped to the output (with a margin when detached).
  const int margin = calc_menu_margin(cfg, layout.item_height);
  int menu_x = (widget->x1 + widget->x2 - self->frame.width) / 2;
  menu_x = menu_clamp_x(menu_x, self->frame.width, output_buf_width, margin);
  self->x = menu_x;

  struct wl_surface* surf = wl_compositor_create_surface(compositor);
  if (surf == NULL) {
    slider_destroy(self->slider);
    free(self);
    return NULL;
  }

  struct wp_viewport* viewport = wp_viewporter_get_viewport(viewporter, surf);
  if (viewport == NULL) {
    wl_surface_destroy(surf);
    slider_destroy(self->slider);
    free(self);
    return NULL;
  }

  struct zwlr_layer_surface_v1* layer = zwlr_layer_shell_v1_get_layer_surface(
      layer_shell, surf, output, ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY, "minibar-menu");
  if (layer == NULL) {
    wp_viewport_destroy(viewport);
    wl_surface_destroy(surf);
    slider_destroy(self->slider);
    free(self);
    return NULL;
  }

  self->surf = surf;
  self->viewport = viewport;
  self->layer = layer;

  // Open the menu next to the bar (the compositor keeps it clear of the bar's exclusive zone).
  const uint32_t edge = cfg->bar_position == BAR_POSITION_BOTTOM
                            ? ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM
                            : ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP;
  zwlr_layer_surface_v1_set_anchor(layer, edge | ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT);
  menu_apply_margin(self, margin);
  zwlr_layer_surface_v1_set_size(layer, (uint32_t)logical_w, (uint32_t)logical_h);
  zwlr_layer_surface_v1_set_exclusive_zone(layer, 0);

  // Take keyboard focus while the menu is open, so that the menu can be navigated with the
  // keyboard. Focus is released again when the menu surface is destroyed.
  zwlr_layer_surface_v1_set_keyboard_interactivity(
      layer, ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_EXCLUSIVE);

  zwlr_layer_surface_v1_add_listener(layer, &menu_layer_surface_listener, self);
  wl_surface_commit(surf);

  return self;
}

void menu_destroy(menu_t* self) {
  if (self == NULL) {
    return;
  }

  if (self->frame_callback != NULL) {
    wl_callback_destroy(self->frame_callback);
    self->frame_callback = NULL;
  }

  if (self->shm_pool != NULL) {
    shm_pool_destroy(self->shm_pool);
    self->shm_pool = NULL;
  }

  if (self->layer != NULL) {
    zwlr_layer_surface_v1_destroy(self->layer);
    self->layer = NULL;
  }
  if (self->viewport != NULL) {
    wp_viewport_destroy(self->viewport);
    self->viewport = NULL;
  }
  if (self->surf != NULL) {
    wl_surface_destroy(self->surf);
    self->surf = NULL;
  }

  slider_destroy(self->slider);
  free(self);
}

widget_t* menu_get_widget(menu_t* self) {
  return self != NULL ? self->widget : NULL;
}

struct wl_surface* menu_get_surface(menu_t* self) {
  return self != NULL ? self->surf : NULL;
}

void menu_pointer_enter(menu_t* self, double x, double y) {
  if (self == NULL) {
    return;
  }
  int bx = wayland_scale_double_to_buffer(x, self->scale_120);
  int by = wayland_scale_double_to_buffer(y, self->scale_120);
  popup_frame_to_content(&self->frame, &bx, &by);
  self->mouse_x = bx;
  self->mouse_y = by;
  self->mouse_inside = true;
  // A slider drag cannot survive the pointer leaving the menu (the button release went elsewhere).
  self->drag_index = -1;
  menu_blur_content(self);
  // The item under the pointer becomes the selection, so that keyboard navigation continues from
  // the hovered position.
  menu_set_selected_index(self, menu_item_index_at_pos(self, by));
  self->keyboard_selection = false;
}

void menu_pointer_leave(menu_t* self) {
  if (self == NULL) {
    return;
  }
  // Do not leave a hover highlight behind (a dragged slider stays selected until the button is
  // released).
  self->mouse_inside = false;
  if (self->drag_index < 0) {
    menu_set_selected_index(self, -1);
  }
}

void menu_pointer_move(menu_t* self, double x, double y) {
  if (self == NULL) {
    return;
  }
  int bx = wayland_scale_double_to_buffer(x, self->scale_120);
  int by = wayland_scale_double_to_buffer(y, self->scale_120);
  popup_frame_to_content(&self->frame, &bx, &by);

  // While a slider is being dragged the pointer position sets its value (the pointer may leave
  // the slider, or even the menu, without ending the drag).
  if (self->drag_index >= 0) {
    self->keyboard_selection = false;
    self->mouse_x = bx;
    self->mouse_y = by;
    self->mouse_inside = true;
    menu_set_selected_index(self, self->drag_index);
    menu_item_t* item = &self->items->items[self->drag_index];
    (void)menu_set_slider_value(self, item, menu_slider_value_at(self, item, bx));
    return;
  }

  // Only an actual pointer movement takes the selection back from the keyboard.
  if (self->keyboard_selection && self->mouse_inside && bx == self->mouse_x &&
      by == self->mouse_y) {
    return;
  }
  self->keyboard_selection = false;
  self->mouse_x = bx;
  self->mouse_y = by;
  self->mouse_inside = true;
  menu_blur_content(self);
  // The item under the pointer becomes the selection, so that keyboard navigation continues from
  // the hovered position.
  menu_set_selected_index(self, menu_item_index_at_pos(self, by));
}

// Handle a left button press on a slider item: the knob moves to the pointer and a drag starts.
static menu_activation_t menu_slider_click(menu_t* self, int index) {
  menu_item_t* item = &self->items->items[index];
  if (!menu_item_is_selectable(item)) {
    return MENU_ACTIVATION_NONE;
  }
  self->drag_index = index;
  (void)menu_set_slider_value(self, item, menu_slider_value_at(self, item, self->mouse_x));
  return MENU_ACTIVATION_STAY_OPEN;
}

menu_activation_t menu_pointer_click(menu_t* self, enum mouse_button_t button, bool press) {
  if (self == NULL || button != MOUSE_BTN_LEFT) {
    return MENU_ACTIVATION_NONE;
  }

  // Releasing the button ends a slider drag.
  if (!press) {
    self->drag_index = -1;
    return MENU_ACTIVATION_NONE;
  }

  // Let the custom content handle clicks inside its area.
  //
  // Note: The click may destroy the menu, so do not touch `self` afterwards.
  if (menu_pos_in_content(self, self->mouse_x, self->mouse_y)) {
    return self->widget->menu_content->click(
               self->widget, self->mouse_x - self->pad_x, self->mouse_y - self->pad_y)
               ? MENU_ACTIVATION_CLOSE
               : MENU_ACTIVATION_NONE;
  }

  // Determine which item was clicked and dispatch its action.
  int item_idx = menu_item_index_at_pos(self, self->mouse_y);
  if (item_idx >= 0) {
    menu_item_t* item = &self->items->items[item_idx];
    if (item->type == MENU_ITEM_SLIDER) {
      return menu_slider_click(self, item_idx);
    }
    if (menu_item_is_selectable(item)) {
      return menu_activate_item(self, item);
    }
  }
  return MENU_ACTIVATION_NONE;
}

void menu_pointer_scroll(menu_t* self, int steps) {
  if (self == NULL || !self->mouse_inside || steps == 0) {
    return;
  }

  // Scrolling over the custom content navigates it: up goes to the next page, down to the previous.
  if (menu_pos_in_content(self, self->mouse_x, self->mouse_y)) {
    const enum menu_content_nav_t nav = (steps < 0) ? MENU_CONTENT_NAV_PREV : MENU_CONTENT_NAV_NEXT;
    for (int i = abs(steps); i > 0; --i) {
      self->widget->menu_content->navigate(self->widget, nav);
    }
    return;
  }

  const int item_idx = menu_item_index_at_pos(self, self->mouse_y);
  if (item_idx < 0) {
    return;
  }
  menu_item_t* item = &self->items->items[item_idx];
  if (item->type == MENU_ITEM_SLIDER) {
    (void)menu_set_slider_value(self, item, item->value + (steps * item->step));
  }
}

void menu_key_up(menu_t* self) {
  if (self == NULL) {
    return;
  }

  // Within the custom content, the content moves the focus (and keeps it at its first element).
  if (self->content_focused) {
    (void)self->widget->menu_content->focus(self->widget, -1);
    return;
  }

  // If nothing is selected yet, start past the end so that the last selectable item is selected.
  int start = self->selected_index < 0 ? self->items->size : self->selected_index;
  for (int i = start - 1; i >= 0; --i) {
    if (menu_item_is_selectable(&self->items->items[i])) {
      menu_set_selected_index(self, i);
      self->keyboard_selection = true;
      return;
    }
  }

  // Above the first item, the focus moves to the last element of the custom content.
  if (menu_content_focusable(self) && self->widget->menu_content->focus(self->widget, -1)) {
    self->content_focused = true;
    self->keyboard_selection = true;
    menu_set_selected_index(self, -1);
  }
}

void menu_key_down(menu_t* self) {
  if (self == NULL) {
    return;
  }

  // Within the custom content, the content moves the focus. Below its last element, the focus
  // moves to the first selectable item (if there is one).
  if (self->content_focused) {
    if (self->widget->menu_content->focus(self->widget, 1)) {
      return;
    }
    for (int i = 0; i < self->items->size; ++i) {
      if (menu_item_is_selectable(&self->items->items[i])) {
        menu_blur_content(self);
        menu_set_selected_index(self, i);
        self->keyboard_selection = true;
        return;
      }
    }
    return;
  }

  // If nothing is selected yet, the first element of the custom content gets the focus.
  if (self->selected_index < 0 && menu_content_focusable(self) &&
      self->widget->menu_content->focus(self->widget, 1)) {
    self->content_focused = true;
    self->keyboard_selection = true;
    return;
  }

  // If nothing is selected yet, start before the beginning so that the first selectable item is
  // selected.
  int start = self->selected_index < 0 ? -1 : self->selected_index;
  for (int i = start + 1; i < self->items->size; ++i) {
    if (menu_item_is_selectable(&self->items->items[i])) {
      menu_set_selected_index(self, i);
      self->keyboard_selection = true;
      return;
    }
  }
}

menu_activation_t menu_key_activate(menu_t* self) {
  if (self == NULL) {
    return MENU_ACTIVATION_NONE;
  }

  // Note: The activation may destroy the menu, so do not touch `self` afterwards.
  if (self->content_focused) {
    return self->widget->menu_content->activate(self->widget, false) ? MENU_ACTIVATION_CLOSE
                                                                     : MENU_ACTIVATION_STAY_OPEN;
  }
  if (self->selected_index < 0 || self->selected_index >= self->items->size) {
    return MENU_ACTIVATION_NONE;
  }

  // Sliders are operated with the left/right keys (see menu_key_adjust()); enter does nothing.
  menu_item_t* item = &self->items->items[self->selected_index];
  if (!menu_item_is_selectable(item) || item->type == MENU_ITEM_SLIDER) {
    return MENU_ACTIVATION_NONE;
  }

  return menu_activate_item(self, item);
}

menu_activation_t menu_key_delete(menu_t* self) {
  if (self == NULL || !self->content_focused) {
    return MENU_ACTIVATION_NONE;
  }
  // Note: The activation may destroy the menu, so do not touch `self` afterwards.
  return self->widget->menu_content->activate(self->widget, true) ? MENU_ACTIVATION_CLOSE
                                                                  : MENU_ACTIVATION_STAY_OPEN;
}

bool menu_key_adjust(menu_t* self, int direction) {
  if (self == NULL || self->selected_index < 0 || self->selected_index >= self->items->size) {
    return false;
  }
  menu_item_t* item = &self->items->items[self->selected_index];
  if (item->type != MENU_ITEM_SLIDER || !menu_item_is_selectable(item)) {
    return false;
  }
  (void)menu_set_slider_value(self, item, item->value + (direction * item->step));
  return true;
}

void menu_navigate(menu_t* self, enum menu_content_nav_t nav) {
  if (self == NULL || self->submenu_depth > 0 || self->widget->menu_content == NULL) {
    return;
  }
  self->widget->menu_content->navigate(self->widget, nav);
}
