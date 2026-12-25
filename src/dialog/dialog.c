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

#include "dialog_internal.h"

#include <stdbool.h>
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
#include <gfx/image.h>
#include <input/events.h>
#include <text/text_renderer.h>
#include <wayland/scale.h>
#include <wayland/shm.h>

//-------------------------------------------------------------------------------------------------
// Private.
//-------------------------------------------------------------------------------------------------

#define DIALOG_SLIDE_MS 100  // Duration of the slide into place when opening.

static void dialog_render(dialog_t* self);

// Set the position of the dialog, offset downwards by a slide offset. The margins position the
// surface, so they include the shadow around the dialog content.
static void dialog_apply_margin(dialog_t* self, int offset) {
  int margin = self->y - self->frame.top;
  if (self->cfg->bar_position == BAR_POSITION_BOTTOM) {
    margin += offset;
  } else {
    margin -= offset;
  }
  const int top_margin = wayland_scale_to_logical(margin, self->scale_120);
  const int left_margin = wayland_scale_to_logical(self->x - self->frame.left, self->scale_120);
  zwlr_layer_surface_v1_set_margin(self->layer, top_margin, 0, 0, left_margin);
}

static void dialog_frame_callback(void* data, struct wl_callback* cb, uint32_t time) {
  (void)time;

  dialog_t* self = (dialog_t*)data;

  wl_callback_destroy(cb);
  self->frame_callback = NULL;

  dialog_render(self);
}

static const struct wl_callback_listener dialog_frame_listener = {
    .done = &dialog_frame_callback,
};

static void dialog_layer_surface_configure(void* data,
                                           struct zwlr_layer_surface_v1* surface,
                                           uint32_t serial,
                                           uint32_t w,
                                           uint32_t h) {
  dialog_t* self = (dialog_t*)data;
  zwlr_layer_surface_v1_ack_configure(surface, serial);

  // Only the dialog content takes pointer input, not the shadow.
  self->logical_width = (int)w;
  self->logical_height = (int)h;
  popup_frame_set_logical_surface_size(&self->frame, (int)w, (int)h);
  popup_frame_set_input_region(&self->frame, self->compositor, self->surf, true);

  self->configured = true;
  slide_start(&self->slide);

  dialog_render(self);
}

static void dialog_layer_surface_closed(void* data, struct zwlr_layer_surface_v1* surface) {
  (void)surface;
  dialog_t* self = (dialog_t*)data;
  self->configured = false;
}

static const struct zwlr_layer_surface_v1_listener dialog_layer_surface_listener = {
    .configure = &dialog_layer_surface_configure,
    .closed = &dialog_layer_surface_closed,
};

static dialog_layout_t dialog_compute_layout(text_renderer_t* txt,
                                             int content_w,
                                             int content_rows,
                                             int content_h,
                                             const char* btn1_text,
                                             const char* btn2_text) {
  int font_size = text_renderer_font_size(txt);
  int line_height = dialog_line_height(txt);
  int pad_x = (line_height * 2) / 3;
  int pad_y = line_height / 3;
  int button_pad = line_height * 3 / 4;

  const bool has_btn1 = btn1_text != NULL;
  int txt1_w = has_btn1 ? text_renderer_measure_string(txt, btn1_text) : 0;
  int txt2_w = text_renderer_measure_string(txt, btn2_text);
  int btn_spacing = has_btn1 ? pad_x : 0;
  int btn1_w = has_btn1 ? txt1_w + (2 * button_pad) : 0;
  int btn2_w = txt2_w + (2 * button_pad);
  int buttons_total_w = btn1_w + btn_spacing + btn2_w;
  int buttons_w = buttons_total_w - btn_spacing;
  int tot_w = content_w;
  if (buttons_w > tot_w) {
    tot_w = buttons_w;
  }
  tot_w += 2 * pad_x;

  int row_h = line_height;
  int button_h = line_height;
  if (content_rows > 0) {
    content_h = content_rows * (row_h + pad_y);
  }
  int button_y = pad_y + content_h;
  int tot_h = button_y + button_h + pad_y;

  int btn_area_w = tot_w - (2 * pad_x);
  int btn1_x = pad_x + ((btn_area_w - buttons_total_w) / 2);
  int btn2_x = btn1_x + btn1_w + btn_spacing;

  return (dialog_layout_t){
      .font_size = font_size,
      .row_h = row_h,
      .button_h = button_h,
      .pad_x = pad_x,
      .pad_y = pad_y,
      .button_pad = button_pad,
      .dialog_width = tot_w,
      .dialog_height = tot_h,
      .btn1_x = btn1_x,
      .btn1_w = btn1_w,
      .btn2_x = btn2_x,
      .btn2_w = btn2_w,
      .button_y = button_y,
  };
}

// Return the index of the button at the given position (0 = left/Cancel, 1 = right/OK), or -1 if
// the position is not on a button.
static int dialog_button_at_pos(const dialog_t* self, int x, int y) {
  dialog_layout_t layout = dialog_layout(self);

  if (y < layout.button_y || y >= layout.button_y + layout.button_h) {
    return -1;
  }
  if (x >= layout.btn1_x && x < layout.btn1_x + layout.btn1_w) {
    return 0;
  }
  if (x >= layout.btn2_x && x < layout.btn2_x + layout.btn2_w) {
    return 1;
  }
  return -1;
}

static void dialog_respond(dialog_t* self, enum dialog_response_t response) {
  self->responded = true;
  self->ops->respond(self, response);
}

static void dialog_draw_button(dialog_t* self,
                               image_t* img,
                               const dialog_layout_t* layout,
                               int index,
                               int x,
                               int w,
                               const char* text) {
  if (self->focused_button == index) {
    gfx_blend_rect(img, x, layout->button_y, w, layout->button_h, self->cfg->popup_color_focus);
  } else {
    gfx_draw_rect(img, x, layout->button_y, w, layout->button_h, self->cfg->popup_color_focus);
  }
  text_renderer_draw_string(self->txt,
                            img,
                            text,
                            x + (w / 2),
                            layout->button_y + dialog_baseline(layout, layout->button_h),
                            self->cfg->popup_color_fg,
                            TEXT_ANCHOR_CENTER,
                            NULL,
                            NULL);
}

static void dialog_draw(dialog_t* self, image_t* img) {
  gfx_fill_vertical_gradient(img, self->cfg->popup_color_bg_top, self->cfg->popup_color_bg_bottom);

  const dialog_layout_t layout = dialog_layout(self);

  self->ops->draw_content(self, img, &layout);

  if (self->btn1_text != NULL) {
    dialog_draw_button(self, img, &layout, 0, layout.btn1_x, layout.btn1_w, self->btn1_text);
  }
  dialog_draw_button(self, img, &layout, 1, layout.btn2_x, layout.btn2_w, self->btn2_text);
}

// Compute a hash of everything that dialog_draw() depends on.
static uint64_t dialog_visual_hash(const dialog_t* self) {
  uint64_t h = hash_combine_int(0, self->frame.width);
  h = hash_combine_int(h, self->frame.height);
  h = hash_combine_int(h, self->focused_button);
  if (self->ops->visual_hash != NULL) {
    h = self->ops->visual_hash(self, h);
  }
  return h;
}

static void dialog_render(dialog_t* self) {
  if (self == NULL || !self->configured) {
    return;
  }

  if (self->frame_callback != NULL) {
    return;
  }

  self->frame_callback = wl_surface_frame(self->surf);
  wl_callback_add_listener(self->frame_callback, &dialog_frame_listener, self);

  // Only re-draw the dialog if its visual state differs from the last drawn frame.
  const uint64_t hash = dialog_visual_hash(self);
  if ((self->shm_pool == NULL) || (hash != self->last_drawn_hash)) {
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

      // Render the dialog into the content area, then round its corners and draw the shadow.
      image_t view = popup_frame_content(&self->frame, buf->img);
      dialog_draw(self, &view);
      popup_frame_finish(&self->frame, buf->img);
      wl_surface_damage_buffer(self->surf, 0, 0, buf_width, buf_height);
      self->last_drawn_hash = hash;
    }
  }

  int offset = 0;
  if (slide_update(&self->slide, &offset)) {
    dialog_apply_margin(self, offset);
  }

  wl_surface_commit(self->surf);
}

// Activate the focused button. Returns true if the dialog should be closed.
static bool dialog_activate_button(dialog_t* self, int button) {
  if (button == 0) {
    self->focused_button = 0;
    dialog_respond(self, self->btn1_response);
    return true;
  }
  if (button == 1) {
    self->focused_button = 1;
    if (self->ops->activate_primary != NULL) {
      return self->ops->activate_primary(self);
    }
    dialog_respond(self, self->btn2_response);
    return true;
  }
  return false;
}

static void dialog_update_pointer(dialog_t* self, double x, double y) {
  int bx = wayland_scale_double_to_buffer(x, self->scale_120);
  int by = wayland_scale_double_to_buffer(y, self->scale_120);
  popup_frame_to_content(&self->frame, &bx, &by);
  self->mouse_x = bx;
  self->mouse_y = by;

  // Only move the focus when a button is hovered, so that it is never lost.
  const int button = dialog_button_at_pos(self, bx, by);
  if (button >= 0) {
    self->focused_button = button;
  }
}

//-------------------------------------------------------------------------------------------------
// Protected (internal API).
//-------------------------------------------------------------------------------------------------

int dialog_line_height(text_renderer_t* txt) {
  return (text_renderer_font_size(txt) * 5) / 2;
}

dialog_layout_t dialog_layout(const dialog_t* self) {
  if (self == NULL) {
    return (dialog_layout_t){0};
  }

  return dialog_compute_layout(self->txt,
                               self->content_w,
                               self->content_rows,
                               self->content_h,
                               self->btn1_text,
                               self->btn2_text);
}

int dialog_row_y(const dialog_layout_t* layout, int row) {
  if (layout == NULL) {
    return 0;
  }

  return layout->pad_y + (row * (layout->row_h + layout->pad_y));
}

int dialog_baseline(const dialog_layout_t* layout, int h) {
  if (layout == NULL) {
    return 0;
  }

  return ((h * 4) + (layout->font_size * 3)) / 8;
}

bool dialog_init(dialog_t* self,
                 const dialog_ops_t* ops,
                 const dialog_content_t* content,
                 struct wl_compositor* compositor,
                 struct zwlr_layer_shell_v1* layer_shell,
                 struct wp_viewporter* viewporter,
                 struct wl_output* output,
                 struct wl_shm* shm,
                 int center_x,
                 int center_y,
                 int scale_120,
                 text_renderer_t* txt,
                 box_shadow_t* shadow,
                 const config_t* cfg) {
  if (self == NULL || viewporter == NULL) {
    return false;
  }

  scale_120 = wayland_scale_normalize(scale_120);
  self->ops = ops;
  self->compositor = compositor;
  self->layer_shell = layer_shell;
  self->output = output;
  self->shm = shm;
  self->scale_120 = scale_120;
  self->txt = txt;
  self->cfg = cfg;
  self->content_w = content->content_w;
  self->content_rows = content->content_rows;
  self->content_h = content->content_h;
  self->btn1_text = content->btn1_text;
  self->btn2_text = content->btn2_text;
  self->btn1_response = content->btn1_response;
  self->btn2_response = content->btn2_response;

  // Calculate the dialog geometry (requires the text renderer).
  dialog_layout_t layout = dialog_layout(self);
  popup_frame_init(&self->frame, shadow, GFX_CORNERS_ALL);
  popup_frame_set_scale(&self->frame, scale_120);
  int logical_w = 0;
  int logical_h = 0;
  (void)popup_frame_set_content_size_aligned(
      &self->frame, layout.dialog_width, layout.dialog_height, &logical_w, &logical_h);
  self->logical_width = logical_w;
  self->logical_height = logical_h;
  const int buf_center_x = wayland_scale_to_buffer(center_x, scale_120);
  const int buf_center_y = wayland_scale_to_buffer(center_y, scale_120);
  self->x = buf_center_x - (self->frame.width / 2);
  self->y = buf_center_y - (self->frame.height / 2);
  self->focused_button = 1;

  struct wl_surface* surf = wl_compositor_create_surface(compositor);
  if (surf == NULL) {
    return false;
  }
  self->surf = surf;

  struct wp_viewport* viewport = wp_viewporter_get_viewport(viewporter, surf);
  if (viewport == NULL) {
    wl_surface_destroy(surf);
    self->surf = NULL;
    return false;
  }
  self->viewport = viewport;

  struct zwlr_layer_surface_v1* layer = zwlr_layer_shell_v1_get_layer_surface(
      layer_shell, surf, output, ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY, "minibar-dialog");
  if (layer == NULL) {
    wp_viewport_destroy(viewport);
    self->viewport = NULL;
    wl_surface_destroy(surf);
    self->surf = NULL;
    return false;
  }
  self->layer = layer;

  // The dialog rises into place.
  const int slide_distance = text_renderer_font_size(txt);
  slide_init(&self->slide, slide_distance, DIALOG_SLIDE_MS);
  zwlr_layer_surface_v1_set_anchor(
      layer, ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP | ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT);
  dialog_apply_margin(self, slide_offset(&self->slide));
  zwlr_layer_surface_v1_set_size(layer, (uint32_t)logical_w, (uint32_t)logical_h);
  zwlr_layer_surface_v1_set_exclusive_zone(layer, 0);

  // Take keyboard focus so the dialog can be navigated with the keyboard.
  zwlr_layer_surface_v1_set_keyboard_interactivity(
      layer, ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_EXCLUSIVE);

  zwlr_layer_surface_v1_add_listener(layer, &dialog_layer_surface_listener, self);
  wl_surface_commit(surf);

  return true;
}

void dialog_draw_centered(dialog_t* self,
                          image_t* img,
                          const dialog_layout_t* layout,
                          int row,
                          const char* text,
                          color_t color) {
  if (self == NULL) {
    return;
  }

  text_renderer_draw_string(self->txt,
                            img,
                            text,
                            self->frame.width / 2,
                            dialog_row_y(layout, row) + dialog_baseline(layout, layout->row_h),
                            color,
                            TEXT_ANCHOR_CENTER,
                            NULL,
                            NULL);
}

//-------------------------------------------------------------------------------------------------
// Public API.
//-------------------------------------------------------------------------------------------------

void dialog_destroy(dialog_t* self) {
  if (self == NULL) {
    return;
  }

  if (!self->responded) {
    dialog_respond(self, DIALOG_RESPONSE_CANCEL);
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

  if (self->ops->destroy != NULL) {
    self->ops->destroy(self);
  }
  free(self);
}

struct wl_surface* dialog_get_surface(dialog_t* self) {
  return self != NULL ? self->surf : NULL;
}

bool dialog_is_modal(const dialog_t* self) {
  return self != NULL && self->ops->modal;
}

void dialog_pointer_enter(dialog_t* self, double x, double y) {
  if (self == NULL) {
    return;
  }
  dialog_update_pointer(self, x, y);
}

void dialog_pointer_leave(dialog_t* self) {
  if (self == NULL) {
    return;
  }
  // Nothing to do: the focused button is kept until the pointer returns.
  (void)self;
}

void dialog_pointer_move(dialog_t* self, double x, double y) {
  if (self == NULL) {
    return;
  }
  dialog_update_pointer(self, x, y);
}

bool dialog_pointer_click(dialog_t* self) {
  if (self == NULL || self->responded) {
    return false;
  }
  return dialog_activate_button(self, dialog_button_at_pos(self, self->mouse_x, self->mouse_y));
}

bool dialog_key(dialog_t* self, const key_event_t* event) {
  if (self == NULL || event == NULL || self->responded) {
    return false;
  }

  // Closing without a response cancels the dialog.
  if (event->key == KEY_CODE_ESCAPE) {
    return true;
  }

  if (self->ops->key != NULL) {
    return self->ops->key(self, event);
  }

  switch (event->key) {
    case KEY_CODE_LEFT:
      if (self->btn1_text != NULL) {
        self->focused_button = 0;
      }
      break;
    case KEY_CODE_RIGHT:
      self->focused_button = 1;
      break;
    case KEY_CODE_ENTER:
      return dialog_activate_button(self, self->focused_button);
    default:
      break;
  }
  return false;
}
