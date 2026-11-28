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
#include <version.h>
#include <wayland-client.h>
#include <wlr-layer-shell-unstable-v1.h>

#include <base/hash_utils.h>
#include <base/i18n.h>
#include <base/string_utils.h>
#include <config/config.h>
#include <gfx/gfx.h>
#include <gfx/icon_makers.h>
#include <gfx/image.h>
#include <gfx/mask.h>
#include <input/events.h>
#include <system/sys_info.h>
#include <text/text_bidi.h>
#include <text/text_renderer.h>
#include <ui/dialog_factory.h>
#include <ui/slide.h>
#include <ui/text_edit.h>
#include <ui/text_field.h>
#include <wayland/shm.h>

#define LOG_MODULE "dialog"
#define LOG_ENABLE_DBG 0
#include <base/log.h>

// Color used for error messages.
#define DIALOG_ERROR_COLOR 0xff7766ffU
#define DIALOG_SLIDE_MS 100  // Duration of the slide into place when opening.

// Minimum width of the password entry field (in multiples of the font size).
#define ENTRY_MIN_WIDTH_FONT_SIZES 14

// About dialog metrics (in percent of the font size).
#define INFO_ROW_HEIGHT_PERC 160        // Height of a text row.
#define INFO_VALUE_MAX_WIDTH_PERC 3200  // Maximum width of a value.
#define INFO_ICON_ROWS 4                // Height (and width) of the icon, in text rows.
#define INFO_HEADER_ROWS 2              // The title and the version.
#define INFO_MAX_ROWS 7                 // Maximum number of information rows.
#define INFO_VALUE_SIZE 128             // Size of an information value (bytes).

static const char ABOUT_TITLE[] = "minibar";

// UTF-8 encoded horizontal ellipsis (U+2026), used for marking truncated text.
static const char ELLIPSIS[] = "\xe2\x80\xa6";

// UTF-8 encoded bullet (U+2022), used for masking secret input.
static const char BULLET[] = "\xe2\x80\xa2";

enum dialog_type_t {
  DIALOG_TYPE_QUESTION,
  DIALOG_TYPE_PASSWORD,
  DIALOG_TYPE_ABOUT,
};

// A row of system information in the about dialog.
typedef struct {
  const char* label;
  char value[INFO_VALUE_SIZE];
} info_row_t;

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
  int content_h;          // Height of the content, if it is not made up of content rows.
  const char* btn1_text;  // NULL for dialogs that only have one button.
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

  // About dialog state.
  mask_t* icon;
  info_row_t* info_rows;
  int info_row_count;
  int info_label_w;

  struct wl_surface* surf;
  struct zwlr_layer_surface_v1* layer;
  bool configured;
  slide_t slide;  // Slide into place, from below.

  struct wl_callback* frame_callback;

  shm_pool_t* shm_pool;
  int pool_width;
  int pool_height;

  int mouse_x;
  int mouse_y;
  uint32_t edit_generation;  // Bumped whenever the text input changes.
  uint64_t last_drawn_hash;  // Visual hash of the last drawn frame.
  int focused_button;
  bool responded;
};

//-------------------------------------------------------------------------------------------------
// Frame callback.
//-------------------------------------------------------------------------------------------------

static void dialog_render(dialog_t* self);

// Set the position of the dialog, offset downwards by a slide offset.
static void dialog_apply_margin(dialog_t* self, int offset) {
  int margin = self->y;
  if (self->cfg->bar_position == BAR_POSITION_BOTTOM) {
    margin += offset;
  } else {
    margin -= offset;
  }
  zwlr_layer_surface_v1_set_margin(self->layer, margin, 0, 0, self->x);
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

// The content is either content_rows rows or, if content_rows is zero, content_h pixels high.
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

static dialog_layout_t dialog_layout(const dialog_t* self) {
  return dialog_compute_layout(self->txt,
                               self->content_w,
                               self->content_rows,
                               self->content_h,
                               self->btn1_text,
                               self->btn2_text);
}

static int dialog_row_y(const dialog_layout_t* layout, int row) {
  return layout->pad_y + (row * (layout->row_h + layout->pad_y));
}

static int dialog_baseline(const dialog_layout_t* layout, int h) {
  return ((h * 4) + (layout->font_size * 3)) / 8;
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

static int info_row_height(int font_size) {
  return ((font_size * INFO_ROW_HEIGHT_PERC) + 50) / 100;
}

static int info_icon_size(int font_size) {
  return INFO_ICON_ROWS * info_row_height(font_size);
}

// Shorten a string (in place) until it is at most max_w pixels wide, marking the cut with an
// ellipsis. The string buffer must have room for the ellipsis.
static void info_fit_string(text_renderer_t* txt, char* str, int max_w) {
  size_t len = strlen(str);
  while (len > 0 && text_renderer_measure_string(txt, str) > max_w) {
    // Drop the last codepoint (skip UTF-8 continuation bytes).
    do {
      --len;
    } while (len > 0 && ((unsigned char)str[len] & 0xc0U) == 0x80U);
    memcpy(&str[len], ELLIPSIS, sizeof(ELLIPSIS));
  }
}

// Append a row to the about dialog, unless the value is missing. Returns the width of the value.
static int info_add_row(dialog_t* self,
                        text_renderer_t* txt,
                        const char* label,
                        const char* value) {
  if (value == NULL || value[0] == 0 || self->info_row_count >= INFO_MAX_ROWS) {
    return 0;
  }
  const int font_size = text_renderer_font_size(txt);
  info_row_t* row = &self->info_rows[self->info_row_count++];
  row->label = label;
  snprintf(row->value, sizeof(row->value) - sizeof(ELLIPSIS), "%s", value);
  info_fit_string(txt, row->value, (font_size * INFO_VALUE_MAX_WIDTH_PERC) / 100);

  const int label_w = text_renderer_measure_string(txt, label);
  if (label_w > self->info_label_w) {
    self->info_label_w = label_w;
  }
  return text_renderer_measure_string(txt, row->value);
}

typedef struct {
  uint64_t scale;
  const char* unit;
} size_unit_t;

static void human_size(const uint64_t x,
                       const size_unit_t* levels,
                       const size_t num_levels,
                       char* buf,
                       const size_t buf_size) {
  if (num_levels == 0U) {
    // Should never happen.
    return;
  }

  size_unit_t size_unit = levels[num_levels - 1];
  for (size_t k = 0U; (k + 1U) < num_levels; ++k) {
    // The displayed value is rounded to at most one decimal. Also promote to a larger unit when the
    // value would round up to it from the next smaller unit (half of a 0.1 display step), rather
    // than showing e.g. "1000 MB" or "1024 GiB".
    const uint64_t round_up = levels[k + 1].scale / 20U;
    if ((x + round_up) >= levels[k].scale) {
      size_unit = levels[k];
      break;
    }
  }

  const double display_value = (double)x / (double)size_unit.scale;
  const bool is_whole = ((int)((display_value * 10.0) + 0.5) % 10) == 0;
  snprintf(buf, buf_size, is_whole ? "%.0f %s" : "%.1f %s", display_value, size_unit.unit);
}

static void human_size_bin(const uint64_t x, char* buf, const size_t buf_size) {
  static const size_unit_t levels[] = {
      {UINT64_C(1) << 40, "TiB"},
      {UINT64_C(1) << 30, "GiB"},
      {UINT64_C(1) << 20, "MiB"},
  };
  human_size(x, levels, sizeof(levels) / sizeof(levels[0]), buf, buf_size);
}

static void human_size_dec(const uint64_t x, char* buf, const size_t buf_size) {
  static const size_unit_t levels[] = {
      {UINT64_C(1000000000000), "TB"},
      {UINT64_C(1000000000), "GB"},
      {UINT64_C(1000000), "MB"},
  };
  human_size(x, levels, sizeof(levels) / sizeof(levels[0]), buf, buf_size);
}

// Fill the about dialog with information about the system. Returns the width of the widest value.
static int info_add_system_rows(dialog_t* self, text_renderer_t* txt, const sys_info_t* sys) {
  // Processor: model, number of logical processors and architecture.
  char cpu_count[32] = "";
  if (sys->cpu_count > 1) {
    snprintf(cpu_count, sizeof(cpu_count), " \xc3\x97 %d", sys->cpu_count);
  }
  char cpu[INFO_VALUE_SIZE] = "";
  if (sys->cpu_model != NULL && sys->arch != NULL) {
    snprintf(cpu, sizeof(cpu), "%s%s  (%s)", sys->cpu_model, cpu_count, sys->arch);
  } else if (sys->cpu_model != NULL || sys->arch != NULL) {
    const char* name = sys->cpu_model != NULL ? sys->cpu_model : sys->arch;
    snprintf(cpu, sizeof(cpu), "%s%s", name, cpu_count);
  }

  // Memory is given in binary units and disk capacity in decimal units, as is customary.
  char ram[64] = "";
  if (sys->ram_bytes > 0U) {
    char ram_total[32] = "";
    human_size_bin(sys->ram_bytes, ram_total, sizeof(ram_total));
    if (sys->ram_used_bytes > 0U) {
      char ram_used[32] = "";
      human_size_bin(sys->ram_used_bytes, ram_used, sizeof(ram_used));
      snprintf(ram, sizeof(ram), "%s  (%s %s)", ram_total, ram_used, _("used"));
    } else {
      snprintf(ram, sizeof(ram), "%s", ram_total);
    }
  }
  char disk[32] = "";
  if (sys->disk_bytes > 0) {
    human_size_dec(sys->disk_bytes, disk, sizeof(disk));
  }

  // GPU, optionally with VRAM size.
  char gpu[INFO_VALUE_SIZE] = "";
  if (sys->gpu != NULL && sys->gpu_vram_bytes > 0U) {
    char vram[32] = "";
    human_size_bin(sys->gpu_vram_bytes, vram, sizeof(vram));
    snprintf(gpu, sizeof(gpu), "%s  (%s)", sys->gpu, vram);
  } else if (sys->gpu != NULL) {
    snprintf(gpu, sizeof(gpu), "%s", sys->gpu);
  }

  const struct {
    const char* label;
    const char* value;
  } rows[INFO_MAX_ROWS] = {
      {_("Computer"), sys->hostname},
      {_("Operating system"), sys->os_name},
      {_("Kernel"), sys->kernel},
      {_("Processor"), cpu},
      {_("Memory"), ram},
      {_("Disk"), disk},
      {_("Graphics"), gpu},
  };
  int value_w = 0;
  for (int i = 0; i < INFO_MAX_ROWS; ++i) {
    const int row_value_w = info_add_row(self, txt, rows[i].label, rows[i].value);
    if (row_value_w > value_w) {
      value_w = row_value_w;
    }
  }
  return value_w;
}

static void dialog_wipe_input(dialog_t* self) {
  explicit_bzero(&self->edit, sizeof(self->edit));
  text_edit_init(&self->edit);
  self->text_scroll = 0;
  ++self->edit_generation;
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
    dialog_respond(self, self->btn1_response);
    return true;
  }
  if (button == 1) {
    self->focused_button = 1;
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
    ++self->edit_generation;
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

  self->surf = surf;
  self->layer = layer;

  // The dialog rises into place.
  const int slide_distance = text_renderer_font_size(txt);
  slide_init(&self->slide, slide_distance, DIALOG_SLIDE_MS);
  zwlr_layer_surface_v1_set_anchor(
      layer, ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP | ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT);
  dialog_apply_margin(self, slide_offset(&self->slide));
  zwlr_layer_surface_v1_set_size(layer, (uint32_t)self->width, (uint32_t)self->height);
  zwlr_layer_surface_v1_set_exclusive_zone(layer, 0);

  // Take keyboard focus so the dialog can be navigated with the keyboard.
  zwlr_layer_surface_v1_set_keyboard_interactivity(
      layer, ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_EXCLUSIVE);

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

dialog_t* dialog_create_about(struct wl_compositor* compositor,
                              struct zwlr_layer_shell_v1* layer_shell,
                              struct wl_output* output,
                              struct wl_shm* shm,
                              int center_x,
                              int center_y,
                              text_renderer_t* txt,
                              const config_t* cfg) {
  if (compositor == NULL || layer_shell == NULL || txt == NULL || cfg == NULL) {
    return NULL;
  }

  const int font_size = text_renderer_font_size(txt);
  const int row_h = info_row_height(font_size);
  const int icon_size = info_icon_size(font_size);

  dialog_t init = {
      .type = DIALOG_TYPE_ABOUT,
      .icon = make_m_icon(icon_size, icon_size),
      .info_rows = (info_row_t*)calloc(INFO_MAX_ROWS, sizeof(info_row_t)),
      .btn2_text = _("Close"),
      .btn2_response = DIALOG_RESPONSE_OK,
  };

  dialog_t* self = NULL;
  sys_info_t* sys = sys_info_query();
  if (init.info_rows != NULL && sys != NULL) {
    // The text column must fit the title, the version and the table.
    const int value_w = info_add_system_rows(&init, txt, sys);
    int text_w = init.info_label_w + font_size + value_w;
    const int title_w = text_renderer_measure_string(txt, ABOUT_TITLE);
    if (title_w > text_w) {
      text_w = title_w;
    }
    const int version_w = text_renderer_measure_string(txt, MINIBAR_VERSION);
    if (version_w > text_w) {
      text_w = version_w;
    }
    const int icon_w = init.icon != NULL ? icon_size + dialog_line_height(txt) : 0;
    init.content_w = icon_w + text_w;

    // The header is followed by half a row of spacing. The content has half a row of spacing above
    // it and a full row below it.
    int text_h = ((INFO_HEADER_ROWS + init.info_row_count) * row_h) + (row_h / 2);
    if (init.icon != NULL && icon_size > text_h) {
      text_h = icon_size;
    }
    init.content_h = text_h + row_h + (row_h / 2);

    self = dialog_create_common(
        compositor, layer_shell, output, shm, center_x, center_y, txt, cfg, &init);
  }
  sys_info_destroy(sys);
  if (self == NULL) {
    mask_destroy(init.icon);
    free(init.info_rows);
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
  mask_destroy(self->icon);
  free(self->info_rows);
  free(self);
}

struct wl_surface* dialog_get_surface(dialog_t* self) {
  return self != NULL ? self->surf : NULL;
}

bool dialog_is_modal(const dialog_t* self) {
  return self != NULL && self->type == DIALOG_TYPE_PASSWORD;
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
}

void dialog_set_status(dialog_t* self, const char* text, bool is_error) {
  if (self == NULL || self->type != DIALOG_TYPE_PASSWORD) {
    return;
  }
  free(self->status);
  self->status = text != NULL && text[0] != 0 ? strdup(text) : NULL;
  self->status_is_error = is_error;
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
  const uint32_t fg = self->cfg->popup_color_fg;
  const int row_y = dialog_row_y(layout, row);
  const int baseline = dialog_baseline(layout, layout->row_h);

  // Get the prompt label (strip trailing whitespace, e.g. "Password: ").
  char prompt_raw[128];
  const char* prompt;
  if (self->prompt != NULL) {
    snprintf(prompt_raw, sizeof(prompt_raw), "%s", self->prompt);
    size_t prompt_raw_len = strlen(prompt_raw);
    while ((prompt_raw_len > 0) && is_whitespace(prompt_raw[prompt_raw_len - 1])) {
      prompt_raw[--prompt_raw_len] = 0;
    }
    // Some PAM prompts are not translated. We run them through our translation (after trimming so
    // that e.g. "Password:" matches the msgid in the translation catalogs).
    prompt = _(prompt_raw);
  } else {
    prompt = _("Password:");
  }

  // Layout of the prompt label.
  enum text_direction_t prompt_dir = primary_text_dir(prompt);
  enum text_anchor_t prompt_anchor =
      (prompt_dir == TEXT_DIR_RTL) ? TEXT_ANCHOR_RIGHT : TEXT_ANCHOR_LEFT;
  const int prompt_w = text_renderer_measure_string(self->txt, prompt);
  const int prompt_x = (prompt_dir == TEXT_DIR_RTL) ? self->width - layout->pad_x : layout->pad_x;

  // Draw the prompt text.
  text_renderer_draw_string(
      self->txt, img, prompt, prompt_x, row_y + baseline, fg, prompt_anchor, NULL, NULL);

  // Layout of the entry field.
  const int field_w = self->width - prompt_w - (3 * layout->pad_x);
  const int field_x =
      (prompt_dir == TEXT_DIR_RTL) ? layout->pad_x : prompt_x + prompt_w + layout->pad_x;
  const int field_h = text_field_height(layout->font_size);
  if (field_w < 1) {
    return;
  }

  // Build the displayed text (masked unless echo is enabled), and the caret offset in it.
  char shown[(TEXT_EDIT_MAX_BYTES * (sizeof(BULLET) - 1)) + 1];
  const char* text = text_edit_text(&self->edit);
  const size_t cursor = text_edit_cursor(&self->edit);
  size_t caret = self->echo ? cursor : 0;
  if (self->echo) {
    snprintf(shown, sizeof(shown), "%s", text);
  } else {
    size_t shown_len = 0;
    for (size_t i = 0; text[i] != 0; ++i) {
      // One bullet per codepoint (skip UTF-8 continuation bytes).
      if (((unsigned char)text[i] & 0xc0U) == 0x80U) {
        continue;
      }
      if (i < cursor) {
        caret = shown_len + sizeof(BULLET) - 1;
      }
      memcpy(&shown[shown_len], BULLET, sizeof(BULLET) - 1);
      shown_len += sizeof(BULLET) - 1;
    }
    shown[shown_len] = 0;
  }

  const text_field_style_t field_style = {
      .x = field_x,
      .y = row_y,
      .width = field_w,
      .height = field_h,
      .pad = text_field_pad(layout->font_size),
      .color = fg,
      .border_color = self->cfg->popup_color_focus,
      .bg_color = gfx_mean_color(self->cfg->popup_color_bg1, self->cfg->popup_color_bg2),
      .show_caret = self->input_enabled,
  };
  text_field_draw(self->txt, img, &field_style, shown, caret, &self->text_scroll);

  explicit_bzero(shown, sizeof(shown));
}

static void dialog_draw_about(dialog_t* self, image_t* img, const dialog_layout_t* layout) {
  const uint32_t fg = self->cfg->popup_color_fg;
  const uint32_t dimmed = gfx_mean_color(fg, self->cfg->popup_color_bg1);
  const int row_h = info_row_height(layout->font_size);
  const int baseline = dialog_baseline(layout, row_h);

  int x = layout->pad_x;
  int y = layout->pad_y + (row_h / 2);
  if (self->icon != NULL) {
    gfx_draw_mask(img, x, y, self->icon, fg);
    x += self->icon->width + layout->pad_x;
  }

  // Header.
  text_renderer_draw_string(
      self->txt, img, ABOUT_TITLE, x, y + baseline, fg, TEXT_ANCHOR_LEFT, NULL, NULL);
  y += row_h;
  text_renderer_draw_string(
      self->txt, img, MINIBAR_VERSION, x, y + baseline, dimmed, TEXT_ANCHOR_LEFT, NULL, NULL);
  y += row_h + (row_h / 2);

  // Information table.
  const int value_x = x + self->info_label_w + layout->font_size;
  for (int i = 0; i < self->info_row_count; ++i) {
    const info_row_t* row = &self->info_rows[i];
    text_renderer_draw_string(
        self->txt, img, row->label, x, y + baseline, dimmed, TEXT_ANCHOR_LEFT, NULL, NULL);
    text_renderer_draw_string(
        self->txt, img, row->value, value_x, y + baseline, fg, TEXT_ANCHOR_LEFT, NULL, NULL);
    y += row_h;
  }
}

static void dialog_draw_button(dialog_t* self,
                               image_t* img,
                               const dialog_layout_t* layout,
                               int index,
                               int x,
                               int w,
                               const char* text) {
  if (self->focused_button == index) {
    gfx_fill_rect(img, x, layout->button_y, w, layout->button_h, self->cfg->popup_color_focus);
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
  gfx_fill_vertical_gradient(img, self->cfg->popup_color_bg1, self->cfg->popup_color_bg2);

  const dialog_layout_t layout = dialog_layout(self);
  const uint32_t fg = self->cfg->popup_color_fg;

  if (self->type == DIALOG_TYPE_ABOUT) {
    dialog_draw_about(self, img, &layout);
  } else {
    // The question / message text (centered).
    dialog_draw_centered(self, img, &layout, 0, self->question, fg);
  }

  if (self->type == DIALOG_TYPE_PASSWORD) {
    dialog_draw_centered(
        self, img, &layout, 1, self->identity, gfx_mean_color(fg, self->cfg->popup_color_bg1));
    dialog_draw_entry(self, img, &layout, 2);
    if (self->status != NULL) {
      dialog_draw_centered(
          self, img, &layout, 3, self->status, self->status_is_error ? DIALOG_ERROR_COLOR : fg);
    }
  }

  if (self->btn1_text != NULL) {
    dialog_draw_button(self, img, &layout, 0, layout.btn1_x, layout.btn1_w, self->btn1_text);
  }
  dialog_draw_button(self, img, &layout, 1, layout.btn2_x, layout.btn2_w, self->btn2_text);

  const int radius = ((layout.font_size * self->cfg->popup_corner_radius) + 50) / 100;
  gfx_round_corners(img, radius, GFX_CORNERS_ALL);
}

// Compute a hash of everything that dialog_draw() depends on. The secret text itself is never
// hashed; edit_generation tracks changes to it.
static uint64_t dialog_visual_hash(const dialog_t* self) {
  uint64_t h = hash_combine_int(0, self->width);
  h = hash_combine_int(h, self->height);
  h = hash_combine_int(h, self->focused_button);
  h = hash_combine_str(h, self->prompt);
  h = hash_combine_str(h, self->status);
  h = hash_combine_bool(h, self->status_is_error);
  h = hash_combine_bool(h, self->input_enabled);
  h = hash_combine_bool(h, self->echo);
  h = hash_combine_int(h, self->edit_generation);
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
      self->last_drawn_hash = hash;
    }
  }

  int offset = 0;
  if (slide_update(&self->slide, &offset)) {
    dialog_apply_margin(self, offset);
  }

  wl_surface_commit(self->surf);
}

//-------------------------------------------------------------------------------------------------
// Input.
//-------------------------------------------------------------------------------------------------

static void dialog_update_pointer(dialog_t* self, int x, int y) {
  self->mouse_x = x;
  self->mouse_y = y;

  // Only move the focus when a button is hovered, so that it is never lost.
  const int button = dialog_button_at_pos(self, x, y);
  if (button >= 0) {
    self->focused_button = button;
  }
}

void dialog_pointer_enter(dialog_t* self, int x, int y) {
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

void dialog_pointer_move(dialog_t* self, int x, int y) {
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

  if (self->type == DIALOG_TYPE_PASSWORD) {
    return dialog_password_key(self, event);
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
      if (self->type == DIALOG_TYPE_ABOUT) {
        return true;
      }
      return dialog_activate_button(self, self->focused_button);
    default:
      break;
  }
  return false;
}
