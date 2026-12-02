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

#include <gfx/box_shadow.h>

#include <minitest.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include <base/color.h>
#include <gfx/gfx.h>
#include <gfx/image.h>

// A typical popup: odd-sized content, with a shadow on all sides.
#define CONTENT_WIDTH 503
#define CONTENT_HEIGHT 357
#define SHADOW_SIZE 14
#define CORNER_RADIUS 10
#define SHADOW_COLOR 0x00000060U

// Create an image with opaque content that has rounded corners, as drawn by a popup.
static image_t* create_popup_image(const box_shadow_t* shadow) {
  int left;
  int right;
  int top;
  int bottom;
  box_shadow_extents(shadow, GFX_CORNERS_ALL, &left, &right, &top, &bottom);
  image_t* img = image_create(CONTENT_WIDTH + left + right, CONTENT_HEIGHT + top + bottom, NULL, 0);
  if (img != NULL) {
    memset(img->pixels, 0xff, (size_t)img->byte_stride * (size_t)img->height);
    image_t view = image_view(img, left, top, CONTENT_WIDTH, CONTENT_HEIGHT);
    gfx_round_corners(&view, CORNER_RADIUS, GFX_CORNERS_ALL);
  }
  return img;
}

BENCH_MAIN("box shadow") {
  // A new shadow color for every draw, so that nothing can be reused from the previous draw.
  BENCH_CASE("Popup 503x357 (cache miss)") {
    box_shadow_t* shadow = box_shadow_create();
    box_shadow_configure(shadow, SHADOW_SIZE, CORNER_RADIUS, SHADOW_COLOR);
    image_t* img = create_popup_image(shadow);
    color_t color = SHADOW_COLOR;

    BENCH_LOOP_BEGIN(200);
    color ^= 1U;
    box_shadow_configure(shadow, SHADOW_SIZE, CORNER_RADIUS, color);
    box_shadow_draw(shadow, img, GFX_CORNERS_ALL);
    BENCH_LOOP_END();

    // (cleanup)
    image_destroy(img);
    box_shadow_destroy(shadow);
  }

  // The same shadow for every draw.
  BENCH_CASE("Popup 503x357 (cached)") {
    box_shadow_t* shadow = box_shadow_create();
    box_shadow_configure(shadow, SHADOW_SIZE, CORNER_RADIUS, SHADOW_COLOR);
    image_t* img = create_popup_image(shadow);

    BENCH_LOOP_BEGIN(800);
    box_shadow_draw(shadow, img, GFX_CORNERS_ALL);
    BENCH_LOOP_END();

    // (cleanup)
    image_destroy(img);
    box_shadow_destroy(shadow);
  }
}
