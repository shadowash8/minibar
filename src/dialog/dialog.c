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
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wayland-client.h>
#include <wlr-layer-shell-unstable-v1.h>

#include <base/i18n.h>
#include <base/string_utils.h>
#include <config/config.h>
#include <gfx/gfx.h>
#include <gfx/image.h>
#include <input/events.h>
#include <text/text_renderer.h>
#include <ui/dialog_factory.h>
#include <ui/text_edit.h>
#include <wayland/shm.h>

#define LOG_MODULE "dialog"
#define LOG_ENABLE_DBG 0
#include <base/log.h>

// Color used for error messages.
#define DIALOG_ERROR_COLOR 0xff7766ffU

// Minimum width of the password entry field (in multiples of the font size).
#define ENTRY_MIN_WIDTH_FONT_SIZES 14

// UTF-8 encoded bullet (U+2022), used for masking secret input.
static const char BULLET[] = "\xe2\x80\xa2";

enum dialog_type_t {
  DIALOG_TYPE_QUESTION,
  DIALOG_TYPE_PASSWORD,
};

// Number of content rows (above the buttons) for each dialog type.
static const int QUESTION_ROWS = 1;
static const int PASSWORD_ROWS = 4;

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
  enum dialog_type_t type;
  char* question;
  int content_w;
  int content_rows;
  const char* btn1_text;
  const char* btn2_text;
  enum dialog_response_t btn1_response;
  enum dialog_response_t btn2_response;
  dialog_callback_t callback;
  dialog_password_callback_t password_callback;
  void* user_data;

  // Password dialog state.
  char* identity;
  char* prompt;
  char* status;
  bool status_is_error;
  bool input_enabled;
  bool echo;
  text_edit_t edit;
  int text_scroll;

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
  int row_h;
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

static int dialog_line_height(text_renderer_t* txt) {
  return text_renderer_font_size(txt) * 5 / 2;
}

static dialog_layout_t dialog_compute_layout(text_renderer_t* txt,
                                             int content_w,
                                             int content_rows,
                                             const char* btn1_text,
                                             const char* btn2_text) {
  int font_size = text_renderer_font_size(txt);
  int line_height = dialog_line_height(txt);
  int pad_x = line_height;
  int pad_y = line_height / 3;
  int button_pad = line_height * 3 / 4;

  int txt1_w = text_renderer_measure_string(txt, btn1_text);
  int txt2_w = text_renderer_measure_string(txt, btn2_text);
  int buttons_w = txt1_w + txt2_w + (2 * button_pad * 2);
  int tot_w = content_w;
  if (buttons_w > tot_w) {
    tot_w = buttons_w;
  }
  tot_w += 2 * pad_x;

  int row_h = line_height;
  int button_h = line_height;
  int button_y = pad_y + (content_rows * (row_h + pad_y));
  int tot_h = button_y + button_h + pad_y;

  int btn_area_w = tot_w - (2 * pad_x);
  int btn_spacing = pad_x;
  int btn1_w = txt1_w + (2 * button_pad);
  int btn2_w = txt2_w + (2 * button_pad);
  int buttons_total_w = btn1_w + btn_spacing + btn2_w;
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

static dialog_layout_t dialog_layout(const dialog_t* self) {
  return dialog_compute_layout(
      self->txt, self->content_w, self->content_rows, self->btn1_text, self->btn2_text);
}

static int dialog_row_y(const dialog_layout_t* layout, int row) {
  return layout->pad_y + (row * (layout->row_h + layout->pad_y));
}

static int dialog_baseline(const dialog_layout_t* layout, int h) {
  return (h * 4 + layout->font_size * 3) / 8;
}

static int clamp_int(int value, int lo, int hi) {
  if (value < lo) {
    return lo;
  }
  return value > hi ? hi : value;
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

static void dialog_wipe_input(dialog_t* self) {
  explicit_bzero(&self->edit, sizeof(self->edit));
  text_edit_init(&self->edit);
  self->text_scroll = 0;
}

// Invoke the dialog callback with the given response and mark the dialog as responded.
static void dialog_respond(dialog_t* self, enum dialog_response_t response) {
  self->responded = true;
  if (self->type == DIALOG_TYPE_PASSWORD) {
    dialog_wipe_input(self);
    if (self->password_callback != NULL) {
      self->password_callback(self->user_data, NULL);
    }
  } else if (self->callback != NULL) {
    self->callback(self->user_data, response);
  }
}

// Send the entered text to the password callback (the dialog stays open).
static void dialog_submit(dialog_t* self) {
  if (!self->input_enabled || self->responded) {
    return;
  }

  // Move the secret out of the dialog state before invoking the callback.
  char secret[TEXT_EDIT_MAX_BYTES + 1];
  memcpy(secret, text_edit_text(&self->edit), sizeof(secret));
  dialog_wipe_input(self);
  self->input_enabled = false;
  free(self->status);
  self->status = NULL;
  self->got_input_event = true;

  dialog_password_callback_t callback = self->password_callback;
  void* user_data = self->user_data;
  if (callback != NULL) {
    callback(user_data, secret);
  }

  explicit_bzero(secret, sizeof(secret));
}

// Activate the focused button. Returns true if the dialog should be closed.
static bool dialog_activate_button(dialog_t* self, int button) {
  if (button == 0) {
    self->focused_button = 0;
    self->got_input_event = true;
    dialog_respond(self, self->btn1_response);
    return true;
  }
  if (button == 1) {
    self->focused_button = 1;
    self->got_input_event = true;
    if (self->type == DIALOG_TYPE_PASSWORD) {
      dialog_submit(self);
      return false;
    }
    dialog_respond(self, self->btn2_response);
    return true;
  }
  return false;
}

static bool dialog_password_key(dialog_t* self, const key_event_t* event) {
  if (event->key == KEY_CODE_ENTER) {
    dialog_submit(self);
    return false;
  }

  if (!self->input_enabled) {
    return false;
  }

  bool changed = false;
  switch (event->key) {
    case KEY_CODE_LEFT:
      changed = text_edit_left(&self->edit);
      break;
    case KEY_CODE_RIGHT:
      changed = text_edit_right(&self->edit);
      break;
    case KEY_CODE_HOME:
      changed = text_edit_home(&self->edit);
      break;
    case KEY_CODE_END:
      changed = text_edit_end(&self->edit);
      break;
    case KEY_CODE_BACKSPACE:
      changed = text_edit_backspace(&self->edit);
      break;
    case KEY_CODE_DELETE:
      changed = text_edit_delete(&self->edit);
      break;
    case KEY_CODE_NONE:
      if (event->text[0] != 0 && !event->ctrl && !event->alt && !event->super) {
        changed = text_edit_insert(&self->edit, event->text);
      }
      break;
    default:
      break;
  }

  if (changed) {
    self->got_input_event = true;
  }
  return false;
}

//-------------------------------------------------------------------------------------------------
// Construction.
//-------------------------------------------------------------------------------------------------

static dialog_t* dialog_create_common(struct wl_compositor* compositor,
                                      struct zwlr_layer_shell_v1* layer_shell,
                                      struct wl_output* output,
                                      struct wl_shm* shm,
                                      int center_x,
                                      int center_y,
                                      text_renderer_t* txt,
                                      const config_t* cfg,
                                      const dialog_t* init) {
  dialog_t* self = (dialog_t*)malloc(sizeof(dialog_t));
  if (self == NULL) {
    return NULL;
  }
  *self = *init;
  self->compositor = compositor;
  self->layer_shell = layer_shell;
  self->output = output;
  self->shm = shm;
  self->txt = txt;
  self->cfg = cfg;

  // Calculate the dialog geometry (requires the text renderer).
  dialog_layout_t layout = dialog_layout(self);
  self->x = center_x - (layout.dialog_width / 2);
  self->y = center_y - (layout.dialog_height / 2);
  self->width = layout.dialog_width;
  self->height = layout.dialog_height;
  self->focused_button = 1;
  text_edit_init(&self->edit);

  struct wl_surface* surf = wl_compositor_create_surface(compositor);
  if (surf == NULL) {
    free(self);
    return NULL;
  }

  struct zwlr_layer_surface_v1* layer = zwlr_layer_shell_v1_get_layer_surface(
      layer_shell, surf, output, ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY, "minibar-dialog");

  zwlr_layer_surface_v1_set_anchor(
      layer, ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP | ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT);
  zwlr_layer_surface_v1_set_margin(layer, self->y, 0, 0, self->x);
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

  // Determine the dialog button properties based on the dialog kind.
  (void)kind;
  dialog_t init = {
      .type = DIALOG_TYPE_QUESTION,
      .question = strdup(question),
      .content_w = text_renderer_measure_string(txt, question),
      .content_rows = QUESTION_ROWS,
      .btn1_text = _("Cancel"),
      .btn2_text = _("OK"),
      .btn1_response = DIALOG_RESPONSE_CANCEL,
      .btn2_response = DIALOG_RESPONSE_OK,
      .callback = callback,
      .user_data = user_data,
  };
  if (init.question == NULL) {
    return NULL;
  }

  dialog_t* self = dialog_create_common(
      compositor, layer_shell, output, shm, center_x, center_y, txt, cfg, &init);
  if (self == NULL) {
    free(init.question);
  }
  return self;
}

dialog_t* dialog_create_password(struct wl_compositor* compositor,
                                 struct zwlr_layer_shell_v1* layer_shell,
                                 struct wl_output* output,
                                 struct wl_shm* shm,
                                 int center_x,
                                 int center_y,
                                 text_renderer_t* txt,
                                 const config_t* cfg,
                                 const char* message,
                                 const char* username,
                                 dialog_password_callback_t callback,
                                 void* user_data) {
  if (compositor == NULL || layer_shell == NULL || txt == NULL || cfg == NULL || message == NULL ||
      username == NULL) {
    return NULL;
  }

  char identity[256];
  snprintf(identity, sizeof(identity), _("Authenticating as %s"), username);

  dialog_t init = {
      .type = DIALOG_TYPE_PASSWORD,
      .question = strdup(message),
      .identity = strdup(identity),
      .content_rows = PASSWORD_ROWS,
      .btn1_text = _("Cancel"),
      .btn2_text = _("Authenticate"),
      .btn1_response = DIALOG_RESPONSE_CANCEL,
      .btn2_response = DIALOG_RESPONSE_OK,
      .password_callback = callback,
      .user_data = user_data,
  };
  if (init.question == NULL || init.identity == NULL) {
    free(init.question);
    free(init.identity);
    return NULL;
  }

  // The content must fit the message, the identity and the entry row.
  const int font_size = text_renderer_font_size(txt);
  const int entry_w = text_renderer_measure_string(txt, _("Password:")) + font_size +
                      (ENTRY_MIN_WIDTH_FONT_SIZES * font_size);
  int content_w = text_renderer_measure_string(txt, message);
  const int identity_w = text_renderer_measure_string(txt, identity);
  if (identity_w > content_w) {
    content_w = identity_w;
  }
  if (entry_w > content_w) {
    content_w = entry_w;
  }
  init.content_w = content_w;

  dialog_t* self = dialog_create_common(
      compositor, layer_shell, output, shm, center_x, center_y, txt, cfg, &init);
  if (self == NULL) {
    free(init.question);
    free(init.identity);
  }
  return self;
}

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
  if (self->surf != NULL) {
    wl_surface_destroy(self->surf);
    self->surf = NULL;
  }

  dialog_wipe_input(self);
  free(self->question);
  free(self->identity);
  free(self->prompt);
  free(self->status);
  free(self);
}

struct wl_surface* dialog_get_surface(dialog_t* self) {
  return self != NULL ? self->surf : NULL;
}

void dialog_set_prompt(dialog_t* self, const char* prompt, bool echo) {
  if (self == NULL || self->type != DIALOG_TYPE_PASSWORD) {
    return;
  }
  free(self->prompt);
  self->prompt = prompt != NULL ? strdup(prompt) : NULL;
  self->echo = echo;
  self->input_enabled = true;
  dialog_wipe_input(self);
  self->got_input_event = true;
}

void dialog_set_status(dialog_t* self, const char* text, bool is_error) {
  if (self == NULL || self->type != DIALOG_TYPE_PASSWORD) {
    return;
  }
  free(self->status);
  self->status = text != NULL && text[0] != 0 ? strdup(text) : NULL;
  self->status_is_error = is_error;
  self->got_input_event = true;
}

//-------------------------------------------------------------------------------------------------
// Rendering.
//-------------------------------------------------------------------------------------------------

static void dialog_draw_centered(dialog_t* self,
                                 image_t* img,
                                 const dialog_layout_t* layout,
                                 int row,
                                 const char* text,
                                 uint32_t color) {
  text_renderer_draw_string(self->txt,
                            img,
                            text,
                            self->width / 2,
                            dialog_row_y(layout, row) + dialog_baseline(layout, layout->row_h),
                            color,
                            TEXT_ANCHOR_CENTER,
                            NULL,
                            NULL);
}

static void dialog_draw_entry(dialog_t* self,
                              image_t* img,
                              const dialog_layout_t* layout,
                              int row) {
  const uint32_t fg = self->cfg->menu_color_fg;
  const int row_y = dialog_row_y(layout, row);
  const int baseline = dialog_baseline(layout, layout->row_h);

  // Prompt label (strip trailing whitespace, e.g. "Password: ").
  char label[128];
  const char* prompt;
  if (self->prompt != NULL) {
    snprintf(label, sizeof(label), "%s", self->prompt);
    size_t label_len = strlen(label);
    while ((label_len > 0) && is_whitespace(label[label_len - 1])) {
      label[--label_len] = 0;
    }
    // Some PAM prompts are not translated. We run them through our translation (after trimming so
    // that e.g. "Password:" matches the msgid in the translation catalogs).
    prompt = _(label);
  } else {
    prompt = _("Password:");
  }
  text_renderer_draw_string(
      self->txt, img, prompt, layout->pad_x, row_y + baseline, fg, TEXT_ANCHOR_LEFT, NULL, NULL);

  // Entry field.
  const int label_w = text_renderer_measure_string(self->txt, prompt);
  const int field_x = layout->pad_x + label_w + layout->font_size;
  const int field_w = self->width - layout->pad_x - field_x;
  const int field_h = layout->row_h;
  if (field_w < 1) {
    return;
  }

  const uint32_t border = self->input_enabled ? self->cfg->menu_color_focus
                                              : gfx_mean_color(self->cfg->menu_color_bg1, fg);
  gfx_fill_rect(img, field_x, row_y, field_w, field_h, border);
  gfx_fill_rect(img,
                field_x + 1,
                row_y + 1,
                field_w - 2,
                field_h - 2,
                gfx_mean_color(self->cfg->menu_color_bg1, self->cfg->menu_color_bg2));

  // A clipped sub-view over the field interior.
  image_t field_img = {
      .width = field_w - 2,
      .height = field_h - 2,
      .byte_stride = img->byte_stride,
      .pixels = img->pixels + ((ptrdiff_t)(row_y + 1) * img->byte_stride) +
                ((ptrdiff_t)(field_x + 1) * 4),
      .pixels_are_owned = false,
  };

  // Build the displayed text (masked unless echo is enabled), up to and including the cursor.
  char shown[(TEXT_EDIT_MAX_BYTES * (sizeof(BULLET) - 1)) + 1];
  char prefix[sizeof(shown)];
  const char* text = text_edit_text(&self->edit);
  const size_t cursor = text_edit_cursor(&self->edit);
  if (self->echo) {
    snprintf(shown, sizeof(shown), "%s", text);
    memcpy(prefix, text, cursor);
    prefix[cursor] = 0;
  } else {
    size_t shown_len = 0;
    size_t prefix_len = 0;
    for (size_t i = 0; text[i] != 0; ++i) {
      // Count codepoints (skip UTF-8 continuation bytes).
      if (((unsigned char)text[i] & 0xc0U) == 0x80U) {
        continue;
      }
      memcpy(&shown[shown_len], BULLET, sizeof(BULLET) - 1);
      shown_len += sizeof(BULLET) - 1;
      if (i < cursor) {
        prefix_len = shown_len;
      }
    }
    shown[shown_len] = 0;
    memcpy(prefix, shown, prefix_len);
    prefix[prefix_len] = 0;
  }

  const int text_pad = layout->font_size / 2;
  const int caret_x = text_renderer_measure_string(self->txt, prefix);
  int available = field_img.width - (2 * text_pad) - 2;
  if (available < 1) {
    available = 1;
  }
  int scroll = self->text_scroll;
  if (caret_x - scroll > available) {
    scroll = caret_x - available;
  } else if (caret_x < scroll) {
    scroll = caret_x;
  }
  const int total_width = text_renderer_measure_string(self->txt, shown);
  scroll = clamp_int(scroll, 0, total_width > available ? total_width - available : 0);
  self->text_scroll = scroll;

  text_renderer_draw_string(self->txt,
                            &field_img,
                            shown,
                            text_pad - scroll,
                            baseline - 1,
                            fg,
                            TEXT_ANCHOR_LEFT,
                            NULL,
                            NULL);

  if (self->input_enabled) {
    int caret_w = layout->font_size / 10;
    if (caret_w < 1) {
      caret_w = 1;
    }
    const int caret_max_x = field_img.width > caret_w ? field_img.width - caret_w : 0;
    const int draw_caret_x = clamp_int(text_pad + caret_x - scroll, 0, caret_max_x);
    int caret_y = (field_img.height - layout->font_size) / 2;
    if (caret_y < 0) {
      caret_y = 0;
    }
    gfx_fill_rect(&field_img, draw_caret_x, caret_y, caret_w, layout->font_size, fg);
  }

  explicit_bzero(shown, sizeof(shown));
  explicit_bzero(prefix, sizeof(prefix));
}

static void dialog_draw_button(dialog_t* self,
                               image_t* img,
                               const dialog_layout_t* layout,
                               int index,
                               int x,
                               int w,
                               const char* text) {
  if (self->focused_button == index) {
    gfx_fill_rect(img, x, layout->button_y, w, layout->button_h, self->cfg->menu_color_focus);
  }
  text_renderer_draw_string(self->txt,
                            img,
                            text,
                            x + (w / 2),
                            layout->button_y + dialog_baseline(layout, layout->button_h),
                            self->cfg->menu_color_fg,
                            TEXT_ANCHOR_CENTER,
                            NULL,
                            NULL);
}

static void dialog_draw(dialog_t* self, image_t* img) {
  gfx_fill_vertical_gradient(img, self->cfg->menu_color_bg1, self->cfg->menu_color_bg2);

  const dialog_layout_t layout = dialog_layout(self);
  const uint32_t fg = self->cfg->menu_color_fg;

  // The question / message text (centered).
  dialog_draw_centered(self, img, &layout, 0, self->question, fg);

  if (self->type == DIALOG_TYPE_PASSWORD) {
    dialog_draw_centered(
        self, img, &layout, 1, self->identity, gfx_mean_color(fg, self->cfg->menu_color_bg1));
    dialog_draw_entry(self, img, &layout, 2);
    if (self->status != NULL) {
      dialog_draw_centered(
          self, img, &layout, 3, self->status, self->status_is_error ? DIALOG_ERROR_COLOR : fg);
    }
  }

  dialog_draw_button(self, img, &layout, 0, layout.btn1_x, layout.btn1_w, self->btn1_text);
  dialog_draw_button(self, img, &layout, 1, layout.btn2_x, layout.btn2_w, self->btn2_text);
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
      dialog_draw(self, buf->img);
      wl_surface_damage_buffer(self->surf, 0, 0, buf_width, buf_height);
    }
  }

  wl_surface_commit(self->surf);
}

//-------------------------------------------------------------------------------------------------
// Input.
//-------------------------------------------------------------------------------------------------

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

  if (self->type == DIALOG_TYPE_PASSWORD) {
    return dialog_password_key(self, event);
  }

  switch (event->key) {
    case KEY_CODE_LEFT:
      self->focused_button = 0;
      self->got_input_event = true;
      break;
    case KEY_CODE_RIGHT:
      self->focused_button = 1;
      self->got_input_event = true;
      break;
    case KEY_CODE_ENTER:
      return dialog_activate_button(self, self->focused_button);
    default:
      break;
  }
  return false;
}
