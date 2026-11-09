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

#include <widgets/notify_widget.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <base/hash_utils.h>
#include <base/i18n.h>
#include <base/string_utils.h>
#include <config/config.h>
#include <gfx/gfx.h>
#include <gfx/icon_makers.h>
#include <gfx/image.h>
#include <gfx/mask.h>
#include <notify/notify_store.h>
#include <text/text_renderer.h>
#include <ui/menu_items.h>
#include <ui/widget.h>

#define LOG_MODULE "notify_widget"
#define LOG_ENABLE_DBG 0
#include <base/log.h>

#define MASK_HEIGHT_PERC 56   // Height of the bell (% of bar height).
#define ICON_SPACING_PERC 10  // Spacing between the bell and the count (% of bar height).

// Maximum length of a menu item caption (codepoints, excluding the ellipsis).
#define MAX_CAPTION_CHARS 60

// Maximum size of a menu item caption (bytes): up to 4 bytes per codepoint, plus the ellipsis.
#define CAPTION_SIZE ((MAX_CAPTION_CHARS * 4) + 4)

// Menu items: one per notification, a separator and "Clear all".
#define MAX_MENU_ITEMS (NOTIFY_STORE_CAPACITY + 2)

typedef struct {
  widget_t base;
  notify_store_t* store;
  uint32_t generation;  // Store generation when the widget was last updated.
  mask_t* mask;
  menu_items_t* menu_items;
  char captions[NOTIFY_STORE_CAPACITY][CAPTION_SIZE];
  uint32_t ids[NOTIFY_STORE_CAPACITY];  // Notification ids (user data of the menu items).
} notify_widget_t;

//-------------------------------------------------------------------------------------------------
// Menu.
//-------------------------------------------------------------------------------------------------

// Append text to a caption, replacing control characters (e.g. newlines) with spaces. Returns
// false if the caption is full (in which case an ellipsis has been appended).
static bool append_caption_text(char* dst, size_t* pos, int* chars, const char* text) {
  while (*text != 0) {
    if (*chars >= MAX_CAPTION_CHARS) {
      // U+2026 HORIZONTAL ELLIPSIS.
      dst[(*pos)++] = (char)0xe2;
      dst[(*pos)++] = (char)0x80;
      dst[(*pos)++] = (char)0xa6;
      return false;
    }
    const char* next = text;
    const uint32_t codepoint = utf8_decode(&next);
    if (codepoint < 0x20U || codepoint == 0x7fU) {
      dst[(*pos)++] = ' ';
    } else {
      const size_t len = (size_t)(next - text);
      memcpy(&dst[*pos], text, len);
      *pos += len;
    }
    (*chars)++;
    text = next;
  }
  return true;
}

// Make a single-line caption from a notification: "summary — body".
static void make_caption(char* dst, const notify_entry_t* entry) {
  size_t pos = 0;
  int chars = 0;
  const char* summary = entry->summary[0] != 0 ? entry->summary : entry->app_name;
  bool fits = append_caption_text(dst, &pos, &chars, summary);
  if (fits && entry->body[0] != 0) {
    if (summary[0] != 0) {
      fits = append_caption_text(dst, &pos, &chars, " \xe2\x80\x94 ");  // U+2014 EM DASH
    }
    if (fits) {
      (void)append_caption_text(dst, &pos, &chars, entry->body);
    }
  }
  dst[pos] = 0;
}

static void notify_widget_action_activate(widget_t* base, void* user_data) {
  notify_widget_t* self = (notify_widget_t*)base;
  notify_store_activate(self->store, *(const uint32_t*)user_data);
}

static void notify_widget_action_clear(widget_t* base, void* user_data) {
  (void)user_data;
  notify_widget_t* self = (notify_widget_t*)base;
  notify_store_clear(self->store);
}

//-------------------------------------------------------------------------------------------------
// Interface implementation.
//-------------------------------------------------------------------------------------------------

static void notify_widget_destroy(widget_t* base) {
  notify_widget_t* self = (notify_widget_t*)base;
  if (self == NULL) {
    return;
  }

  mask_destroy(self->mask);
  menu_items_destroy(self->menu_items);
  free(self);

  LOG_INFO("notify widget destroyed");
}

static bool notify_widget_update(widget_t* base) {
  notify_widget_t* self = (notify_widget_t*)base;
  if (self == NULL) {
    return false;
  }

  const uint32_t generation = notify_store_generation(self->store);
  if (generation == self->generation) {
    return false;
  }
  self->generation = generation;
  return true;
}

static uint64_t notify_widget_visual_hash(widget_t* base) {
  notify_widget_t* self = (notify_widget_t*)base;
  uint64_t h = hash_combine_bool(0, notify_store_count(self->store) > 0);
  h = hash_combine_int(h, notify_store_unread(self->store));
  h = hash_combine_bool(h, notify_store_unread_critical(self->store));
  return h;
}

static bool notify_widget_draw(widget_t* base, image_t* img, int x_pos) {
  notify_widget_t* self = (notify_widget_t*)base;
  if (self == NULL || img == NULL) {
    return false;
  }

  self->base.x1 = self->base.x2 = -1;
  self->base.clickable = false;

  // The widget is only visible when there are notifications.
  if (notify_store_count(self->store) == 0) {
    return false;
  }

  // Re-generate the bell mask if necessary.
  const int mask_height = (img->height * MASK_HEIGHT_PERC + 50) / 100;
  if (self->mask != NULL && self->mask->height != mask_height) {
    mask_destroy(self->mask);
    self->mask = NULL;
  }
  if (self->mask == NULL) {
    self->mask = make_bell_icon(mask_height, mask_height);
  }

  const uint32_t color = notify_store_unread_critical(self->store)
                             ? self->base.cfg->notifications_color_critical
                             : self->base.cfg->bar_color_fg;

  // Draw the bell, left-aligned at the provided x position.
  self->base.x1 = x_pos;
  if (self->mask != NULL) {
    const int y_pos = (img->height - self->mask->height) / 2;
    gfx_draw_mask(img, x_pos, y_pos, self->mask, color);
    x_pos += self->mask->width;
  }

  // Draw the number of unread notifications to the right of the bell.
  const int unread = notify_store_unread(self->store);
  if (unread > 0) {
    char count_str[16];
    snprintf(count_str, sizeof(count_str), "%d", unread);
    x_pos += (img->height * ICON_SPACING_PERC + 50) / 100;
    const int y_pos = widget_text_base_y_pos((widget_t*)self, img);
    text_renderer_draw_string(
        self->base.txt, img, count_str, x_pos, y_pos, color, TEXT_ANCHOR_LEFT, NULL, &x_pos);
  }

  self->base.x2 = x_pos;
  self->base.clickable = true;

  return true;
}

static const menu_items_t* notify_widget_get_menu_items(widget_t* base) {
  notify_widget_t* self = (notify_widget_t*)base;
  if (self == NULL || self->menu_items == NULL) {
    return NULL;
  }

  // The notifications are considered read when they are shown in the menu.
  notify_store_mark_read(self->store);

  menu_items_clear(self->menu_items);
  const int count = notify_store_count(self->store);
  for (int k = 0; k < count; ++k) {
    const notify_entry_t* entry = notify_store_get(self->store, k);
    make_caption(self->captions[k], entry);
    self->ids[k] = entry->id;
    menu_items_append(self->menu_items,
                      self->captions[k],
                      notify_widget_action_activate,
                      &self->ids[k],
                      MENU_SYMBOL_NONE);
  }
  if (count > 0) {
    menu_items_append(self->menu_items, "-", NULL, NULL, MENU_SYMBOL_NONE);
  }
  menu_items_append(
      self->menu_items, _("Clear all"), notify_widget_action_clear, NULL, MENU_SYMBOL_NONE);
  menu_items_set_enabled(self->menu_items, self->menu_items->size - 1, count > 0);

  return self->menu_items;
}

//-------------------------------------------------------------------------------------------------
// Public API.
//-------------------------------------------------------------------------------------------------

widget_t* notify_widget_create(const config_t* cfg,
                               text_renderer_t* txt,
                               enum widget_cluster_t cluster,
                               notify_store_t* store) {
  notify_widget_t* self = (notify_widget_t*)calloc(1, sizeof(notify_widget_t));
  if (self == NULL) {
    return NULL;
  }
  self->base = (widget_t){
      .destroy = notify_widget_destroy,
      .update = notify_widget_update,
      .draw = notify_widget_draw,
      .visual_hash = notify_widget_visual_hash,
      .get_menu_items = notify_widget_get_menu_items,
      .cfg = cfg,
      .txt = txt,
      .cluster = cluster,
  };
  self->store = store;
  self->generation = notify_store_generation(store);
  self->menu_items = menu_items_create(MAX_MENU_ITEMS);

  LOG_INFO("notify widget created");

  return (widget_t*)self;
}
