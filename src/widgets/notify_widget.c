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

#include <base/color.h>
#include <base/hash_utils.h>
#include <base/i18n.h>
#include <config/config.h>
#include <gfx/gfx.h>
#include <gfx/icon_makers.h>
#include <gfx/image.h>
#include <gfx/mask.h>
#include <notify/notify_store.h>
#include <text/text_renderer.h>
#include <ui/menu_items.h>
#include <ui/notify_card.h>
#include <ui/widget.h>

#define LOG_MODULE "notify_widget"
#define LOG_ENABLE_DBG 0
#include <base/log.h>

#define MASK_HEIGHT_PERC 56   // Height of the bell (% of bar height).
#define ICON_SPACING_PERC 10  // Spacing between the bell and the count (% of bar height).

// The notification list in the menu.
#define LIST_WIDTH_EM 24      // Width of the list, in units of the font size.
#define LIST_BODY_LINES 2     // Maximum number of body lines of a notification in the list.
#define LIST_VISIBLE_CARDS 4  // The list is sized to show this many notifications (at most).

// Menu items: A separator, "Clear all", a separator and "Do not disturb".
#define MAX_MENU_ITEMS 4

typedef struct {
  widget_t base;
  notify_store_t* store;
  mask_t* mask;      // The bell.
  mask_t* mask_dnd;  // The dimmed bell, while "do not disturb" is on.
  menu_items_t* menu_items;

  // The notification list (the custom content of the menu).
  text_renderer_t* list_txt;  // The text renderer of the menu (from measure() and draw()).
  int list_width;             // The width of the list (from draw()).
  int list_height;            // The height of the list (from measure()).
  int scroll;                 // Index of the topmost shown notification.
  int focus;                  // Index of the notification with the keyboard focus (-1: none).

  // Cached card heights (measuring wraps the texts), valid for a store generation and a width.
  int card_heights[NOTIFY_STORE_CAPACITY];
  bool card_heights_valid;
  uint32_t card_heights_generation;
  int card_heights_width;
  const text_renderer_t* card_heights_txt;
} notify_widget_t;

//-------------------------------------------------------------------------------------------------
// Notification list.
//-------------------------------------------------------------------------------------------------

static notify_card_t make_card(const notify_entry_t* entry) {
  return (notify_card_t){
      .app_name = entry->app_name,
      .summary = entry->summary,
      .body = entry->body,
      .time = entry->time,
      .critical = entry->urgency == NOTIFY_URGENCY_CRITICAL,
  };
}

// The height of the card of the notification with the given index (separator included).
static int list_card_height(notify_widget_t* self, int index, int width) {
  const notify_entry_t* entry = notify_store_get(self->store, index);
  if (entry == NULL || index >= NOTIFY_STORE_CAPACITY) {
    return 0;
  }

  // The heights are measured again when the notifications or the geometry have changed.
  const uint32_t generation = notify_store_generation(self->store);
  if (!self->card_heights_valid || self->card_heights_generation != generation ||
      self->card_heights_width != width || self->card_heights_txt != self->list_txt) {
    for (int k = 0; k < NOTIFY_STORE_CAPACITY; ++k) {
      self->card_heights[k] = -1;
    }
    self->card_heights_valid = true;
    self->card_heights_generation = generation;
    self->card_heights_width = width;
    self->card_heights_txt = self->list_txt;
  }
  if (self->card_heights[index] < 0) {
    const notify_card_t card = make_card(entry);
    self->card_heights[index] =
        notify_card_measure(self->list_txt, &card, width, LIST_BODY_LINES) + 1;
  }
  return self->card_heights[index];
}

// The height of the list when it is empty ("No notifications").
static int list_empty_height(text_renderer_t* txt) {
  return text_renderer_font_size(txt) * 3;
}

// Get the index of the notification at the given y coordinate (relative to the list), and the
// top of its card. Returns -1 if there is no notification there.
static int list_index_at(notify_widget_t* self, int y, int* card_y) {
  if (self->list_txt == NULL || y < 0 || y >= self->list_height) {
    return -1;
  }
  const int count = notify_store_count(self->store);
  int top = 0;
  for (int k = self->scroll; k < count && top < self->list_height; ++k) {
    const int height = list_card_height(self, k, self->list_width);
    if (y < top + height) {
      *card_y = top;
      return k;
    }
    top += height;
  }
  return -1;
}

// Keep the scroll position within range: there is no need to scroll further down than to show
// the last notifications. The focused notification (if any) is scrolled into view.
static void list_clamp_scroll(notify_widget_t* self) {
  const int count = notify_store_count(self->store);
  if (self->focus >= count) {
    self->focus = count - 1;
  }
  if (self->list_txt == NULL) {
    self->scroll = 0;
    return;
  }

  // The highest useful scroll position: the last notifications fill the list.
  int max_scroll = count;
  for (int height = 0; max_scroll > 0;) {
    height += list_card_height(self, max_scroll - 1, self->list_width);
    if (height > self->list_height) {
      break;
    }
    --max_scroll;
  }
  if (max_scroll >= count) {
    max_scroll = count > 0 ? count - 1 : 0;
  }

  if (self->focus >= 0) {
    if (self->focus < self->scroll) {
      self->scroll = self->focus;
    }
    // Scroll down until the focused notification is completely shown (or at the top).
    for (;;) {
      int bottom = 0;
      for (int k = self->scroll; k <= self->focus; ++k) {
        bottom += list_card_height(self, k, self->list_width);
      }
      if (bottom <= self->list_height || self->scroll >= self->focus) {
        break;
      }
      ++self->scroll;
    }
  }
  if (self->scroll > max_scroll) {
    self->scroll = max_scroll;
  }
  if (self->scroll < 0) {
    self->scroll = 0;
  }
}

static void list_reset(widget_t* base) {
  notify_widget_t* self = (notify_widget_t*)base;
  self->scroll = 0;
  self->focus = -1;
  self->card_heights_valid = false;
}

static void list_measure(widget_t* base, text_renderer_t* txt, int* width, int* height) {
  notify_widget_t* self = (notify_widget_t*)base;
  self->list_txt = txt;
  self->list_width = text_renderer_font_size(txt) * LIST_WIDTH_EM;

  // The list is sized to show the newest notifications (the size can not change while the menu is
  // open).
  int list_height = 0;
  const int count = notify_store_count(self->store);
  for (int k = 0; k < count && k < LIST_VISIBLE_CARDS; ++k) {
    list_height += list_card_height(self, k, self->list_width);
  }
  if (list_height == 0) {
    list_height = list_empty_height(txt);
  }
  self->list_height = list_height;

  *width = self->list_width;
  *height = list_height;
}

// The hovered notification (or -1), and whether the pointer is over its close button.
static int list_hovered(notify_widget_t* self, int mouse_x, int mouse_y, bool* on_close) {
  int card_y = 0;
  const int index = mouse_x >= 0 ? list_index_at(self, mouse_y, &card_y) : -1;
  *on_close = (index >= 0) &&
              notify_card_hits_close(self->list_txt, self->list_width, mouse_x, mouse_y - card_y);
  return index;
}

static uint64_t list_visual_hash(widget_t* base, int mouse_x, int mouse_y) {
  notify_widget_t* self = (notify_widget_t*)base;
  bool on_close = false;
  const int hovered = list_hovered(self, mouse_x, mouse_y, &on_close);
  uint64_t h = hash_combine_int(0, notify_store_generation(self->store));
  h = hash_combine_int(h, self->scroll);
  h = hash_combine_int(h, self->focus);
  h = hash_combine_int(h, hovered);
  h = hash_combine_bool(h, on_close);
  return h;
}

static void list_draw(widget_t* base,
                      image_t* img,
                      text_renderer_t* txt,
                      int x,
                      int y,
                      int width,
                      int mouse_x,
                      int mouse_y) {
  notify_widget_t* self = (notify_widget_t*)base;
  const config_t* cfg = self->base.cfg;
  self->list_txt = txt;
  self->list_width = width;
  list_clamp_scroll(self);

  // Draw into a view of the list area, so that the cards are clipped to it.
  if (x < 0 || y < 0 || x + width > img->width || y + self->list_height > img->height) {
    return;
  }
  image_t view = {
      .width = width,
      .height = self->list_height,
      .byte_stride = img->byte_stride,
      .pixels = img->pixels + ((ptrdiff_t)y * img->byte_stride) + ((ptrdiff_t)x * 4),
      .pixels_are_owned = false,
  };

  const color_t color_dim = color_mean(cfg->popup_color_fg, cfg->popup_color_bg_bottom);
  const int count = notify_store_count(self->store);
  if (count == 0) {
    const int font_size = text_renderer_font_size(txt);
    text_renderer_draw_string(txt,
                              &view,
                              _("No notifications"),
                              width / 2,
                              ((self->list_height * 4) + (font_size * 3)) / 8,
                              color_dim,
                              TEXT_ANCHOR_CENTER,
                              NULL,
                              NULL);
    return;
  }

  const notify_card_colors_t colors = {
      .fg = cfg->popup_color_fg,
      .dim = color_dim,
      .focus = color_mean(cfg->popup_color_focus, cfg->popup_color_bg_bottom),
      .accent = cfg->notifications_color_critical,
  };
  bool on_close = false;
  const int hovered = list_hovered(self, mouse_x, mouse_y, &on_close);
  int top = 0;
  for (int k = self->scroll; k < count && top < self->list_height; ++k) {
    const notify_entry_t* entry = notify_store_get(self->store, k);
    const notify_card_t card = make_card(entry);
    const int height = list_card_height(self, k, width);

    // The hovered or focused notification is highlighted, and shows its close button.
    int close_button = 0;
    if (k == hovered || k == self->focus) {
      gfx_blend_rect(&view, 0, top, width, height - 1, cfg->popup_color_focus);
      close_button = (k == hovered && on_close) ? 2 : 1;
    }
    notify_card_draw(txt, &view, &card, 0, top, width, LIST_BODY_LINES, &colors, close_button);

    // Separator below the card, except for the last item.
    if (k + 1 < count && top + height < self->list_height) {
      gfx_blend_rect(&view, 0, top + height - 1, width, 1, color_dim);
    }
    top += height;
  }
}

static void list_navigate(widget_t* base, enum menu_content_nav_t nav) {
  notify_widget_t* self = (notify_widget_t*)base;

  // The newest notification is at the top. Like the calendar, "previous" goes back in time (i.e.
  // scrolls down to older notifications).
  switch (nav) {
    case MENU_CONTENT_NAV_PREV:
      self->scroll++;
      break;
    case MENU_CONTENT_NAV_NEXT:
      self->scroll--;
      break;
    case MENU_CONTENT_NAV_HOME:
      self->scroll = 0;
      break;
  }
  self->focus = -1;
  list_clamp_scroll(self);
}

static bool list_click(widget_t* base, int x, int y) {
  notify_widget_t* self = (notify_widget_t*)base;
  int card_y = 0;
  const int index = list_index_at(self, y, &card_y);
  const notify_entry_t* entry = notify_store_get(self->store, index);
  if (entry == NULL) {
    return false;
  }

  // The close button dismisses the notification (the menu stays open). Elsewhere, the click
  // activates it (e.g. the sending application shows the message).
  if (notify_card_hits_close(self->list_txt, self->list_width, x, y - card_y)) {
    (void)notify_store_remove(self->store, entry->id, NOTIFY_CLOSE_DISMISSED);
    list_clamp_scroll(self);
    return false;
  }
  notify_store_activate(self->store, entry->id);
  return true;
}

static bool list_focus(widget_t* base, int direction) {
  notify_widget_t* self = (notify_widget_t*)base;
  const int count = notify_store_count(self->store);
  if (direction == 0 || count == 0) {
    self->focus = -1;
    return false;
  }
  int focus = 0;
  if (self->focus < 0) {
    focus = direction > 0 ? 0 : count - 1;
  } else {
    focus = self->focus + direction;
    if (focus < 0 || focus >= count) {
      return false;
    }
  }
  self->focus = focus;
  list_clamp_scroll(self);
  return true;
}

static bool list_activate(widget_t* base, bool remove) {
  notify_widget_t* self = (notify_widget_t*)base;
  const notify_entry_t* entry = notify_store_get(self->store, self->focus);
  if (entry == NULL) {
    return false;
  }
  if (remove) {
    // The focus stays at the same position (i.e. moves to the next notification).
    (void)notify_store_remove(self->store, entry->id, NOTIFY_CLOSE_DISMISSED);
    list_clamp_scroll(self);
    return false;
  }
  notify_store_activate(self->store, entry->id);
  return true;
}

static const menu_content_t s_list = {
    .reset = list_reset,
    .measure = list_measure,
    .draw = list_draw,
    .visual_hash = list_visual_hash,
    .click = list_click,
    .navigate = list_navigate,
    .focus = list_focus,
    .activate = list_activate,
};

//-------------------------------------------------------------------------------------------------
// Menu actions.
//-------------------------------------------------------------------------------------------------

static void notify_widget_action_clear(widget_t* base, void* user_data) {
  (void)user_data;
  notify_widget_t* self = (notify_widget_t*)base;
  notify_store_clear(self->store);
}

static void notify_widget_action_toggle_dnd(widget_t* base, void* user_data) {
  (void)user_data;
  notify_widget_t* self = (notify_widget_t*)base;
  notify_store_set_do_not_disturb(self->store, !notify_store_do_not_disturb(self->store));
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
  mask_destroy(self->mask_dnd);
  menu_items_destroy(self->menu_items);
  free(self);

  LOG_INFO("notify widget destroyed");
}

static uint64_t notify_widget_visual_hash(widget_t* base) {
  notify_widget_t* self = (notify_widget_t*)base;
  uint64_t h = hash_combine_bool(0, notify_store_count(self->store) > 0);
  h = hash_combine_bool(h, notify_store_do_not_disturb(self->store));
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
  self->base.has_menu = false;

  // The widget is always visible (its menu turns "do not disturb" on and off), unless there is no
  // notification store.
  if (self->store == NULL) {
    return false;
  }
  const bool dnd = notify_store_do_not_disturb(self->store);

  // Re-generate the bell mask if necessary.
  const int mask_height = ((img->height * MASK_HEIGHT_PERC) + 50) / 100;
  if (self->mask != NULL && self->mask->height != mask_height) {
    mask_destroy(self->mask);
    mask_destroy(self->mask_dnd);
    self->mask = NULL;
    self->mask_dnd = NULL;
  }
  if (self->mask == NULL) {
    self->mask = make_bell_icon(mask_height, mask_height, ICON_STYLE_ACTIVE);
    self->mask_dnd = make_bell_icon(mask_height, mask_height, ICON_STYLE_OFF);
  }
  const mask_t* mask = dnd ? self->mask_dnd : self->mask;

  const color_t color = notify_store_unread_critical(self->store)
                            ? self->base.cfg->notifications_color_critical
                            : self->base.cfg->bar_color_fg;

  // Draw the bell, left-aligned at the provided x position.
  self->base.x1 = x_pos;
  if (mask != NULL) {
    const int y_pos = (img->height - mask->height) / 2;
    gfx_draw_mask(img, x_pos, y_pos, mask, color);
    x_pos += mask->width;
  }

  // Draw the number of unread notifications to the right of the bell.
  const int unread = notify_store_unread(self->store);
  if (unread > 0) {
    char count_str[16];
    snprintf(count_str, sizeof(count_str), "%d", unread);
    x_pos += ((img->height * ICON_SPACING_PERC) + 50) / 100;
    const int y_pos = widget_text_base_y_pos((widget_t*)self, img);
    text_renderer_draw_string(
        self->base.txt, img, count_str, x_pos, y_pos, color, TEXT_ANCHOR_LEFT, NULL, &x_pos);
  }

  self->base.x2 = x_pos;
  self->base.has_menu = true;

  return true;
}

static const menu_items_t* notify_widget_get_menu_items(widget_t* base) {
  notify_widget_t* self = (notify_widget_t*)base;
  if (self == NULL || self->menu_items == NULL) {
    return NULL;
  }

  // The notifications are considered read when they are shown in the menu, and their popups end.
  notify_store_mark_read(self->store);
  notify_store_end_popups(self->store);

  // The notifications are listed in the custom content, above the items. "Clear all" belongs to the
  // list, and the separator sets the "do not disturb" setting apart from it.
  menu_items_clear(self->menu_items);
  menu_items_append(self->menu_items, "-", NULL, NULL, MENU_SYMBOL_NONE);
  menu_items_append(
      self->menu_items, _("Clear all"), notify_widget_action_clear, NULL, MENU_SYMBOL_NONE);
  menu_items_set_enabled(
      self->menu_items, self->menu_items->size - 1, notify_store_count(self->store) > 0);
  menu_items_append(self->menu_items, "-", NULL, NULL, MENU_SYMBOL_NONE);
  menu_items_append(self->menu_items,
                    _("Do not disturb"),
                    notify_widget_action_toggle_dnd,
                    NULL,
                    notify_store_do_not_disturb(self->store) ? MENU_SYMBOL_ON : MENU_SYMBOL_OFF);
  menu_items_set_behavior(
      self->menu_items, self->menu_items->size - 1, MENU_ITEM_BEHAVIOR_STAY_OPEN);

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
      .draw = notify_widget_draw,
      .visual_hash = notify_widget_visual_hash,
      .get_menu_items = notify_widget_get_menu_items,
      .menu_content = &s_list,
      .cfg = cfg,
      .txt = txt,
      .cluster = cluster,
  };
  self->store = store;
  self->menu_items = menu_items_create(MAX_MENU_ITEMS);

  LOG_INFO("notify widget created");

  return (widget_t*)self;
}
