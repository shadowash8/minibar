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

#include "menu.h"

#include <stddef.h>
#include <stdlib.h>
#include <string.h>

#include <wayland-client.h>
#include <wlr-layer-shell-unstable-v1.h>

#include "gfx/gfx.h"
#include "gfx/text_bidi.h"
#include "gfx/text_renderer.h"
#include "menu_items.h"
#include "shm.h"

#define LOG_MODULE "menu"
#define LOG_ENABLE_DBG 0
#include "log.h"

struct menu_s {
  struct wl_compositor* compositor;
  struct zwlr_layer_shell_v1* layer_shell;
  struct wl_output* output;
  struct wl_shm* shm;

  int x;
  int y;
  int width;
  int height;

  text_renderer_t* txt;
  const config_t* cfg;
  const menu_items_t* items;
  widget_t* widget;
  int item_height;

  struct wl_surface* surf;
  struct zwlr_layer_surface_v1* layer;
  bool configured;

  struct wl_callback* frame_callback;

  shm_pool_t* shm_pool;
  int pool_width;
  int pool_height;

  int mouse_x;
  int mouse_y;
  bool focused;
  bool got_mouse_event;
};

typedef struct {
  int font_size;
  int item_height;
  int pad_x;
  int pad_y;
  int menu_width;
  int menu_height;
} menu_layout_t;

//-------------------------------------------------------------------------------------------------
// Layout computation.
//-------------------------------------------------------------------------------------------------

static int calc_menu_item_height(int font_size) {
  return font_size * 3 / 2;
}

static menu_layout_t menu_compute_layout(text_renderer_t* txt, const menu_items_t* items) {
  int font_size = text_renderer_font_size(txt);
  int item_height = calc_menu_item_height(font_size);
  int pad_x = (item_height * 2) / 3;
  int pad_y = item_height / 3;

  int max_text_w = 0;
  for (int i = 0; i < items->size; i++) {
    int w = text_renderer_measure_string(txt, items->items[i].caption);
    if (w > max_text_w) {
      max_text_w = w;
    }
  }

  return (menu_layout_t){
      .font_size = font_size,
      .item_height = item_height,
      .pad_x = pad_x,
      .pad_y = pad_y,
      .menu_width = max_text_w + 2 * pad_x,
      .menu_height = items->size * item_height + 2 * pad_y,
  };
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

  // Request another frame callback.
  self->frame_callback = wl_surface_frame(self->surf);
  wl_callback_add_listener(self->frame_callback, &menu_frame_listener, self);

  // Only re-draw the menu if we need to (first time, and after a mouse event).
  if ((self->shm_pool == NULL) || self->got_mouse_event) {
    self->got_mouse_event = false;

    const int buf_width = self->width;
    const int buf_height = self->height;

    if (self->shm_pool == NULL || self->pool_width != buf_width ||
        self->pool_height != buf_height) {
      shm_pool_destroy(self->shm_pool);
      self->shm_pool = shm_pool_create(self->shm, buf_width, buf_height);
      self->pool_width = buf_width;
      self->pool_height = buf_height;
    }

    shm_buffer_t* buf = shm_pool_acquire(self->shm_pool, (uintptr_t)self);
    if (buf != NULL) {
      wl_surface_attach(self->surf, buf->wl_buf, 0, 0);

      // Fill background with vertical gradient.
      gfx_fill_vertical_gradient(buf->img, self->cfg->menu_color_bg1, self->cfg->menu_color_bg2);

      // Compute dimensions.
      menu_layout_t layout = menu_compute_layout(self->txt, self->items);
      int text_y_base = (layout.item_height * 4 + layout.font_size * 3) / 8;

      // Draw menu items.
      for (int i = 0; i < self->items->size; i++) {
        int y = layout.pad_y + i * layout.item_height;
        menu_item_t* item = &self->items->items[i];

        // Highlight item under the pointer.
        if (self->focused && item->action != NULL && self->mouse_y >= y &&
            self->mouse_y < y + layout.item_height) {
          gfx_fill_rect(
              buf->img, 0, y, self->width, layout.item_height, self->cfg->menu_color_focus);
        }

        if (strcmp(item->caption, "-") != 0) {
          // Draw the caption text.
          enum text_direction_t dir = primary_text_dir(item->caption);
          enum text_anchor_t anchor = (dir == TEXT_DIR_RTL) ? TEXT_ANCHOR_RIGHT : TEXT_ANCHOR_LEFT;
          int caption_x = (anchor == TEXT_ANCHOR_RIGHT) ? self->width - layout.pad_x : layout.pad_x;
          text_renderer_draw_string(self->txt,
                                    buf->img,
                                    item->caption,
                                    caption_x,
                                    text_y_base + y,
                                    self->cfg->menu_color_fg,
                                    anchor,
                                    NULL,
                                    NULL);
        } else {
          // Draw a separator line.
          int sep_x = layout.pad_x;
          int sep_y = y + (layout.item_height + 1) / 2;
          int sep_w = self->width - sep_x * 2;
          uint32_t sep_color = gfx_mean_color(self->cfg->menu_color_fg, self->cfg->menu_color_bg2);
          gfx_fill_rect(buf->img, sep_x, sep_y, sep_w, 1, sep_color);
        }
      }

      wl_surface_damage_buffer(self->surf, 0, 0, buf_width, buf_height);
    }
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

  self->width = (int)w;
  self->height = (int)h;
  self->configured = true;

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
                    struct wl_output* output,
                    struct wl_shm* shm,
                    widget_t* widget,
                    int output_width,
                    text_renderer_t* txt,
                    const config_t* cfg) {
  if (compositor == NULL || layer_shell == NULL || txt == NULL || cfg == NULL || widget == NULL ||
      widget->get_menu_items == NULL) {
    return NULL;
  }

  const menu_items_t* items = widget->get_menu_items(widget);
  if (items == NULL) {
    return NULL;
  }

  menu_layout_t layout = menu_compute_layout(txt, items);

  // Center the menu on the widget, clamped to the output width.
  int menu_x = (widget->x1 + widget->x2 - layout.menu_width) / 2;
  if (menu_x < 0) {
    menu_x = 0;
  }
  if (menu_x + layout.menu_width > output_width) {
    menu_x = output_width - layout.menu_width;
  }

  menu_t* self = (menu_t*)malloc(sizeof(menu_t));
  if (self == NULL) {
    return NULL;
  }

  *self = (menu_t){
      .compositor = compositor,
      .layer_shell = layer_shell,
      .output = output,
      .shm = shm,
      .x = menu_x,
      .y = 0,
      .width = layout.menu_width,
      .height = layout.menu_height,
      .txt = txt,
      .cfg = cfg,
      .items = items,
      .widget = widget,
      .item_height = layout.item_height,
      .configured = false,
  };

  struct wl_surface* surf = wl_compositor_create_surface(compositor);
  if (surf == NULL) {
    free(self);
    return NULL;
  }

  struct zwlr_layer_surface_v1* layer = zwlr_layer_shell_v1_get_layer_surface(
      layer_shell, surf, output, ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY, "minibar-menu");

  zwlr_layer_surface_v1_set_anchor(
      layer, ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP | ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT);
  zwlr_layer_surface_v1_set_margin(layer, 0, 0, 0, menu_x);
  zwlr_layer_surface_v1_set_size(layer, (uint32_t)layout.menu_width, (uint32_t)layout.menu_height);
  zwlr_layer_surface_v1_set_exclusive_zone(layer, 0);

  self->surf = surf;
  self->layer = layer;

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
  if (self->surf != NULL) {
    wl_surface_destroy(self->surf);
    self->surf = NULL;
  }

  free(self);
}

widget_t* menu_get_widget(menu_t* self) {
  return self != NULL ? self->widget : NULL;
}

struct wl_surface* menu_get_surface(menu_t* self) {
  return self != NULL ? self->surf : NULL;
}

void menu_pointer_enter(menu_t* self, int x, int y) {
  if (self == NULL) {
    return;
  }
  self->mouse_x = x;
  self->mouse_y = y;
  self->focused = true;
  self->got_mouse_event = true;
}

void menu_pointer_leave(menu_t* self) {
  if (self == NULL) {
    return;
  }
  self->focused = false;
  self->got_mouse_event = true;
}

void menu_pointer_move(menu_t* self, int x, int y) {
  if (self == NULL) {
    return;
  }
  self->mouse_x = x;
  self->mouse_y = y;
  self->got_mouse_event = true;
}

void menu_pointer_click(menu_t* self, enum mouse_button_t button, bool press) {
  if (self == NULL || !press || button != MOUSE_BTN_LEFT) {
    return;
  }

  // Get the menu layout parameters.
  menu_layout_t layout = menu_compute_layout(self->txt, self->items);

  // Determine which item was clicked and dispatch its action.
  int item_idx = (self->mouse_y - layout.pad_y) / self->item_height;
  if (item_idx >= 0 && item_idx < self->items->size) {
    menu_item_t* item = &self->items->items[item_idx];
    if (item->action != NULL) {
      item->action(self->widget, item->user_data);
    }
  }
  self->got_mouse_event = true;
}
