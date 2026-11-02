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

#include <launcher/launcher.h>

#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <wlr-layer-shell-unstable-v1.h>

#include <base/i18n.h>
#include <config/config.h>
#include <desktop/desktop_database.h>
#include <desktop/desktop_entry.h>
#include <gfx/gfx.h>
#include <icons/icon_cache.h>
#include <input/events.h>
#include <system/sys_utils.h>
#include <text/text_renderer.h>
#include <ui/text_edit.h>
#include <wayland/shm.h>

#define LOG_MODULE "launcher"
#define LOG_ENABLE_DBG 0
#include <base/log.h>

#define LAUNCHER_WIDTH_PERC 45
#define LAUNCHER_MIN_WIDTH 320
#define LAUNCHER_MAX_WIDTH 900

#define LAUNCHER_MIN_VISIBLE_ROWS 1
#define LAUNCHER_MAX_VISIBLE_ROWS 999
#define LAUNCHER_MIN_MAX_RESULTS 1
#define LAUNCHER_MAX_MAX_RESULTS 999
#define LAUNCHER_MIN_ICON_SIZE 1
#define LAUNCHER_MAX_ICON_SIZE 999

typedef struct {
  int font_size;
  int row_height;
  int item_height;
  int pad_x;
  int pad_y;
  int field_x;
  int field_y;
  int field_w;
  int field_h;
  int list_y;
  int visible_rows;
  int text_pad;
  int icon_size;
  int icon_x;
  int text_x;
} launcher_layout_t;

struct launcher_s {
  struct wl_compositor* compositor;
  struct zwlr_layer_shell_v1* layer_shell;
  struct wl_output* output;
  struct wl_shm* shm;

  int width;
  int height;

  text_renderer_t* txt;
  const config_t* cfg;
  desktop_database_t* db;
  icon_cache_t* icons;

  struct wl_surface* surf;
  struct zwlr_layer_surface_v1* layer;
  bool configured;

  struct wl_callback* frame_callback;

  shm_pool_t* shm_pool;
  int pool_width;
  int pool_height;

  text_edit_t edit;
  desktop_entry_t** results;
  int result_capacity;
  int result_count;
  int selected_index;
  int first_visible;

  int mouse_x;
  int mouse_y;
  int text_scroll;
  bool got_input_event;
};

//-------------------------------------------------------------------------------------------------
// Layout and selection helpers.
//-------------------------------------------------------------------------------------------------

static int clamp_int(int value, int min_value, int max_value) {
  if (value < min_value) {
    return min_value;
  }
  if (value > max_value) {
    return max_value;
  }
  return value;
}

static launcher_layout_t compute_layout(int font_size, int width, const config_t* cfg) {
  int row_height = font_size * 3 / 2;
  if (row_height < 1) {
    row_height = 1;
  }
  int pad_x = row_height * 2 / 3;
  if (pad_x < 1) {
    pad_x = 1;
  }
  const int pad_y = row_height / 3;
  const int field_h = row_height;
  int field_w = width - (2 * pad_x);
  if (field_w < 1) {
    field_w = 1;
  }

  int text_pad = row_height / 3;
  if (text_pad < 1) {
    text_pad = 1;
  }
  // The icon size is relative to the default icon size (3/4 of the row height). Larger icons grow
  // the result rows, keeping the default spacing around the icon.
  const int default_icon_size = row_height * 3 / 4;
  int icon_size = ((default_icon_size * cfg->launcher_icon_size) + 50) / 100;
  if (icon_size < 1) {
    icon_size = 1;
  }
  int item_height = row_height;
  if (icon_size > default_icon_size) {
    item_height += icon_size - default_icon_size;
  }
  int icon_gap = row_height / 3;
  if (icon_gap < 1) {
    icon_gap = 1;
  }

  return (launcher_layout_t){
      .font_size = font_size,
      .row_height = row_height,
      .item_height = item_height,
      .pad_x = pad_x,
      .pad_y = pad_y,
      .field_x = pad_x,
      .field_y = pad_y,
      .field_w = field_w,
      .field_h = field_h,
      .list_y = pad_y + field_h + pad_y,
      .visible_rows = cfg->launcher_visible_rows,
      .text_pad = text_pad,
      .icon_size = icon_size,
      .icon_x = pad_x + text_pad,
      .text_x = pad_x + text_pad + icon_size + icon_gap,
  };
}

static launcher_layout_t launcher_compute_layout(const launcher_t* self) {
  return compute_layout(text_renderer_font_size(self->txt), self->width, self->cfg);
}

static void launcher_mark_dirty(launcher_t* self) {
  self->got_input_event = true;
}

static void launcher_update_scroll(launcher_t* self) {
  if (self->result_count <= 0 || self->selected_index < 0) {
    self->first_visible = 0;
    return;
  }

  const int visible_rows = self->result_count < self->cfg->launcher_visible_rows
                               ? self->result_count
                               : self->cfg->launcher_visible_rows;

  if (self->selected_index < self->first_visible) {
    self->first_visible = self->selected_index;
  }
  if (self->selected_index >= self->first_visible + visible_rows) {
    self->first_visible = self->selected_index - visible_rows + 1;
  }

  const int max_first = self->result_count - visible_rows;
  self->first_visible = clamp_int(self->first_visible, 0, max_first);
}

static void launcher_select(launcher_t* self, int index) {
  if (self->result_count <= 0) {
    return;
  }
  const int new_index = clamp_int(index, 0, self->result_count - 1);
  if (new_index != self->selected_index) {
    self->selected_index = new_index;
    launcher_update_scroll(self);
    launcher_mark_dirty(self);
  }
}

static int launcher_row_at_pos(const launcher_t* self, int x, int y) {
  (void)x;

  const launcher_layout_t layout = launcher_compute_layout(self);
  if (self->result_count <= 0 || y < layout.list_y) {
    return -1;
  }

  const int row = (y - layout.list_y) / layout.item_height;
  if (row < 0 || row >= layout.visible_rows) {
    return -1;
  }

  const int row_bottom = layout.list_y + ((row + 1) * layout.item_height);
  if (row_bottom > self->height) {
    return -1;
  }

  const int index = self->first_visible + row;
  return index < self->result_count ? index : -1;
}

static void launcher_refresh_results(launcher_t* self) {
  const char* query = text_edit_text(&self->edit);
  if (query[0] == 0 || self->db == NULL) {
    self->result_count = 0;
    self->selected_index = -1;
    self->first_visible = 0;
    self->text_scroll = 0;
    launcher_mark_dirty(self);
    return;
  }

  self->result_count =
      desktop_database_query_apps(self->db, query, self->results, self->result_capacity);
  self->selected_index = self->result_count > 0 ? 0 : -1;
  self->first_visible = 0;
  self->text_scroll = 0;
  launcher_mark_dirty(self);
}

static bool launcher_launch_result(launcher_t* self, int index) {
  if (index < 0 || index >= self->result_count) {
    return false;
  }

  char* exec = desktop_entry_build_exec(self->results[index]);
  if (exec == NULL) {
    return false;
  }

  const bool launched = exec[0] != 0;
  if (launched) {
    sys_launch_program(exec, true);
  }
  free(exec);

  return launched;
}

static bool launcher_activate_selected(launcher_t* self) {
  if (self->result_count <= 0) {
    return false;
  }
  const int index = (self->selected_index >= 0) ? self->selected_index : 0;
  return launcher_launch_result(self, index);
}

static const char* result_display_name(const desktop_entry_t* entry, char* buffer, size_t size) {
  if (entry->name != NULL && entry->name[0] != 0) {
    return entry->name;
  }

  if (entry->exec != NULL && entry->exec[0] != 0 && size > 1) {
    const char* start = entry->exec;
    for (const char* c = entry->exec; *c != 0; ++c) {
      if (*c == '/') {
        start = c + 1;
      }
    }

    size_t len = strcspn(start, " \t");
    if (len >= size) {
      len = size - 1;
    }
    memcpy(buffer, start, len);
    buffer[len] = 0;
    if (len > 0) {
      return buffer;
    }
  }

  return "?";
}

//-------------------------------------------------------------------------------------------------
// Frame callback.
//-------------------------------------------------------------------------------------------------

static void launcher_render(launcher_t* self);

static void launcher_frame_callback(void* data, struct wl_callback* cb, uint32_t time) {
  (void)time;

  launcher_t* self = (launcher_t*)data;

  wl_callback_destroy(cb);
  self->frame_callback = NULL;

  launcher_render(self);
}

static const struct wl_callback_listener launcher_frame_listener = {
    .done = &launcher_frame_callback,
};

//-------------------------------------------------------------------------------------------------
// Layer-surface callbacks.
//-------------------------------------------------------------------------------------------------

static void launcher_layer_surface_configure(void* data,
                                             struct zwlr_layer_surface_v1* surface,
                                             uint32_t serial,
                                             uint32_t w,
                                             uint32_t h) {
  launcher_t* self = (launcher_t*)data;
  zwlr_layer_surface_v1_ack_configure(surface, serial);

  self->width = (int)w;
  self->height = (int)h;
  self->configured = true;

  launcher_render(self);
}

static void launcher_layer_surface_closed(void* data, struct zwlr_layer_surface_v1* surface) {
  (void)surface;
  launcher_t* self = (launcher_t*)data;
  self->configured = false;
}

static const struct zwlr_layer_surface_v1_listener launcher_layer_surface_listener = {
    .configure = &launcher_layer_surface_configure,
    .closed = &launcher_layer_surface_closed,
};

//-------------------------------------------------------------------------------------------------
// Rendering.
//-------------------------------------------------------------------------------------------------

static void launcher_draw(launcher_t* self, image_t* img) {
  gfx_fill_vertical_gradient(img, self->cfg->menu_color_bg1, self->cfg->menu_color_bg2);

  const launcher_layout_t layout = launcher_compute_layout(self);
  const int font_size = layout.font_size;

  // Search field background.
  gfx_fill_rect(img,
                layout.field_x,
                layout.field_y,
                layout.field_w,
                layout.field_h,
                gfx_mean_color(self->cfg->menu_color_bg1, self->cfg->menu_color_bg2));

  // A clipped sub-view over the search field.
  image_t field_img = {
      .width = layout.field_w,
      .height = layout.field_h,
      .byte_stride = img->byte_stride,
      .pixels = img->pixels + ((ptrdiff_t)layout.field_y * img->byte_stride) +
                ((ptrdiff_t)layout.field_x * 4),
      .pixels_are_owned = false,
  };

  const char* query = text_edit_text(&self->edit);
  const int field_baseline = (layout.field_h * 4 + font_size * 3) / 8;

  if (query[0] == 0) {
    text_renderer_draw_string(self->txt,
                              &field_img,
                              _("Search..."),
                              layout.text_pad,
                              field_baseline,
                              self->cfg->menu_color_fg,
                              TEXT_ANCHOR_LEFT,
                              NULL,
                              NULL);
  } else {
    const size_t cursor = text_edit_cursor(&self->edit);
    char prefix[TEXT_EDIT_MAX_BYTES + 1];
    memcpy(prefix, query, cursor);
    prefix[cursor] = 0;
    const int caret_x = text_renderer_measure_string(self->txt, prefix);

    int available = layout.field_w - (2 * layout.text_pad) - 2;
    if (available < 1) {
      available = 1;
    }

    int scroll = self->text_scroll;
    if (caret_x - scroll > available) {
      scroll = caret_x - available;
    } else if (caret_x < scroll) {
      scroll = caret_x;
    }
    const int total_width = text_renderer_measure_string(self->txt, query);
    scroll = clamp_int(scroll, 0, total_width > available ? total_width - available : 0);
    self->text_scroll = scroll;

    text_renderer_draw_string(self->txt,
                              &field_img,
                              query,
                              layout.text_pad - scroll,
                              field_baseline,
                              self->cfg->menu_color_fg,
                              TEXT_ANCHOR_LEFT,
                              NULL,
                              NULL);

    int caret_w = font_size / 10;
    if (caret_w < 1) {
      caret_w = 1;
    }
    const int caret_max_x = layout.field_w > caret_w ? layout.field_w - caret_w : 0;
    int draw_caret_x = clamp_int(layout.text_pad + caret_x - scroll, 0, caret_max_x);
    int caret_y = (layout.field_h - font_size) / 2;
    if (caret_y < 0) {
      caret_y = 0;
    }
    gfx_fill_rect(&field_img, draw_caret_x, caret_y, caret_w, font_size, self->cfg->menu_color_fg);
  }

  // Results, or the "No matches" message.
  if (query[0] != 0 && self->result_count == 0) {
    const int list_height = layout.visible_rows * layout.item_height;
    const int baseline = layout.list_y + ((list_height * 4 + font_size * 3) / 8);
    text_renderer_draw_string(self->txt,
                              img,
                              _("No matches"),
                              self->width / 2,
                              baseline,
                              self->cfg->menu_color_fg,
                              TEXT_ANCHOR_CENTER,
                              NULL,
                              NULL);
    return;
  }

  const int visible_rows = self->result_count - self->first_visible < layout.visible_rows
                               ? self->result_count - self->first_visible
                               : layout.visible_rows;
  for (int row = 0; row < visible_rows; ++row) {
    const int index = self->first_visible + row;
    const int row_y = layout.list_y + (row * layout.item_height);
    if (row_y >= self->height) {
      break;
    }

    if (index == self->selected_index) {
      gfx_fill_rect(img,
                    layout.field_x,
                    row_y,
                    layout.field_w,
                    layout.item_height,
                    self->cfg->menu_color_focus);
    }

    const image_t* icon =
        self->icons != NULL ? icon_cache_get(self->icons, self->results[index]->icon) : NULL;
    if (icon != NULL) {
      const int icon_y = row_y + ((layout.item_height - icon->height) / 2);
      const int icon_x = layout.icon_x + ((layout.icon_size - icon->width) / 2);
      gfx_draw_image(img, icon_x, icon_y, icon);
    }

    char name_buffer[256];
    const char* name = result_display_name(self->results[index], name_buffer, sizeof(name_buffer));
    const int row_baseline = (layout.item_height * 4 + font_size * 3) / 8;
    text_renderer_draw_string(self->txt,
                              img,
                              name,
                              layout.text_x,
                              row_y + row_baseline,
                              self->cfg->menu_color_fg,
                              TEXT_ANCHOR_LEFT,
                              NULL,
                              NULL);
  }
}

static void launcher_render(launcher_t* self) {
  if (self == NULL || !self->configured) {
    return;
  }

  if (self->frame_callback != NULL) {
    return;
  }

  self->frame_callback = wl_surface_frame(self->surf);
  wl_callback_add_listener(self->frame_callback, &launcher_frame_listener, self);

  if ((self->shm_pool == NULL) || self->got_input_event) {
    self->got_input_event = false;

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
      launcher_draw(self, buf->img);
      wl_surface_damage_buffer(self->surf, 0, 0, buf_width, buf_height);
    }
  }

  wl_surface_commit(self->surf);
}

//-------------------------------------------------------------------------------------------------
// Public API.
//-------------------------------------------------------------------------------------------------

launcher_t* launcher_create(struct wl_compositor* compositor,
                            struct zwlr_layer_shell_v1* layer_shell,
                            struct wl_output* output,
                            struct wl_shm* shm,
                            int output_width,
                            int output_height,
                            int bar_height,
                            text_renderer_t* txt,
                            const config_t* cfg,
                            desktop_database_t* db,
                            const char* initial_query) {
  if (compositor == NULL || layer_shell == NULL || shm == NULL || txt == NULL || cfg == NULL ||
      db == NULL) {
    return NULL;
  }

  // Sanity check the configuration.
  if (cfg->launcher_visible_rows < LAUNCHER_MIN_VISIBLE_ROWS ||
      cfg->launcher_visible_rows > LAUNCHER_MAX_VISIBLE_ROWS ||
      cfg->launcher_max_results < LAUNCHER_MIN_MAX_RESULTS ||
      cfg->launcher_max_results > LAUNCHER_MAX_MAX_RESULTS ||
      cfg->launcher_icon_size < LAUNCHER_MIN_ICON_SIZE ||
      cfg->launcher_icon_size > LAUNCHER_MAX_ICON_SIZE) {
    LOG_ERR("invalid launcher configuration parameters");
    return NULL;
  }

  int width = (output_width * LAUNCHER_WIDTH_PERC + 50) / 100;
  width = clamp_int(width, LAUNCHER_MIN_WIDTH, LAUNCHER_MAX_WIDTH);
  if (output_width > 0 && width > output_width) {
    width = output_width;
  }
  if (width < 1) {
    width = 1;
  }

  const launcher_layout_t layout = compute_layout(text_renderer_font_size(txt), width, cfg);
  int height = layout.list_y + (layout.visible_rows * layout.item_height) + layout.pad_y;
  if (output_height > bar_height) {
    const int max_height = output_height - bar_height;
    if (height > max_height) {
      height = max_height;
    }
  }
  if (height < 1) {
    height = 1;
  }

  launcher_t* self = (launcher_t*)calloc(1, sizeof(*self));
  if (self == NULL) {
    return NULL;
  }

  *self = (launcher_t){
      .compositor = compositor,
      .layer_shell = layer_shell,
      .output = output,
      .shm = shm,
      .width = width,
      .height = height,
      .txt = txt,
      .cfg = cfg,
      .db = db,
      .selected_index = -1,
  };

  // Allocate the results array.
  const int result_capacity = cfg->launcher_max_results;
  self->results = (desktop_entry_t**)malloc(sizeof(desktop_entry_t*) * (size_t)result_capacity);
  if (self->results == NULL) {
    launcher_destroy(self);
    return NULL;
  }
  self->result_capacity = result_capacity;

  text_edit_init(&self->edit);
  self->icons = icon_cache_create(layout.icon_size);
  if (initial_query != NULL && text_edit_insert(&self->edit, initial_query)) {
    launcher_refresh_results(self);
  }

  struct wl_surface* surf = wl_compositor_create_surface(compositor);
  if (surf == NULL) {
    launcher_destroy(self);
    return NULL;
  }

  struct zwlr_layer_surface_v1* layer = zwlr_layer_shell_v1_get_layer_surface(
      layer_shell, surf, output, ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY, "minibar-launcher");
  if (layer == NULL) {
    wl_surface_destroy(surf);
    launcher_destroy(self);
    return NULL;
  }

  zwlr_layer_surface_v1_set_anchor(layer, ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP);
  zwlr_layer_surface_v1_set_margin(layer, bar_height > 0 ? bar_height : 0, 0, 0, 0);
  zwlr_layer_surface_v1_set_size(layer, (uint32_t)width, (uint32_t)height);
  zwlr_layer_surface_v1_set_exclusive_zone(layer, 0);
  zwlr_layer_surface_v1_set_keyboard_interactivity(
      layer, ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_EXCLUSIVE);

  self->surf = surf;
  self->layer = layer;

  zwlr_layer_surface_v1_add_listener(layer, &launcher_layer_surface_listener, self);
  wl_surface_commit(surf);

  return self;
}

void launcher_destroy(launcher_t* self) {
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

  icon_cache_destroy(self->icons);
  self->icons = NULL;

  if (self->layer != NULL) {
    zwlr_layer_surface_v1_destroy(self->layer);
    self->layer = NULL;
  }
  if (self->surf != NULL) {
    wl_surface_destroy(self->surf);
    self->surf = NULL;
  }

  if (self->results != NULL) {
    free((void*)self->results);
    self->results = NULL;
  }

  free(self);
}

struct wl_surface* launcher_get_surface(launcher_t* self) {
  return self != NULL ? self->surf : NULL;
}

void launcher_pointer_enter(launcher_t* self, int x, int y) {
  launcher_pointer_move(self, x, y);
}

void launcher_pointer_leave(launcher_t* self) {
  (void)self;
}

void launcher_pointer_move(launcher_t* self, int x, int y) {
  if (self == NULL) {
    return;
  }

  self->mouse_x = x;
  self->mouse_y = y;

  const int index = launcher_row_at_pos(self, x, y);
  if (index >= 0 && index != self->selected_index) {
    self->selected_index = index;
    launcher_mark_dirty(self);
  }
}

bool launcher_pointer_click(launcher_t* self, enum mouse_button_t button, bool press) {
  if (self == NULL || !press || button != MOUSE_BTN_LEFT) {
    return false;
  }

  const int index = launcher_row_at_pos(self, self->mouse_x, self->mouse_y);
  if (index < 0) {
    return false;
  }

  self->selected_index = index;
  launcher_mark_dirty(self);
  return launcher_launch_result(self, index);
}

bool launcher_key(launcher_t* self, const key_event_t* event) {
  if (self == NULL || event == NULL) {
    return false;
  }

  switch (event->key) {
    case KEY_CODE_UP:
      if (self->result_count > 0) {
        launcher_select(self, self->selected_index <= 0 ? 0 : self->selected_index - 1);
      }
      return false;
    case KEY_CODE_DOWN:
      if (self->result_count > 0) {
        launcher_select(self, self->selected_index < 0 ? 0 : self->selected_index + 1);
      }
      return false;
    case KEY_CODE_LEFT:
      if (text_edit_left(&self->edit)) {
        launcher_mark_dirty(self);
      }
      return false;
    case KEY_CODE_RIGHT:
      if (text_edit_right(&self->edit)) {
        launcher_mark_dirty(self);
      }
      return false;
    case KEY_CODE_HOME:
      if (text_edit_home(&self->edit)) {
        launcher_mark_dirty(self);
      }
      return false;
    case KEY_CODE_END:
      if (text_edit_end(&self->edit)) {
        launcher_mark_dirty(self);
      }
      return false;
    case KEY_CODE_BACKSPACE:
      if (text_edit_backspace(&self->edit)) {
        launcher_refresh_results(self);
      }
      return false;
    case KEY_CODE_DELETE:
      if (text_edit_delete(&self->edit)) {
        launcher_refresh_results(self);
      }
      return false;
    case KEY_CODE_ENTER:
      return launcher_activate_selected(self);
    case KEY_CODE_ESCAPE:
      return true;
    case KEY_CODE_NONE:
    default:
      break;
  }

  if (event->text[0] != 0 && !event->ctrl && !event->alt && !event->super) {
    if (text_edit_insert(&self->edit, event->text)) {
      launcher_refresh_results(self);
    }
  }

  return false;
}
