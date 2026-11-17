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

#include <ui/slider.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <gfx/gfx.h>
#include <text/text_renderer.h>

//-------------------------------------------------------------------------------------------------
// Private.
//-------------------------------------------------------------------------------------------------

#define TRACK_THICKNESS 2  // Thickness of the track line (px).
#define MIN_TRACK_CELLS 5  // Minimum knob travel, in units of the row height.
#define KNOB_WIDTH_DIV 5   // Knob width = height / KNOB_WIDTH_DIV.
#define KNOB_HEIGHT_NUM 2  // Knob height = height * KNOB_HEIGHT_NUM / KNOB_HEIGHT_DEN.
#define KNOB_HEIGHT_DEN 3

static int clamp_int(int value, int lo, int hi) {
  if (value < lo) {
    return lo;
  }
  return value > hi ? hi : value;
}

// Knob center x-coordinate for a value.
static int slider_knob_x(const slider_layout_t* layout, int value, int min_value, int max_value) {
  if (max_value <= min_value) {
    return layout->track_x;
  }
  const int v = clamp_int(value, min_value, max_value) - min_value;
  const int range = max_value - min_value;
  return layout->track_x + (((v * layout->track_w) + (range / 2)) / range);
}

static void draw_arrow(image_t* img,
                       text_renderer_t* txt,
                       const char* glyph,
                       int x,
                       int y,
                       int w,
                       int h,
                       uint32_t color) {
  const int base_y = y + (((h * 4) + (text_renderer_font_size(txt) * 3)) / 8);
  text_renderer_draw_string(
      txt, img, glyph, x + (w / 2), base_y, color, TEXT_ANCHOR_CENTER, NULL, NULL);
}

//-------------------------------------------------------------------------------------------------
// Public API.
//-------------------------------------------------------------------------------------------------

int slider_min_width(int height) {
  const slider_layout_t l = slider_layout(0, 0, 0, height);
  // Two arrow cells, the knob at both ends and the minimum travel.
  return (2 * l.arrow_w) + l.knob_w + (MIN_TRACK_CELLS * height);
}

slider_layout_t slider_layout(int x, int y, int width, int height) {
  slider_layout_t l = {
      .x = x,
      .y = y,
      .width = width,
      .height = height,
      .arrow_w = height,
      .knob_w = height / KNOB_WIDTH_DIV,
  };
  if (l.knob_w < 3) {
    l.knob_w = 3;
  }
  // The knob travels between the arrow cells, with half a knob of margin at each end so that the
  // knob never overlaps the arrows.
  const int inner_x = x + l.arrow_w;
  const int inner_w = width - (2 * l.arrow_w);
  l.track_x = inner_x + ((l.knob_w + 1) / 2);
  l.track_w = inner_w - l.knob_w;
  if (l.track_w < 1) {
    l.track_w = 1;
  }
  return l;
}

int slider_value_at(const slider_layout_t* layout, int x, int min_value, int max_value) {
  if (layout == NULL || max_value <= min_value) {
    return min_value;
  }
  const int offset = clamp_int(x - layout->track_x, 0, layout->track_w);
  const int range = max_value - min_value;
  // Round to the nearest value.
  return min_value + (((offset * range) + (layout->track_w / 2)) / layout->track_w);
}

enum slider_part_t slider_hit_test(const slider_layout_t* layout, int x, int y) {
  if (layout == NULL || x < layout->x || x >= layout->x + layout->width || y < layout->y ||
      y >= layout->y + layout->height) {
    return SLIDER_PART_NONE;
  }
  if (x < layout->x + layout->arrow_w) {
    return SLIDER_PART_DEC;
  }
  if (x >= layout->x + layout->width - layout->arrow_w) {
    return SLIDER_PART_INC;
  }
  return SLIDER_PART_TRACK;
}

void slider_draw(image_t* img,
                 text_renderer_t* txt,
                 const slider_layout_t* layout,
                 int value,
                 int min_value,
                 int max_value,
                 enum slider_part_t hovered,
                 bool enabled,
                 const slider_colors_t* colors) {
  if (img == NULL || txt == NULL || layout == NULL || colors == NULL) {
    return;
  }
  const uint32_t fg = enabled ? colors->fg : colors->dim;
  const uint32_t dim = colors->dim;

  // Arrow cells (the hovered one is highlighted).
  const int inc_x = layout->x + layout->width - layout->arrow_w;
  if (enabled && hovered == SLIDER_PART_DEC) {
    gfx_fill_rect(img, layout->x, layout->y, layout->arrow_w, layout->height, colors->focus);
  } else if (enabled && hovered == SLIDER_PART_INC) {
    gfx_fill_rect(img, inc_x, layout->y, layout->arrow_w, layout->height, colors->focus);
  }
  draw_arrow(img, txt, "‹", layout->x, layout->y, layout->arrow_w, layout->height, fg);
  draw_arrow(img, txt, "›", inc_x, layout->y, layout->arrow_w, layout->height, fg);

  // Track: the filled part up to the knob in the foreground color, the rest dimmed.
  const int knob_x = slider_knob_x(layout, value, min_value, max_value);
  const int track_y = layout->y + ((layout->height - TRACK_THICKNESS) / 2);
  const int track_end = layout->track_x + layout->track_w;
  gfx_fill_rect(img, layout->track_x, track_y, knob_x - layout->track_x, TRACK_THICKNESS, fg);
  gfx_fill_rect(img, knob_x, track_y, track_end - knob_x, TRACK_THICKNESS, dim);

  // Knob.
  const int knob_h = (layout->height * KNOB_HEIGHT_NUM) / KNOB_HEIGHT_DEN;
  gfx_fill_rect(img,
                knob_x - (layout->knob_w / 2),
                layout->y + ((layout->height - knob_h) / 2),
                layout->knob_w,
                knob_h,
                fg);
}
