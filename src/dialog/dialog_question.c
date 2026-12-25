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
#include <stdlib.h>
#include <string.h>

#include <base/i18n.h>
#include <config/config.h>
#include <gfx/image.h>
#include <text/text_renderer.h>

//-------------------------------------------------------------------------------------------------
// Private.
//-------------------------------------------------------------------------------------------------

// Number of content rows (above the buttons).
#define QUESTION_ROWS 1

typedef struct {
  dialog_t base;
  char* question;
  dialog_callback_t callback;
  void* user_data;
} question_dialog_t;

static void question_draw_content(dialog_t* self, image_t* img, const dialog_layout_t* layout) {
  const question_dialog_t* dialog = (const question_dialog_t*)self;
  dialog_draw_centered(self, img, layout, 0, dialog->question, self->cfg->popup_color_fg);
}

static void question_respond(dialog_t* self, enum dialog_response_t response) {
  question_dialog_t* dialog = (question_dialog_t*)self;
  if (dialog->callback != NULL) {
    dialog->callback(dialog->user_data, response);
  }
}

static void question_destroy(dialog_t* self) {
  question_dialog_t* dialog = (question_dialog_t*)self;
  free(dialog->question);
}

static const dialog_ops_t question_ops = {
    .modal = false,
    .draw_content = question_draw_content,
    .respond = question_respond,
    .destroy = question_destroy,
};

//-------------------------------------------------------------------------------------------------
// Public API.
//-------------------------------------------------------------------------------------------------

dialog_t* dialog_create(struct wl_compositor* compositor,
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
                        enum dialog_kind_t kind,
                        const char* question,
                        dialog_callback_t callback,
                        void* user_data) {
  if (compositor == NULL || layer_shell == NULL || viewporter == NULL || txt == NULL ||
      cfg == NULL || question == NULL) {
    return NULL;
  }

  // Determine the dialog button properties based on the dialog kind.
  (void)kind;

  question_dialog_t* self = calloc(1, sizeof(*self));
  if (self == NULL) {
    return NULL;
  }
  self->question = strdup(question);
  if (self->question == NULL) {
    free(self);
    return NULL;
  }
  self->callback = callback;
  self->user_data = user_data;

  const dialog_content_t content = {
      .content_w = text_renderer_measure_string(txt, question),
      .content_rows = QUESTION_ROWS,
      .btn1_text = _("Cancel"),
      .btn2_text = _("OK"),
      .btn1_response = DIALOG_RESPONSE_CANCEL,
      .btn2_response = DIALOG_RESPONSE_OK,
  };

  if (!dialog_init(&self->base,
                   &question_ops,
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
    free(self->question);
    free(self);
    return NULL;
  }

  return &self->base;
}
