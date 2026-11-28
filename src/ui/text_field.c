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

#include <ui/text_field.h>

#include <stddef.h>
#include <string.h>

#include <gfx/gfx.h>
#include <gfx/image.h>
#include <text/text_renderer.h>
#include <ui/text_edit.h>

static int clamp_int(int value, int lo, int hi) {
  if (value < lo) {
    return lo;
  }
  return value > hi ? hi : value;
}

int text_field_height(int font_size) {
  const int height = font_size * 5 / 2;
  return height < 3 ? 3 : height;
}

int text_field_pad(int font_size) {
  const int pad = font_size / 2;
  return pad < 1 ? 1 : pad;
}

void text_field_draw(text_renderer_t* txt,
                     image_t* img,
                     const text_field_style_t* style,
                     const char* text,
                     size_t caret,
                     int* scroll) {
  if (style->width < 3 || style->height < 3) {
    return;
  }

  // Frame and background.
  gfx_fill_rect(img, style->x, style->y, style->width, style->height, style->border_color);
  gfx_fill_rect(
      img, style->x + 1, style->y + 1, style->width - 2, style->height - 2, style->bg_color);

  // A clipped sub-view over the area inside the border.
  const int inner_width = style->width - 2;
  const int inner_height = style->height - 2;
  image_t field_img = {
      .width = inner_width,
      .height = inner_height,
      .byte_stride = img->byte_stride,
      .pixels = img->pixels + ((ptrdiff_t)(style->y + 1) * img->byte_stride) +
                ((ptrdiff_t)(style->x + 1) * 4),
      .pixels_are_owned = false,
  };

  const int font_size = text_renderer_font_size(txt);
  const int baseline = (inner_height * 4 + font_size * 3) / 8;

  // Measure the caret position.
  char prefix[(TEXT_EDIT_MAX_BYTES * 4) + 1];
  const size_t prefix_len = caret < sizeof(prefix) ? caret : sizeof(prefix) - 1;
  memcpy(prefix, text, prefix_len);
  prefix[prefix_len] = 0;
  const int caret_x = text_renderer_measure_string(txt, prefix);
  explicit_bzero(prefix, sizeof(prefix));

  // Scroll horizontally to keep the caret visible.
  int available = inner_width - (2 * style->pad) - 2;
  if (available < 1) {
    available = 1;
  }
  int offset = *scroll;
  if (caret_x - offset > available) {
    offset = caret_x - available;
  } else if (caret_x < offset) {
    offset = caret_x;
  }
  const int total_width = text_renderer_measure_string(txt, text);
  offset = clamp_int(offset, 0, total_width > available ? total_width - available : 0);
  *scroll = offset;

  const bool rtl = style->dir == TEXT_DIR_RTL;
  const int text_x = rtl ? (inner_width - style->pad + offset) : (style->pad - offset);
  text_renderer_draw_string(txt,
                            &field_img,
                            text,
                            text_x,
                            baseline,
                            style->color,
                            rtl ? TEXT_ANCHOR_RIGHT : TEXT_ANCHOR_LEFT,
                            NULL,
                            NULL);

  if (style->show_caret) {
    int caret_w = font_size / 10;
    if (caret_w < 1) {
      caret_w = 1;
    }
    const int caret_max_x = inner_width > caret_w ? inner_width - caret_w : 0;
    const int draw_caret_x =
        clamp_int(rtl ? (text_x - caret_x) : (text_x + caret_x), 0, caret_max_x);
    int caret_y = (inner_height - font_size) / 2;
    if (caret_y < 0) {
      caret_y = 0;
    }
    gfx_fill_rect(&field_img, draw_caret_x, caret_y, caret_w, font_size, style->color);
  }
}
