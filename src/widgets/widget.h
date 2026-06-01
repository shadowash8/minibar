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

#ifndef MINIBAR_WIDGETS_WIDGET_H_
#define MINIBAR_WIDGETS_WIDGET_H_

#include <stdbool.h>

#include "../config.h"
#include "../image.h"
#include "../text.h"

#define WIDGET_SPACING 10

typedef struct widget_s widget_t;

struct widget_s {
  /// @brief Destroy the widget.
  /// @param self Widget instance.
  void (*destroy)(widget_t* self);

  /// @brief Update the widget state.
  /// @param self Widget instance.
  /// @returns true if the state has changed since the last call to update, otherwise false.
  bool (*update)(widget_t* self);

  /// @brief Draw the widget to the image.
  /// @param self Widget instance.
  /// @param img The target image to paint to.
  /// @param[in,out] right The x coordinate of the right edge of the widget. Updated with the
  /// rightmost x coordinate for the next widget to be drawn (i.e. the leftmost x coordinate of this
  /// widget).
  void (*draw)(widget_t* self, image_t* img, int* right);

  const config_t* cfg;
  text_t* txt;
};

static inline int widget_text_base_y_pos(widget_t* self, image_t* img) {
  // This magic tries to position the text at the vertical center of the image.
  return (img->height * 4 + text_font_size(self->txt) * 3) / 8;
}

#endif  // MINIBAR_WIDGETS_WIDGET_H_
