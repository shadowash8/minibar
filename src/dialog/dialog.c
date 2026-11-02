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

#include <dialog/dialog.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <wayland-client.h>
#include <wlr-layer-shell-unstable-v1.h>

#include <base/i18n.h>
#include <config/config.h>
#include <gfx/gfx.h>
#include <text/text_renderer.h>
#include <ui/dialog_factory.h>
#include <wayland/shm.h>

#define LOG_MODULE "dialog"
#define LOG_ENABLE_DBG 0
#include <base/log.h>

struct dialog_s {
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
  const char* question;
  const char* btn1_text;
  const char* btn2_text;
  enum dialog_response_t btn1_response;
  enum dialog_response_t btn2_response;
  dialog_callback_t callback;
  void* user_data;

  struct wl_surface* surf;
  struct zwlr_layer_surface_v1* layer;
  bool configured;

  struct wl_callback* frame_callback;

  shm_pool_t* shm_pool;
  int pool_width;
  int pool_height;

  int mouse_x;
  int mouse_y;
  bool got_input_event;
  int focused_button;
  bool responded;
};

//-------------------------------------------------------------------------------------------------
// Frame callback.
//-------------------------------------------------------------------------------------------------

static void dialog_render(dialog_t* self);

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

//-------------------------------------------------------------------------------------------------
// Layer-surface callbacks.
//-------------------------------------------------------------------------------------------------

static void dialog_layer_surface_configure(void* data,
                                           struct zwlr_layer_surface_v1* surface,
                                           uint32_t serial,
                                           uint32_t w,
                                           uint32_t h) {
  dialog_t* self = (dialog_t*)data;
  zwlr_layer_surface_v1_ack_configure(surface, serial);

  self->width = (int)w;
  self->height = (int)h;
  self->configured = true;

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

//-------------------------------------------------------------------------------------------------
// Layout computation.
//-------------------------------------------------------------------------------------------------

typedef struct {
  int font_size;
  int question_h;
  int button_h;
  int pad_x;
  int pad_y;
  int button_pad;
  int dialog_width;
  int dialog_height;
  int btn1_x;
  int btn1_w;
  int btn2_x;
  int btn2_w;
  int button_y;
} dialog_layout_t;

static dialog_layout_t dialog_compute_layout(text_renderer_t* txt,
                                             const char* question,
                                             const char* btn1_text,
                                             const char* btn2_text) {
  int font_size = text_renderer_font_size(txt);
  int line_height = font_size * 5 / 2;
  int pad_x = line_height;
  int pad_y = line_height / 3;
  int button_pad = line_height * 3 / 4;

  int question_w = text_renderer_measure_string(txt, question);
  int txt1_w = text_renderer_measure_string(txt, btn1_text);
  int txt2_w = text_renderer_measure_string(txt, btn2_text);
  int buttons_w = txt1_w + txt2_w + (2 * button_pad * 2);
  int tot_w = question_w;
  if (buttons_w > tot_w) {
    tot_w = buttons_w;
  }
  tot_w += 2 * pad_x;

  int question_h = line_height;
  int button_h = line_height;
  int tot_h = pad_y + question_h + pad_y + button_h + pad_y;

  int btn_area_w = tot_w - (2 * pad_x);
  int btn_spacing = pad_x;
  int btn1_w = txt1_w + (2 * button_pad);
  int btn2_w = txt2_w + (2 * button_pad);
  int buttons_total_w = btn1_w + btn_spacing + btn2_w;
  int btn1_x = pad_x + ((btn_area_w - buttons_total_w) / 2);
  int btn2_x = btn1_x + btn1_w + btn_spacing;
  int button_y = pad_y + question_h + pad_y;

  return (dialog_layout_t){
      .font_size = font_size,
      .question_h = question_h,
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
  dialog_layout_t layout =
      dialog_compute_layout(self->txt, self->question, self->btn1_text, self->btn2_text);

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

// Invoke the dialog callback with the given response and mark the dialog as responded.
static void dialog_respond(dialog_t* self, enum dialog_response_t response) {
  self->responded = true;
  if (self->callback != NULL) {
    self->callback(self->user_data, response);
  }
}

//-------------------------------------------------------------------------------------------------
// Public API.
//-------------------------------------------------------------------------------------------------

dialog_t* dialog_create(struct wl_compositor* compositor,
                        struct zwlr_layer_shell_v1* layer_shell,
                        struct wl_output* output,
                        struct wl_shm* shm,
                        int center_x,
                        int center_y,
                        text_renderer_t* txt,
                        const config_t* cfg,
                        enum dialog_kind_t kind,
                        const char* question,
                        dialog_callback_t callback,
                        void* user_data) {
  if (compositor == NULL || layer_shell == NULL || txt == NULL || cfg == NULL || question == NULL) {
    return NULL;
  }

  dialog_t* self = (dialog_t*)malloc(sizeof(dialog_t));
  if (self == NULL) {
    return NULL;
  }

  // Determine the dialog button properties based on the dialog kind.
  (void)kind;
  const char* btn1_text = _("Cancel");
  enum dialog_response_t btn1_response = DIALOG_RESPONSE_CANCEL;
  const char* btn2_text = _("OK");
  enum dialog_response_t btn2_response = DIALOG_RESPONSE_OK;

  // Calculate the dialog geometry.
  dialog_layout_t layout = dialog_compute_layout(txt, question, btn1_text, btn2_text);
  int x = center_x - (layout.dialog_width / 2);
  int y = center_y - (layout.dialog_height / 2);

  *self = (dialog_t){
      .compositor = compositor,
      .layer_shell = layer_shell,
      .output = output,
      .shm = shm,
      .x = x,
      .y = y,
      .width = layout.dialog_width,
      .height = layout.dialog_height,
      .txt = txt,
      .cfg = cfg,
      .question = question,
      .btn1_text = btn1_text,
      .btn2_text = btn2_text,
      .btn1_response = btn1_response,
      .btn2_response = btn2_response,
      .callback = callback,
      .user_data = user_data,
      .configured = false,
      .focused_button = 1,
      .responded = false,
  };

  struct wl_surface* surf = wl_compositor_create_surface(compositor);
  if (surf == NULL) {
    free(self);
    return NULL;
  }

  struct zwlr_layer_surface_v1* layer = zwlr_layer_shell_v1_get_layer_surface(
      layer_shell, surf, output, ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY, "minibar-dialog");

  zwlr_layer_surface_v1_set_anchor(
      layer, ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP | ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT);
  zwlr_layer_surface_v1_set_margin(layer, y, 0, 0, x);
  zwlr_layer_surface_v1_set_size(layer, (uint32_t)self->width, (uint32_t)self->height);
  zwlr_layer_surface_v1_set_exclusive_zone(layer, 0);

  // Take keyboard focus so the dialog can be navigated with the keyboard.
  zwlr_layer_surface_v1_set_keyboard_interactivity(
      layer, ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_EXCLUSIVE);

  self->surf = surf;
  self->layer = layer;

  zwlr_layer_surface_v1_add_listener(layer, &dialog_layer_surface_listener, self);
  wl_surface_commit(surf);

  return self;
}

void dialog_destroy(dialog_t* self) {
  if (self == NULL) {
    return;
  }

  if (!self->responded && self->callback != NULL) {
    self->callback(self->user_data, DIALOG_RESPONSE_CANCEL);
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

struct wl_surface* dialog_get_surface(dialog_t* self) {
  return self != NULL ? self->surf : NULL;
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

      gfx_fill_vertical_gradient(buf->img, self->cfg->menu_color_bg1, self->cfg->menu_color_bg2);

      dialog_layout_t layout =
          dialog_compute_layout(self->txt, self->question, self->btn1_text, self->btn2_text);

      // Draw the question text (centered).
      int question_text_y = (layout.question_h * 4 + layout.font_size * 3) / 8;
      text_renderer_draw_string(self->txt,
                                buf->img,
                                self->question,
                                self->width / 2,
                                layout.pad_y + question_text_y,
                                self->cfg->menu_color_fg,
                                TEXT_ANCHOR_CENTER,
                                NULL,
                                NULL);

      // Draw the first button.
      if (self->focused_button == 0) {
        gfx_fill_rect(buf->img,
                      layout.btn1_x,
                      layout.button_y,
                      layout.btn1_w,
                      layout.button_h,
                      self->cfg->menu_color_focus);
      }
      int btn1_text_y = (layout.button_h * 4 + layout.font_size * 3) / 8;
      text_renderer_draw_string(self->txt,
                                buf->img,
                                self->btn1_text,
                                layout.btn1_x + (layout.btn1_w / 2),
                                layout.button_y + btn1_text_y,
                                self->cfg->menu_color_fg,
                                TEXT_ANCHOR_CENTER,
                                NULL,
                                NULL);

      // Draw the second button.
      if (self->focused_button == 1) {
        gfx_fill_rect(buf->img,
                      layout.btn2_x,
                      layout.button_y,
                      layout.btn2_w,
                      layout.button_h,
                      self->cfg->menu_color_focus);
      }
      text_renderer_draw_string(self->txt,
                                buf->img,
                                self->btn2_text,
                                layout.btn2_x + (layout.btn2_w / 2),
                                layout.button_y + btn1_text_y,
                                self->cfg->menu_color_fg,
                                TEXT_ANCHOR_CENTER,
                                NULL,
                                NULL);

      wl_surface_damage_buffer(self->surf, 0, 0, buf_width, buf_height);
    }
  }

  wl_surface_commit(self->surf);
}

void dialog_pointer_enter(dialog_t* self, int x, int y) {
  if (self == NULL) {
    return;
  }
  self->mouse_x = x;
  self->mouse_y = y;
  self->focused_button = dialog_button_at_pos(self, x, y);
  self->got_input_event = true;
}

void dialog_pointer_leave(dialog_t* self) {
  if (self == NULL) {
    return;
  }
  self->got_input_event = true;
}

void dialog_pointer_move(dialog_t* self, int x, int y) {
  if (self == NULL) {
    return;
  }
  self->mouse_x = x;
  self->mouse_y = y;
  self->focused_button = dialog_button_at_pos(self, x, y);
  self->got_input_event = true;
}

bool dialog_pointer_click(dialog_t* self) {
  if (self == NULL || self->responded) {
    return false;
  }

  int button = dialog_button_at_pos(self, self->mouse_x, self->mouse_y);
  if (button == 0) {
    self->focused_button = 0;
    self->got_input_event = true;
    dialog_respond(self, self->btn1_response);
    return true;
  }
  if (button == 1) {
    self->focused_button = 1;
    self->got_input_event = true;
    dialog_respond(self, self->btn2_response);
    return true;
  }

  return false;
}

void dialog_key_left(dialog_t* self) {
  if (self == NULL) {
    return;
  }
  self->focused_button = 0;
  self->got_input_event = true;
}

void dialog_key_right(dialog_t* self) {
  if (self == NULL) {
    return;
  }
  self->focused_button = 1;
  self->got_input_event = true;
}

bool dialog_key_activate(dialog_t* self) {
  if (self == NULL || self->responded) {
    return false;
  }

  if (self->focused_button == 0) {
    dialog_respond(self, self->btn1_response);
    return true;
  }
  if (self->focused_button == 1) {
    dialog_respond(self, self->btn2_response);
    return true;
  }

  return false;
}
