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

#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>

#include <base/color.h>
#include <gfx/gfx.h>
#include <gfx/icon_makers.h>
#include <gfx/mask.h>

//-------------------------------------------------------------------------------------------------
// Private.
//-------------------------------------------------------------------------------------------------

#define TRACK_THICKNESS 2   // Thickness of the track line (px).
#define MIN_TRAVEL_CELLS 5  // Minimum knob travel, in units of the slider height.
#define KNOB_RADIUS_DIV 4   // Knob radius = height / KNOB_RADIUS_DIV.
#define MIN_KNOB_RADIUS 2   // Minimum knob radius (px).

struct slider_s {
  int height;    // Height of the slider.
  int knob_r;    // Radius of the knob.
  mask_t* knob;  // The knob (a filled circle).
};

// The travel of the knob center for a slider placement.
typedef struct {
  int x;       // Knob center at the minimum value.
  int length;  // Distance to the knob center at the maximum value (at least 1).
} travel_t;

static int clamp_int(int value, int lo, int hi) {
  if (value < lo) {
    return lo;
  }
  return value > hi ? hi : value;
}

// The knob stays inside of the slider at both ends of its travel.
static travel_t slider_travel(const slider_t* self, int x, int width) {
  const int length = width - (2 * self->knob_r) - 1;
  return (travel_t){.x = x + self->knob_r, .length = length < 1 ? 1 : length};
}

//-------------------------------------------------------------------------------------------------
// Public API.
//-------------------------------------------------------------------------------------------------

slider_t* slider_create(int height) {
  slider_t* self = (slider_t*)malloc(sizeof(slider_t));
  if (self == NULL) {
    return NULL;
  }
  int r = height / KNOB_RADIUS_DIV;
  if (r < MIN_KNOB_RADIUS) {
    r = MIN_KNOB_RADIUS;
  }
  const int size = (2 * r) + 1;
  *self = (slider_t){
      .height = height,
      .knob_r = r,
      .knob = make_disc_icon(size, size, r, r, (float)r),
  };
  if (self->knob == NULL) {
    free(self);
    return NULL;
  }
  return self;
}

void slider_destroy(slider_t* self) {
  if (self == NULL) {
    return;
  }
  mask_destroy(self->knob);
  free(self);
}

int slider_min_width(const slider_t* self) {
  if (self == NULL) {
    return 0;
  }
  // The knob at both ends and the minimum travel.
  return (2 * self->knob_r) + 1 + (MIN_TRAVEL_CELLS * self->height);
}

int slider_value_at(const slider_t* self,
                    int x,
                    int width,
                    int pointer_x,
                    int min_value,
                    int max_value) {
  if (self == NULL || max_value <= min_value) {
    return min_value;
  }
  const travel_t travel = slider_travel(self, x, width);
  const int offset = clamp_int(pointer_x - travel.x, 0, travel.length);
  const int range = max_value - min_value;
  // Round to the nearest value.
  return min_value + (((offset * range) + (travel.length / 2)) / travel.length);
}

void slider_draw(const slider_t* self,
                 image_t* img,
                 int x,
                 int y,
                 int width,
                 int value,
                 int min_value,
                 int max_value,
                 color_t knob_color,
                 color_t track_color) {
  if (self == NULL || img == NULL) {
    return;
  }

  // Knob center for the value.
  const travel_t travel = slider_travel(self, x, width);
  int knob_x = travel.x;
  if (max_value > min_value) {
    const int v = clamp_int(value, min_value, max_value) - min_value;
    const int range = max_value - min_value;
    knob_x += ((v * travel.length) + (range / 2)) / range;
  }

  // Track: the filled part up to the knob in the knob color, the rest in the track color.
  const int center_y = y + (self->height / 2);
  const int track_y = center_y - (TRACK_THICKNESS / 2);
  gfx_blend_rect(img, x, track_y, knob_x - x, TRACK_THICKNESS, knob_color);
  gfx_blend_rect(img, knob_x, track_y, x + width - knob_x, TRACK_THICKNESS, track_color);

  // Knob.
  gfx_draw_mask(img, knob_x - self->knob_r, center_y - self->knob_r, self->knob, knob_color);
}
