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
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <base/color.h>
#include <base/hash_utils.h>
#include <base/i18n.h>
#include <base/string_utils.h>
#include <config/config.h>
#include <gfx/gfx.h>
#include <gfx/image.h>
#include <input/events.h>
#include <text/text_bidi.h>
#include <text/text_renderer.h>
#include <ui/text_edit.h>
#include <ui/text_field.h>

//-------------------------------------------------------------------------------------------------
// Private.
//-------------------------------------------------------------------------------------------------

// Color used for error messages.
#define DIALOG_ERROR_COLOR 0xff7766ffU

// Minimum width of the password entry field (in multiples of the font size).
#define ENTRY_MIN_WIDTH_FONT_SIZES 14

// Number of content rows (above the buttons).
#define PASSWORD_ROWS 4

// UTF-8 encoded bullet (U+2022), used for masking secret input.
static const char BULLET[] = "\xe2\x80\xa2";

typedef struct {
  dialog_t base;
  char* message;
  char* identity;
  char* prompt;
  char* status;
  bool status_is_error;
  bool input_enabled;
  bool echo;
  text_edit_t edit;
  int text_scroll;
  uint32_t edit_generation;
  dialog_password_callback_t callback;
  void* user_data;
} password_dialog_t;

static void password_wipe_input(password_dialog_t* self) {
  explicit_bzero(&self->edit, sizeof(self->edit));
  text_edit_init(&self->edit);
  self->text_scroll = 0;
  ++self->edit_generation;
}

static void password_draw_entry(password_dialog_t* self,
                                image_t* img,
                                const dialog_layout_t* layout,
                                int row) {
  const dialog_t* base = &self->base;
  const color_t fg = base->cfg->popup_color_fg;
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
  const int prompt_w = text_renderer_measure_string(base->txt, prompt);
  const int prompt_x =
      (prompt_dir == TEXT_DIR_RTL) ? base->frame.width - layout->pad_x : layout->pad_x;

  // Draw the prompt text.
  text_renderer_draw_string(
      base->txt, img, prompt, prompt_x, row_y + baseline, fg, prompt_anchor, NULL, NULL);

  // Layout of the entry field.
  const int field_w = base->frame.width - prompt_w - (3 * layout->pad_x);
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

  const enum text_direction_t field_dir = (text[0] != 0) ? primary_text_dir(text) : prompt_dir;

  const text_field_style_t field_style = {
      .x = field_x,
      .y = row_y,
      .width = field_w,
      .height = field_h,
      .pad = text_field_pad(layout->font_size),
      .color = fg,
      .border_color = base->cfg->popup_color_focus,
      .bg_color = color_mean(base->cfg->popup_color_bg_top, base->cfg->popup_color_bg_bottom),
      .dir = field_dir,
      .show_caret = self->input_enabled,
  };
  text_field_draw(base->txt, img, &field_style, shown, caret, &self->text_scroll);

  explicit_bzero(shown, sizeof(shown));
}

static void password_draw_content(dialog_t* self, image_t* img, const dialog_layout_t* layout) {
  password_dialog_t* dialog = (password_dialog_t*)self;
  const color_t fg = self->cfg->popup_color_fg;

  dialog_draw_centered(self, img, layout, 0, dialog->message, fg);
  dialog_draw_centered(
      self, img, layout, 1, dialog->identity, color_mean(fg, self->cfg->popup_color_bg_top));
  password_draw_entry(dialog, img, layout, 2);
  if (dialog->status != NULL) {
    dialog_draw_centered(
        self, img, layout, 3, dialog->status, dialog->status_is_error ? DIALOG_ERROR_COLOR : fg);
  }
}

// Send the entered text to the password callback (the dialog stays open).
static void password_submit(password_dialog_t* self) {
  if (!self->input_enabled || self->base.responded) {
    return;
  }

  // Move the secret out of the dialog state before invoking the callback.
  char secret[TEXT_EDIT_MAX_BYTES + 1];
  memcpy(secret, text_edit_text(&self->edit), sizeof(secret));
  password_wipe_input(self);
  self->input_enabled = false;
  free(self->status);
  self->status = NULL;

  dialog_password_callback_t callback = self->callback;
  void* user_data = self->user_data;
  if (callback != NULL) {
    callback(user_data, secret);
  }

  explicit_bzero(secret, sizeof(secret));
}

static bool password_key(dialog_t* self, const key_event_t* event) {
  password_dialog_t* dialog = (password_dialog_t*)self;

  if (event->key == KEY_CODE_ENTER) {
    password_submit(dialog);
    return false;
  }

  if (!dialog->input_enabled) {
    return false;
  }

  bool changed = false;
  switch (event->key) {
    case KEY_CODE_LEFT:
      changed = text_edit_left(&dialog->edit);
      break;
    case KEY_CODE_RIGHT:
      changed = text_edit_right(&dialog->edit);
      break;
    case KEY_CODE_HOME:
      changed = text_edit_home(&dialog->edit);
      break;
    case KEY_CODE_END:
      changed = text_edit_end(&dialog->edit);
      break;
    case KEY_CODE_BACKSPACE:
      changed = text_edit_backspace(&dialog->edit);
      break;
    case KEY_CODE_DELETE:
      changed = text_edit_delete(&dialog->edit);
      break;
    case KEY_CODE_NONE:
      if (event->text[0] != 0 && !event->ctrl && !event->alt && !event->super) {
        changed = text_edit_insert(&dialog->edit, event->text);
      }
      break;
    default:
      break;
  }

  if (changed) {
    ++dialog->edit_generation;
  }
  return false;
}

static bool password_activate_primary(dialog_t* self) {
  password_submit((password_dialog_t*)self);
  return false;
}

static void password_respond(dialog_t* self, enum dialog_response_t response) {
  (void)response;
  password_dialog_t* dialog = (password_dialog_t*)self;
  password_wipe_input(dialog);
  if (dialog->callback != NULL) {
    dialog->callback(dialog->user_data, NULL);
  }
}

static uint64_t password_visual_hash(const dialog_t* self, uint64_t h) {
  const password_dialog_t* dialog = (const password_dialog_t*)self;
  h = hash_combine_str(h, dialog->prompt);
  h = hash_combine_str(h, dialog->status);
  h = hash_combine_bool(h, dialog->status_is_error);
  h = hash_combine_bool(h, dialog->input_enabled);
  h = hash_combine_bool(h, dialog->echo);
  h = hash_combine_int(h, dialog->edit_generation);
  return h;
}

static void password_destroy(dialog_t* self) {
  password_dialog_t* dialog = (password_dialog_t*)self;
  password_wipe_input(dialog);
  free(dialog->message);
  free(dialog->identity);
  free(dialog->prompt);
  free(dialog->status);
}

static const dialog_ops_t password_ops = {
    .modal = true,
    .draw_content = password_draw_content,
    .key = password_key,
    .activate_primary = password_activate_primary,
    .visual_hash = password_visual_hash,
    .respond = password_respond,
    .destroy = password_destroy,
};

//-------------------------------------------------------------------------------------------------
// Public API.
//-------------------------------------------------------------------------------------------------

dialog_t* dialog_create_password(struct wl_compositor* compositor,
                                 struct zwlr_layer_shell_v1* layer_shell,
                                 struct wp_viewporter* viewporter,
                                 struct wl_output* output,
                                 struct wl_shm* shm,
                                 int center_x,
                                 int center_y,
                                 int scale_120,
                                 text_renderer_t* txt,
                                 box_shadow_t* shadow,
                                 const config_t* cfg,
                                 const char* message,
                                 const char* username,
                                 dialog_password_callback_t callback,
                                 void* user_data) {
  if (compositor == NULL || layer_shell == NULL || viewporter == NULL || txt == NULL ||
      cfg == NULL || message == NULL || username == NULL) {
    return NULL;
  }

  char identity[256];
  snprintf(identity, sizeof(identity), _("Authenticating as %s"), username);

  password_dialog_t* self = calloc(1, sizeof(*self));
  if (self == NULL) {
    return NULL;
  }
  self->message = strdup(message);
  self->identity = strdup(identity);
  if (self->message == NULL || self->identity == NULL) {
    free(self->message);
    free(self->identity);
    free(self);
    return NULL;
  }
  self->callback = callback;
  self->user_data = user_data;
  text_edit_init(&self->edit);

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

  const dialog_content_t content = {
      .content_w = content_w,
      .content_rows = PASSWORD_ROWS,
      .btn1_text = _("Cancel"),
      .btn2_text = _("Authenticate"),
      .btn1_response = DIALOG_RESPONSE_CANCEL,
      .btn2_response = DIALOG_RESPONSE_OK,
  };

  if (!dialog_init(&self->base,
                   &password_ops,
                   &content,
                   compositor,
                   layer_shell,
                   viewporter,
                   output,
                   shm,
                   center_x,
                   center_y,
                   scale_120,
                   txt,
                   shadow,
                   cfg)) {
    free(self->message);
    free(self->identity);
    free(self);
    return NULL;
  }

  return &self->base;
}

void dialog_set_prompt(dialog_t* self, const char* prompt, bool echo) {
  if (self == NULL || self->ops != &password_ops) {
    return;
  }
  password_dialog_t* dialog = (password_dialog_t*)self;
  free(dialog->prompt);
  dialog->prompt = prompt != NULL ? strdup(prompt) : NULL;
  dialog->echo = echo;
  dialog->input_enabled = true;
  password_wipe_input(dialog);
}

void dialog_set_status(dialog_t* self, const char* text, bool is_error) {
  if (self == NULL || self->ops != &password_ops) {
    return;
  }
  password_dialog_t* dialog = (password_dialog_t*)self;
  free(dialog->status);
  dialog->status = text != NULL && text[0] != 0 ? strdup(text) : NULL;
  dialog->status_is_error = is_error;
}
