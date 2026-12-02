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
// THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING
// BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND
// NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM,
// DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
// OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
//-------------------------------------------------------------------------------------------------

#include <gfx/gfx.h>

#include <minitest.h>
#include <stddef.h>
#include <stdint.h>

#include <gfx/image.h>
#include <gfx/mask.h>

//-------------------------------------------------------------------------------------------------
// Helpers.
//-------------------------------------------------------------------------------------------------

static void set_pixel(image_t* img, int x, int y, uint8_t b, uint8_t g, uint8_t r, uint8_t a) {
  uint8_t* pixel = img->pixels + ((ptrdiff_t)y * img->byte_stride) + ((ptrdiff_t)x * 4);
  pixel[0] = b;
  pixel[1] = g;
  pixel[2] = r;
  pixel[3] = a;
}

static void
check_pixel(const image_t* img, int x, int y, uint8_t b, uint8_t g, uint8_t r, uint8_t a) {
  const uint8_t* pixel = img->pixels + ((ptrdiff_t)y * img->byte_stride) + ((ptrdiff_t)x * 4);
  CHECK_EQ_INT(pixel[0], b);
  CHECK_EQ_INT(pixel[1], g);
  CHECK_EQ_INT(pixel[2], r);
  CHECK_EQ_INT(pixel[3], a);
}

// Check a pixel, allowing for a rounding error of one in each component.
static void check_pixel_near(const image_t* img, int x, int y, int b, int g, int r, int a) {
  const uint8_t* pixel = img->pixels + ((ptrdiff_t)y * img->byte_stride) + ((ptrdiff_t)x * 4);
  CHECK(pixel[0] >= b - 1 && pixel[0] <= b + 1);
  CHECK(pixel[1] >= g - 1 && pixel[1] <= g + 1);
  CHECK(pixel[2] >= r - 1 && pixel[2] <= r + 1);
  CHECK(pixel[3] >= a - 1 && pixel[3] <= a + 1);
}

static void fill_image(image_t* img, uint8_t b, uint8_t g, uint8_t r, uint8_t a) {
  for (int y = 0; y < img->height; ++y) {
    for (int x = 0; x < img->width; ++x) {
      set_pixel(img, x, y, b, g, r, a);
    }
  }
}

//-------------------------------------------------------------------------------------------------
// Unit tests.
//-------------------------------------------------------------------------------------------------

TEST_MAIN("gfx image drawing") {
  TEST_CASE("opaque source overwrites destination") {
    image_t* dst = image_create(3, 2, NULL, 0);
    image_t* src = image_create(2, 1, NULL, 0);
    CHECK(dst != NULL);
    CHECK(src != NULL);
    if (dst == NULL || src == NULL) {
      image_destroy(dst);
      image_destroy(src);
      return;
    }

    fill_image(dst, 10, 20, 30, 255);
    set_pixel(src, 0, 0, 1, 2, 3, 255);
    set_pixel(src, 1, 0, 4, 5, 6, 255);

    gfx_draw_image(dst, 1, 0, src);

    check_pixel(dst, 0, 0, 10, 20, 30, 255);
    check_pixel(dst, 1, 0, 1, 2, 3, 255);
    check_pixel(dst, 2, 0, 4, 5, 6, 255);
    check_pixel(dst, 0, 1, 10, 20, 30, 255);

    image_destroy(dst);
    image_destroy(src);
  }

  TEST_CASE("semi-transparent source is alpha blended") {
    image_t* dst = image_create(1, 1, NULL, 0);
    image_t* src = image_create(1, 1, NULL, 0);
    CHECK(dst != NULL);
    CHECK(src != NULL);
    if (dst == NULL || src == NULL) {
      image_destroy(dst);
      image_destroy(src);
      return;
    }

    set_pixel(dst, 0, 0, 10, 20, 30, 255);
    set_pixel(src, 0, 0, 100, 50, 25, 128);

    gfx_draw_image(dst, 0, 0, src);

    // Premultiplied source over an opaque destination.
    check_pixel(dst, 0, 0, 105, 60, 40, 255);

    image_destroy(dst);
    image_destroy(src);
  }

  TEST_CASE("transparent source leaves destination untouched") {
    image_t* dst = image_create(1, 1, NULL, 0);
    image_t* src = image_create(1, 1, NULL, 0);
    CHECK(dst != NULL);
    CHECK(src != NULL);
    if (dst == NULL || src == NULL) {
      image_destroy(dst);
      image_destroy(src);
      return;
    }

    set_pixel(dst, 0, 0, 10, 20, 30, 40);
    set_pixel(src, 0, 0, 0, 0, 0, 0);

    gfx_draw_image(dst, 0, 0, src);

    check_pixel(dst, 0, 0, 10, 20, 30, 40);

    image_destroy(dst);
    image_destroy(src);
  }

  TEST_CASE("negative coordinates clip the source") {
    image_t* dst = image_create(3, 3, NULL, 0);
    image_t* src = image_create(2, 2, NULL, 0);
    CHECK(dst != NULL);
    CHECK(src != NULL);
    if (dst == NULL || src == NULL) {
      image_destroy(dst);
      image_destroy(src);
      return;
    }

    fill_image(dst, 10, 20, 30, 255);
    set_pixel(src, 0, 0, 1, 1, 1, 255);
    set_pixel(src, 1, 0, 2, 2, 2, 255);
    set_pixel(src, 0, 1, 3, 3, 3, 255);
    set_pixel(src, 1, 1, 4, 4, 4, 255);

    gfx_draw_image(dst, -1, -1, src);

    // Only the bottom-right source pixel is visible at (0, 0).
    check_pixel(dst, 0, 0, 4, 4, 4, 255);
    check_pixel(dst, 1, 0, 10, 20, 30, 255);
    check_pixel(dst, 0, 1, 10, 20, 30, 255);

    image_destroy(dst);
    image_destroy(src);
  }

  TEST_CASE("drawing past the right and bottom edges is clipped") {
    image_t* dst = image_create(3, 3, NULL, 0);
    image_t* src = image_create(2, 2, NULL, 0);
    CHECK(dst != NULL);
    CHECK(src != NULL);
    if (dst == NULL || src == NULL) {
      image_destroy(dst);
      image_destroy(src);
      return;
    }

    fill_image(dst, 10, 20, 30, 255);
    set_pixel(src, 0, 0, 1, 1, 1, 255);
    set_pixel(src, 1, 0, 2, 2, 2, 255);
    set_pixel(src, 0, 1, 3, 3, 3, 255);
    set_pixel(src, 1, 1, 4, 4, 4, 255);

    gfx_draw_image(dst, 2, 2, src);

    // Only the top-left source pixel is visible at (2, 2).
    check_pixel(dst, 2, 2, 1, 1, 1, 255);
    check_pixel(dst, 1, 2, 10, 20, 30, 255);
    check_pixel(dst, 2, 1, 10, 20, 30, 255);

    image_destroy(dst);
    image_destroy(src);
  }

  TEST_CASE("null images are ignored") {
    image_t* dst = image_create(1, 1, NULL, 0);
    image_t* src = image_create(1, 1, NULL, 0);
    CHECK(dst != NULL);
    CHECK(src != NULL);
    if (dst == NULL || src == NULL) {
      image_destroy(dst);
      image_destroy(src);
      return;
    }

    set_pixel(dst, 0, 0, 10, 20, 30, 255);
    set_pixel(src, 0, 0, 1, 2, 3, 255);

    gfx_draw_image(NULL, 0, 0, src);
    gfx_draw_image(dst, 0, 0, NULL);
    check_pixel(dst, 0, 0, 10, 20, 30, 255);

    image_destroy(dst);
    image_destroy(src);
  }

  TEST_CASE("round corners clears the selected corners only") {
    image_t* img = image_create(20, 10, NULL, 0);
    CHECK(img != NULL);
    if (img == NULL) {
      return;
    }

    fill_image(img, 200, 200, 200, 200);
    gfx_round_corners(img, 4, GFX_CORNERS_BOTTOM);

    // The top corners are untouched.
    check_pixel(img, 0, 0, 200, 200, 200, 200);
    check_pixel(img, 19, 0, 200, 200, 200, 200);

    // The outermost pixels of the bottom corners are fully transparent.
    check_pixel(img, 0, 9, 0, 0, 0, 0);
    check_pixel(img, 19, 9, 0, 0, 0, 0);

    // Pixels inside of the radius are untouched.
    check_pixel(img, 4, 9, 200, 200, 200, 200);
    check_pixel(img, 0, 5, 200, 200, 200, 200);
    check_pixel(img, 3, 6, 200, 200, 200, 200);

    // The edge is anti-aliased (partially transparent), and the corners are symmetric.
    const uint8_t* left = img->pixels + ((ptrdiff_t)8 * img->byte_stride) + ((ptrdiff_t)1 * 4);
    const uint8_t* right = img->pixels + ((ptrdiff_t)8 * img->byte_stride) + ((ptrdiff_t)18 * 4);
    CHECK(left[3] > 0 && left[3] < 200);
    CHECK_EQ_INT(left[3], right[3]);

    image_destroy(img);
  }

  TEST_CASE("an image view draws to a part of the image") {
    image_t* img = image_create(20, 10, NULL, 0);
    CHECK(img != NULL);
    if (img == NULL) {
      return;
    }

    fill_image(img, 1, 2, 3, 4);
    image_t view = image_view(img, 5, 2, 10, 6);
    CHECK_EQ_INT(view.width, 10);
    CHECK_EQ_INT(view.height, 6);
    gfx_fill_rect(&view, -5, -5, 100, 100, 0x0a141eff);

    // The view is filled, and nothing outside of it.
    check_pixel(img, 5, 2, 30, 20, 10, 255);
    check_pixel(img, 14, 7, 30, 20, 10, 255);
    check_pixel(img, 4, 2, 1, 2, 3, 4);
    check_pixel(img, 5, 1, 1, 2, 3, 4);
    check_pixel(img, 15, 7, 1, 2, 3, 4);
    check_pixel(img, 14, 8, 1, 2, 3, 4);

    // Rounding the corners of the view leaves the corners of the image alone.
    gfx_round_corners(&view, 3, GFX_CORNERS_ALL);
    check_pixel(img, 5, 2, 0, 0, 0, 0);
    check_pixel(img, 14, 7, 0, 0, 0, 0);
    check_pixel(img, 9, 4, 30, 20, 10, 255);
    check_pixel(img, 0, 0, 1, 2, 3, 4);
    check_pixel(img, 19, 9, 1, 2, 3, 4);

    image_destroy(img);
  }

  TEST_CASE("an image view is clipped to the image") {
    image_t* img = image_create(8, 8, NULL, 0);
    CHECK(img != NULL);
    if (img == NULL) {
      return;
    }

    fill_image(img, 1, 2, 3, 4);
    image_t view = image_view(img, -2, 6, 5, 10);
    CHECK_EQ_INT(view.width, 3);
    CHECK_EQ_INT(view.height, 2);
    gfx_fill_rect(&view, 0, 0, 100, 100, 0x0a141eff);
    check_pixel(img, 0, 6, 30, 20, 10, 255);
    check_pixel(img, 2, 7, 30, 20, 10, 255);
    check_pixel(img, 3, 6, 1, 2, 3, 4);
    check_pixel(img, 0, 5, 1, 2, 3, 4);

    // A rectangle outside of the image gives an empty view, which can be drawn to.
    view = image_view(img, 8, 0, 4, 4);
    CHECK_EQ_INT(view.width, 0);
    CHECK_EQ_INT(view.height, 0);
    gfx_fill_rect(&view, 0, 0, 100, 100, 0x0a141eff);
    gfx_fill_vertical_gradient(&view, 0x0a141eff, 0x0a141eff);
    gfx_round_corners(&view, 2, GFX_CORNERS_ALL);
    check_pixel(img, 7, 0, 1, 2, 3, 4);
    CHECK_EQ_INT(image_view(NULL, 0, 0, 4, 4).width, 0);

    image_destroy(img);
  }

  TEST_CASE("round corners with zero radius is a no-op") {
    image_t* img = image_create(4, 4, NULL, 0);
    CHECK(img != NULL);
    if (img == NULL) {
      return;
    }

    fill_image(img, 1, 2, 3, 4);
    gfx_round_corners(img, 0, GFX_CORNERS_ALL);
    gfx_round_corners(NULL, 2, GFX_CORNERS_ALL);
    check_pixel(img, 0, 0, 1, 2, 3, 4);
    check_pixel(img, 3, 3, 1, 2, 3, 4);

    image_destroy(img);
  }

  TEST_CASE("a filled rectangle replaces the pixels") {
    image_t* img = image_create(8, 4, NULL, 0);
    CHECK(img != NULL);
    if (img == NULL) {
      return;
    }

    // A translucent color is stored as it is.
    fill_image(img, 200, 200, 200, 255);
    gfx_fill_rect(img, 1, 1, 6, 2, 0x10203080U);
    check_pixel(img, 1, 1, 0x30, 0x20, 0x10, 0x80);
    check_pixel(img, 6, 2, 0x30, 0x20, 0x10, 0x80);
    check_pixel(img, 0, 1, 200, 200, 200, 255);

    image_destroy(img);
  }

  TEST_CASE("a blended rectangle is composited over the pixels") {
    image_t* img = image_create(23, 4, NULL, 0);
    CHECK(img != NULL);
    if (img == NULL) {
      return;
    }

    // A half transparent color lets half of the destination through, for all pixels of the row
    // (i.e. regardless of how the row is split up by the implementation).
    fill_image(img, 200, 100, 50, 255);
    gfx_blend_rect(img, 1, 1, 21, 2, 0x10203080U);
    for (int x = 1; x < 22; ++x) {
      check_pixel(img, x, 1, 0x30 + 100, 0x20 + 50, 0x10 + 25, 0x80 + 127);
      check_pixel(img, x, 2, 0x30 + 100, 0x20 + 50, 0x10 + 25, 0x80 + 127);
    }
    check_pixel(img, 0, 1, 200, 100, 50, 255);
    check_pixel(img, 22, 2, 200, 100, 50, 255);
    check_pixel(img, 1, 0, 200, 100, 50, 255);
    check_pixel(img, 1, 3, 200, 100, 50, 255);

    // An opaque color covers the destination, and a transparent color leaves it alone.
    gfx_blend_rect(img, 0, 0, 2, 1, 0x0a141effU);
    check_pixel(img, 1, 0, 30, 20, 10, 255);
    gfx_blend_rect(img, 0, 3, 23, 1, 0x00000000U);
    check_pixel(img, 5, 3, 200, 100, 50, 255);

    // Clipping and missing images.
    gfx_blend_rect(img, -5, -5, 100, 100, 0x00000080U);
    check_pixel(img, 22, 3, 100, 50, 25, 255);
    gfx_blend_rect(NULL, 0, 0, 4, 4, 0x00000080U);

    image_destroy(img);
  }

  TEST_CASE("a rectangle border is composited over the pixels, once") {
    image_t* img = image_create(8, 6, NULL, 0);
    CHECK(img != NULL);
    if (img == NULL) {
      return;
    }

    fill_image(img, 200, 100, 50, 255);
    gfx_draw_rect(img, 1, 1, 6, 4, 0x00000080U);

    // The corners and the edges are blended once, and the inside is untouched.
    check_pixel(img, 1, 1, 100, 50, 25, 255);
    check_pixel(img, 6, 4, 100, 50, 25, 255);
    check_pixel(img, 3, 1, 100, 50, 25, 255);
    check_pixel(img, 1, 3, 100, 50, 25, 255);
    check_pixel(img, 6, 2, 100, 50, 25, 255);
    check_pixel(img, 3, 4, 100, 50, 25, 255);
    check_pixel(img, 2, 2, 200, 100, 50, 255);
    check_pixel(img, 0, 0, 200, 100, 50, 255);

    // Degenerate rectangles.
    gfx_draw_rect(img, 0, 0, 1, 1, 0x0a141effU);
    check_pixel(img, 0, 0, 30, 20, 10, 255);
    check_pixel(img, 1, 0, 200, 100, 50, 255);
    gfx_draw_rect(img, 0, 5, 3, 1, 0x00000080U);
    check_pixel(img, 1, 5, 100, 50, 25, 255);
    gfx_draw_rect(img, 0, 0, 0, 4, 0x0a141effU);
    check_pixel(img, 0, 1, 200, 100, 50, 255);

    image_destroy(img);
  }

  TEST_CASE("a mask is composited over the pixels") {
    // A row that is long enough for all the code paths of the implementation.
    enum { W = 23 };
    image_t* img = image_create(W, 2, NULL, 0);
    mask_t* mask = mask_create(W, 1);
    CHECK(img != NULL);
    CHECK(mask != NULL);
    if (img == NULL || mask == NULL) {
      return;
    }
    for (int x = 0; x < W; ++x) {
      mask->pixels[x] = (uint8_t)((x * 255) / (W - 1));
    }

    // An opaque color: dst = (dst * (255 - w) + color * w) / 255, within a rounding error.
    fill_image(img, 200, 100, 50, 255);
    gfx_draw_mask(img, 0, 0, mask, 0x204060ffU);
    for (int x = 0; x < W; ++x) {
      const int w = mask->pixels[x];
      check_pixel_near(img,
                       x,
                       0,
                       ((200 * (255 - w)) + (0x60 * w)) / 255,
                       ((100 * (255 - w)) + (0x40 * w)) / 255,
                       ((50 * (255 - w)) + (0x20 * w)) / 255,
                       255);
    }
    check_pixel(img, 0, 1, 200, 100, 50, 255);

    // A half transparent color lets the destination through, also where the mask is solid: the
    // destination is weighted by 1 - (w * alpha).
    fill_image(img, 200, 100, 50, 255);
    gfx_draw_mask(img, 0, 0, mask, 0x10203080U);
    for (int x = 0; x < W; ++x) {
      const int w = mask->pixels[x];
      const int inv = (255 * 255) - (w * 0x80);
      check_pixel_near(img,
                       x,
                       0,
                       ((200 * inv) + (0x30 * w * 255)) / (255 * 255),
                       ((100 * inv) + (0x20 * w * 255)) / (255 * 255),
                       ((50 * inv) + (0x10 * w * 255)) / (255 * 255),
                       ((255 * inv) + (0x80 * w * 255)) / (255 * 255));
    }
    check_pixel(img, 0, 0, 200, 100, 50, 255);
    check_pixel(img, W - 1, 0, 0x30 + 100, 0x20 + 50, 0x10 + 25, 0x80 + 127);

    // A transparent color leaves the destination alone (it never makes a hole in it).
    fill_image(img, 200, 100, 50, 255);
    gfx_draw_mask(img, 0, 0, mask, 0x00000000U);
    for (int x = 0; x < W; ++x) {
      check_pixel(img, x, 0, 200, 100, 50, 255);
    }

    mask_destroy(mask);
    image_destroy(img);
  }
}
