//-------------------------------------------------------------------------------------------------
// Copyright (c) 2026 A S H (shadowash8)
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

#include <widgets/tray_widget.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include <base/hash_utils.h>
#include <base/time_utils.h>
#include <config/config.h>
#include <gfx/gfx.h>
#include <gfx/image.h>
#include <gfx/image_resample.h>
#include <icons/icon_cache.h>
#include <system/systray.h>
#include <ui/menu_items.h>
#include <ui/widget.h>

#define LOG_MODULE "tray_widget"
#define LOG_ENABLE_DBG 0
#include <base/log.h>

#define TRAY_PIXMAP_CACHE_SIZE (SYSTRAY_MAX_ITEMS * 2)

typedef struct {
  int item_id;
  int menu_id;
} tray_action_t;

typedef struct {
  int item_id;
  uint64_t icon_serial;
  int size;
  bool attention;
  bool used;
  image_t* image;
} tray_pixmap_cache_t;

typedef struct {
  widget_t base;

  systray_t* systray;

  icon_cache_t* icon_cache;
  int icon_size;

  tray_pixmap_cache_t pixmap_cache[TRAY_PIXMAP_CACHE_SIZE];

  // The menu snapshot that is currently owned by the widget. It is rebuilt when the menu is not
  // open, so that the menu's action data stays valid while it is shown.
  menu_items_t* menu_items;
  tray_action_t* actions;
  int num_actions;
  char** strings;
  int num_strings;
  int strings_capacity;
  int menu_built_item_id;
  int menu_item_index;
  bool menu_dirty;
  bool menu_open;

  // The positions of the drawn tray items, in bar coordinates. Indexed by service item index.
  int item_left[SYSTRAY_MAX_ITEMS];
  int item_right[SYSTRAY_MAX_ITEMS];
  int num_drawn_items;
} tray_widget_t;

//-------------------------------------------------------------------------------------------------
// Helpers.
//-------------------------------------------------------------------------------------------------

static void tray_widget_clear_snapshot(tray_widget_t* self) {
  menu_items_destroy(self->menu_items);
  self->menu_items = NULL;
  free(self->actions);
  self->actions = NULL;
  self->num_actions = 0;
  for (int i = 0; i < self->num_strings; ++i) {
    free(self->strings[i]);
  }
  free(self->strings);
  self->strings = NULL;
  self->num_strings = 0;
  self->strings_capacity = 0;
  self->menu_built_item_id = -1;
}

static const char* tray_widget_own_string(tray_widget_t* self, const char* str) {
  char* copy = strdup(str != NULL ? str : "");
  if (copy == NULL) {
    return NULL;
  }

  if (self->num_strings >= self->strings_capacity) {
    const int capacity = self->strings_capacity == 0 ? 16 : self->strings_capacity * 2;
    char** strings = (char**)realloc(self->strings, (size_t)capacity * sizeof(strings[0]));
    if (strings == NULL) {
      free(copy);
      return NULL;
    }
    self->strings = strings;
    self->strings_capacity = capacity;
  }
  self->strings[self->num_strings++] = copy;
  return copy;
}

static int tray_widget_find_item_index(const tray_widget_t* self, int item_id) {
  const systray_item_t* items = NULL;
  const int count = systray_get_items(self->systray, &items);
  for (int i = 0; i < count; ++i) {
    if (items[i].id == item_id) {
      return i;
    }
  }
  return -1;
}

// Find the tray item at the given x-coordinate (relative to the widget).
static int tray_widget_item_index_at_x(const tray_widget_t* self, int x) {
  if (x < 0) {
    return -1;
  }
  const int abs_x = self->base.x1 + x;
  for (int i = 0; i < self->num_drawn_items; ++i) {
    if (abs_x >= self->item_left[i] && abs_x < self->item_right[i]) {
      return i;
    }
  }
  return -1;
}

static int tray_menu_node_count(const systray_menu_item_t* items, int count) {
  int total = count;
  for (int i = 0; i < count; ++i) {
    total += tray_menu_node_count(items[i].children, items[i].num_children);
  }
  return total;
}

//-------------------------------------------------------------------------------------------------
// Menu snapshot.
//-------------------------------------------------------------------------------------------------

static void tray_widget_menu_action(widget_t* base, void* user_data);

static menu_items_t* tray_widget_build_menu(tray_widget_t* self,
                                            const systray_menu_item_t* items,
                                            int count,
                                            int item_id,
                                            tray_action_t* actions,
                                            int num_actions,
                                            int* next_action) {
  if (count <= 0) {
    return NULL;
  }

  menu_items_t* menu = menu_items_create(count);
  if (menu == NULL) {
    return NULL;
  }

  for (int i = 0; i < count; ++i) {
    const systray_menu_item_t* item = &items[i];
    if (item->separator) {
      menu_items_append(menu, "-", NULL, NULL, MENU_SYMBOL_NONE);
      continue;
    }

    const char* caption = tray_widget_own_string(self, item->label[0] != 0 ? item->label : " ");
    if (caption == NULL) {
      continue;
    }

    menu_items_t* submenu = NULL;
    if (item->has_submenu && item->num_children > 0) {
      submenu = tray_widget_build_menu(
          self, item->children, item->num_children, item_id, actions, num_actions, next_action);
    }

    const int index = menu->size;
    if (submenu != NULL) {
      menu_items_append_submenu(menu, caption, submenu);
    } else {
      tray_action_t* action = NULL;
      if (*next_action < num_actions) {
        action = &actions[*next_action];
        action->item_id = item_id;
        action->menu_id = item->id;
        ++*next_action;
      }
      menu_items_append(menu,
                        caption,
                        action != NULL ? tray_widget_menu_action : NULL,
                        action,
                        item->is_toggle ? (item->checked ? MENU_SYMBOL_CHECK : MENU_SYMBOL_BLANK)
                                        : MENU_SYMBOL_NONE);
    }
    if (menu->size <= index) {
      continue;
    }

    menu_items_set_enabled(menu, index, item->enabled);
    if (item->icon_name[0] != 0) {
      const char* icon = tray_widget_own_string(self, item->icon_name);
      if (icon != NULL) {
        menu_items_set_icon(menu, index, icon);
      }
    }
  }

  return menu;
}

static void tray_widget_build_snapshot(tray_widget_t* self, const systray_item_t* item) {
  tray_widget_clear_snapshot(self);

  const int total_nodes = tray_menu_node_count(item->menu_items, item->num_menu_items);
  if (total_nodes <= 0) {
    self->menu_built_item_id = item->id;
    return;
  }

  self->actions = (tray_action_t*)calloc((size_t)total_nodes, sizeof(tray_action_t));
  if (self->actions == NULL) {
    self->menu_built_item_id = item->id;
    return;
  }
  self->num_actions = total_nodes;

  int next_action = 0;
  self->menu_items = tray_widget_build_menu(self,
                                            item->menu_items,
                                            item->num_menu_items,
                                            item->id,
                                            self->actions,
                                            self->num_actions,
                                            &next_action);
  self->menu_built_item_id = item->id;
}

static void tray_widget_menu_action(widget_t* base, void* user_data) {
  tray_widget_t* self = (tray_widget_t*)base;
  tray_action_t* action = (tray_action_t*)user_data;
  if (action == NULL) {
    return;
  }
  const int index = tray_widget_find_item_index(self, action->item_id);
  if (index >= 0) {
    systray_menu_event(self->systray, index, action->menu_id);
  }
}

//-------------------------------------------------------------------------------------------------
// Icons.
//-------------------------------------------------------------------------------------------------

static void tray_widget_clear_icon_cache(tray_widget_t* self) {
  icon_cache_destroy(self->icon_cache);
  self->icon_cache = NULL;
  self->icon_size = 0;
}

static void tray_widget_clear_pixmap_cache(tray_widget_t* self) {
  for (int i = 0; i < TRAY_PIXMAP_CACHE_SIZE; ++i) {
    image_destroy(self->pixmap_cache[i].image);
    self->pixmap_cache[i] = (tray_pixmap_cache_t){0};
  }
}

static image_t* tray_widget_pixmap(tray_widget_t* self,
                                   const systray_item_t* item,
                                   bool attention,
                                   int size) {
  const int width = attention ? item->attention_icon_width : item->icon_width;
  const int height = attention ? item->attention_icon_height : item->icon_height;
  const uint8_t* pixels = attention ? item->attention_icon_pixels : item->icon_pixels;
  if (width <= 0 || height <= 0 || pixels == NULL) {
    return NULL;
  }

  tray_pixmap_cache_t* entry = NULL;
  for (int i = 0; i < TRAY_PIXMAP_CACHE_SIZE; ++i) {
    if (self->pixmap_cache[i].item_id == item->id && self->pixmap_cache[i].attention == attention) {
      entry = &self->pixmap_cache[i];
      break;
    }
  }

  if (entry == NULL) {
    for (int i = 0; i < TRAY_PIXMAP_CACHE_SIZE; ++i) {
      if (self->pixmap_cache[i].item_id == 0) {
        entry = &self->pixmap_cache[i];
        entry->item_id = item->id;
        entry->attention = attention;
        break;
      }
    }
  }
  if (entry == NULL) {
    return NULL;
  }

  entry->used = true;
  if (entry->image != NULL && entry->icon_serial == item->icon_serial && entry->size == size) {
    return entry->image;
  }

  image_destroy(entry->image);
  entry->image = NULL;
  entry->icon_serial = item->icon_serial;
  entry->size = size;

  image_t source = {
      .width = width,
      .height = height,
      .byte_stride = width * 4,
      .pixels = (uint8_t*)pixels,
      .pixels_are_owned = false,
  };
  entry->image = image_resample(&source, size, size);
  return entry->image;
}

static const image_t* tray_widget_item_icon(tray_widget_t* self,
                                            const systray_item_t* item,
                                            bool attention,
                                            int size) {
  image_t* pixmap = tray_widget_pixmap(self, item, attention, size);
  if (pixmap != NULL) {
    return pixmap;
  }

  const char* icon_name = attention ? item->attention_icon_name : item->icon_name;
  if (icon_name[0] == 0) {
    icon_name = item->icon_name;
  }

  if (self->icon_cache == NULL || self->icon_size != size) {
    tray_widget_clear_icon_cache(self);
    self->icon_cache = icon_cache_create(size, self->base.cfg->main_icon_theme);
    self->icon_size = size;
  }
  return icon_cache_get(self->icon_cache, icon_name);
}

//-------------------------------------------------------------------------------------------------
// Widget interface.
//-------------------------------------------------------------------------------------------------

static void tray_widget_destroy(widget_t* base) {
  tray_widget_t* self = (tray_widget_t*)base;
  if (self == NULL) {
    return;
  }

  systray_destroy(self->systray);
  tray_widget_clear_icon_cache(self);
  tray_widget_clear_pixmap_cache(self);
  tray_widget_clear_snapshot(self);
  free(self);
}

static void tray_widget_update(widget_t* base, uint64_t now_ms) {
  tray_widget_t* self = (tray_widget_t*)base;
  systray_update(self->systray, now_ms);
}

static uint64_t tray_widget_visual_hash(widget_t* base) {
  tray_widget_t* self = (tray_widget_t*)base;
  const systray_item_t* items = NULL;
  const int count = systray_get_items(self->systray, &items);

  uint64_t h = hash_combine_int(0, count);
  for (int i = 0; i < count; ++i) {
    h = hash_combine_int(h, items[i].id);
    h = hash_combine64(h, items[i].icon_serial);
    h = hash_combine_bool(h, items[i].needs_attention);
    h = hash_combine_bool(h, items[i].has_menu);
    h = hash_combine_bool(h, items[i].item_is_menu);
  }
  return h;
}

static bool tray_widget_draw(widget_t* base, image_t* img, int x_pos) {
  tray_widget_t* self = (tray_widget_t*)base;

  self->base.x1 = self->base.x2 = -1;
  self->base.has_menu = false;
  self->num_drawn_items = 0;

  for (int i = 0; i < TRAY_PIXMAP_CACHE_SIZE; ++i) {
    self->pixmap_cache[i].used = false;
  }

  const systray_item_t* items = NULL;
  const int count = systray_get_items(self->systray, &items);
  if (img == NULL || count <= 0) {
    return false;
  }

  const int icon_size = (img->height * 2) / 3;
  if (icon_size < 1) {
    return false;
  }
  const int gap = img->height / 4;
  const int icon_y = (img->height - icon_size) / 2;

  const int right = x_pos;
  int left = x_pos;
  bool any = false;

  for (int i = 0; i < count; ++i) {
    const systray_item_t* item = &items[i];
    const bool attention = item->needs_attention;
    const image_t* icon = tray_widget_item_icon(self, item, attention, icon_size);
    if (icon == NULL) {
      self->item_left[i] = 0;
      self->item_right[i] = 0;
      continue;
    }

    x_pos -= icon_size;
    gfx_draw_image(img, x_pos, icon_y, icon);
    self->item_left[i] = x_pos;
    self->item_right[i] = x_pos + icon_size;
    left = x_pos;
    any = true;
    x_pos -= gap;
  }

  // Evict pixmap cache entries that were not used in this frame.
  for (int i = 0; i < TRAY_PIXMAP_CACHE_SIZE; ++i) {
    tray_pixmap_cache_t* entry = &self->pixmap_cache[i];
    if (entry->item_id != 0 && !entry->used) {
      image_destroy(entry->image);
      *entry = (tray_pixmap_cache_t){0};
    }
  }

  if (!any) {
    return false;
  }

  self->base.x1 = left;
  self->base.x2 = right;
  self->num_drawn_items = count;
  for (int i = 0; i < count; ++i) {
    if (items[i].has_menu) {
      self->base.has_menu = true;
      break;
    }
  }
  return true;
}

static void tray_widget_on_selected(widget_t* base, bool selected) {
  tray_widget_t* self = (tray_widget_t*)base;
  if (!selected) {
    return;
  }
  const int index = tray_widget_item_index_at_x(self, base->mouse_x);
  if (index >= 0) {
    self->menu_item_index = index;
  }
}

static bool tray_widget_on_click(widget_t* base, enum mouse_button_t button, int x, int y) {
  (void)y;
  tray_widget_t* self = (tray_widget_t*)base;
  const int index = tray_widget_item_index_at_x(self, x);
  if (index < 0) {
    return false;
  }

  const systray_item_t* items = NULL;
  const int count = systray_get_items(self->systray, &items);
  if (index >= count) {
    return false;
  }
  const systray_item_t* item = &items[index];
  self->menu_item_index = index;

  if (button == MOUSE_BTN_LEFT) {
    if (item->item_is_menu) {
      if (item->has_menu) {
        self->menu_dirty = true;
        systray_request_menu(self->systray, index);
        return false;
      }
      systray_context_menu(self->systray, index);
      return true;
    }
    systray_activate(self->systray, index);
    return true;
  }

  if (button == MOUSE_BTN_MIDDLE) {
    systray_secondary_activate(self->systray, index);
    return true;
  }

  if (button == MOUSE_BTN_RIGHT) {
    self->menu_dirty = true;
    if (item->has_menu) {
      systray_request_menu(self->systray, index);
      return false;
    }
    systray_context_menu(self->systray, index);
    return true;
  }

  return false;
}

static void tray_widget_on_scroll(widget_t* base, int steps) {
  tray_widget_t* self = (tray_widget_t*)base;
  const int index = tray_widget_item_index_at_x(self, base->mouse_x);
  if (index >= 0) {
    systray_scroll(self->systray, index, steps, false);
  }
}

static const menu_items_t* tray_widget_get_menu_items(widget_t* base) {
  tray_widget_t* self = (tray_widget_t*)base;

  const systray_item_t* items = NULL;
  const int count = systray_get_items(self->systray, &items);
  if (count <= 0) {
    return NULL;
  }

  int index = self->menu_item_index;
  if (index < 0 || index >= count) {
    index = 0;
  }
  const systray_item_t* item = &items[index];
  if (!item->has_menu) {
    return NULL;
  }

  if (!self->menu_open &&
      (self->menu_items == NULL || self->menu_dirty || self->menu_built_item_id != item->id)) {
    tray_widget_build_snapshot(self, item);
  }
  return self->menu_items;
}

static void tray_widget_on_menu_open(widget_t* base) {
  tray_widget_t* self = (tray_widget_t*)base;
  self->menu_open = true;
  self->menu_dirty = false;
}

static void tray_widget_on_menu_closed(widget_t* base) {
  tray_widget_t* self = (tray_widget_t*)base;
  self->menu_open = false;
  self->menu_dirty = true;
}

static void tray_widget_reconfigure(widget_t* base) {
  tray_widget_t* self = (tray_widget_t*)base;
  tray_widget_clear_icon_cache(self);
  tray_widget_clear_pixmap_cache(self);
  tray_widget_clear_snapshot(self);
  self->menu_dirty = true;
}

//-------------------------------------------------------------------------------------------------
// Public API.
//-------------------------------------------------------------------------------------------------

widget_t* tray_widget_create(const config_t* cfg,
                             text_renderer_t* txt,
                             enum widget_cluster_t cluster) {
  tray_widget_t* self = (tray_widget_t*)calloc(1, sizeof(*self));
  if (self == NULL) {
    return NULL;
  }

  self->base = (widget_t){
      .destroy = tray_widget_destroy,
      .update = tray_widget_update,
      .draw = tray_widget_draw,
      .visual_hash = tray_widget_visual_hash,
      .on_selected = tray_widget_on_selected,
      .on_click = tray_widget_on_click,
      .on_scroll = tray_widget_on_scroll,
      .get_menu_items = tray_widget_get_menu_items,
      .on_menu_open = tray_widget_on_menu_open,
      .on_menu_closed = tray_widget_on_menu_closed,
      .reconfigure = tray_widget_reconfigure,
      .cfg = cfg,
      .txt = txt,
      .cluster = cluster,
      .mouse_x = -1,
      .mouse_y = -1,
  };
  self->menu_built_item_id = -1;
  self->menu_dirty = true;

  if (cfg->tray_enabled) {
    self->systray = systray_create();
    if (self->systray == NULL) {
      free(self);
      return NULL;
    }
  }

  LOG_INFO("tray widget created");

  return (widget_t*)self;
}
