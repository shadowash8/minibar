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

#include <gfx/gfx.h>

#include <stddef.h>
#include <stdint.h>

#include <gfx/image.h>
#include <gfx/mask.h>
#include <minitest.h>

// Fill an image with opaque synthetic content.
static void fill_background(image_t* img) {
  for (int y = 0; y < img->height; ++y) {
    uint8_t* pix = img->pixels + ((ptrdiff_t)y * img->byte_stride);
    for (int x = 0; x < img->width; ++x) {
      pix[0] = (uint8_t)x;
      pix[1] = (uint8_t)y;
      pix[2] = (uint8_t)(x + y);
      pix[3] = 255U;
      pix += 4;
    }
  }
}

// Create a premultiplied source image. The alpha channel is a radial falloff, resembling a typical
// icon: an opaque center, an anti-aliased edge and transparent corners.
static image_t* create_source_image(int width, int height) {
  image_t* img = image_create(width, height, NULL, 0);
  if (img == NULL) {
    return NULL;
  }

  const int cx = width / 2;
  const int cy = height / 2;
  const int r_inner = (cx < cy ? cx : cy) * 3 / 4;
  const int r_outer = (cx < cy ? cx : cy);
  for (int y = 0; y < height; ++y) {
    uint8_t* pix = img->pixels + ((ptrdiff_t)y * img->byte_stride);
    for (int x = 0; x < width; ++x) {
      const int dx = x - cx;
      const int dy = y - cy;
      const int d2 = (dx * dx) + (dy * dy);
      uint32_t alpha;
      if (d2 <= r_inner * r_inner) {
        alpha = 255U;
      } else if (d2 >= r_outer * r_outer) {
        alpha = 0U;
      } else {
        alpha = (uint32_t)(255 * ((r_outer * r_outer) - d2) /
                           ((r_outer * r_outer) - (r_inner * r_inner)));
      }
      pix[0] = (uint8_t)(((uint32_t)(x * 7) & 255U) * alpha / 255U);
      pix[1] = (uint8_t)(((uint32_t)(y * 5) & 255U) * alpha / 255U);
      pix[2] = (uint8_t)(((uint32_t)(x + y) & 255U) * alpha / 255U);
      pix[3] = (uint8_t)alpha;
      pix += 4;
    }
  }

  return img;
}

static void run_bench(int src_w, int src_h, int x, int y, int iterations) {
  image_t* dst = image_create(256, 64, NULL, 0);
  image_t* src = create_source_image(src_w, src_h);
  if (dst != NULL && src != NULL) {
    fill_background(dst);

    BENCH_LOOP_BEGIN(iterations);
    gfx_draw_image(dst, x, y, src);
    BENCH_LOOP_END();
  }
  image_destroy(src);
  image_destroy(dst);
}

// Create a mask resembling an anti-aliased glyph: a filled ellipse with a soft edge.
static mask_t* create_mask(int width, int height) {
  mask_t* mask = mask_create(width, height);
  if (mask == NULL) {
    return NULL;
  }

  const int cx = width / 2;
  const int cy = height / 2;
  for (int y = 0; y < height; ++y) {
    for (int x = 0; x < width; ++x) {
      // Normalized squared distance from the center, scaled to [0, 256].
      const int dx = (x - cx) * 256 / (cx > 0 ? cx : 1);
      const int dy = (y - cy) * 256 / (cy > 0 ? cy : 1);
      const int d2 = ((dx * dx) + (dy * dy)) / 256;
      int w = 4 * (300 - d2);
      if (w < 0) {
        w = 0;
      } else if (w > 255) {
        w = 255;
      }
      mask->pixels[((ptrdiff_t)y * width) + x] = (uint8_t)w;
    }
  }

  return mask;
}

// Mask colors: opaque, and (premultiplied) at 50% opacity.
#define MASK_COLOR 0xe0c0a0ffU
#define MASK_COLOR_TRANSLUCENT 0x70605080U

// Draw a line of `count` masks, starting at (x, y).
static void
run_mask_bench(int mask_w, int mask_h, int x, int y, int count, color_t color, int iterations) {
  image_t* dst = image_create(256, 64, NULL, 0);
  mask_t* mask = create_mask(mask_w, mask_h);
  if (dst != NULL && mask != NULL) {
    fill_background(dst);

    BENCH_LOOP_BEGIN(iterations);
    for (int i = 0; i < count; ++i) {
      gfx_draw_mask(dst, x + (i * mask_w), y, mask, color);
    }
    BENCH_LOOP_END();
  }
  mask_destroy(mask);
  image_destroy(dst);
}

// Blend `count` rects of the given size over a background.
static void run_blend_rect_bench(int width, int height, int count, color_t color, int iterations) {
  image_t* dst = image_create(256, 64, NULL, 0);
  if (dst != NULL) {
    fill_background(dst);

    BENCH_LOOP_BEGIN(iterations);
    for (int i = 0; i < count; ++i) {
      gfx_blend_rect(dst, 3 + (i & 15), 2 + (i & 7), width, height, color);
    }
    BENCH_LOOP_END();
  }
  image_destroy(dst);
}

// Fill `count` rects of the given size.
static void run_fill_rect_bench(int width, int height, int count, int iterations) {
  image_t* dst = image_create(256, 64, NULL, 0);
  if (dst != NULL) {
    BENCH_LOOP_BEGIN(iterations);
    for (int i = 0; i < count; ++i) {
      gfx_fill_rect(dst, 3 + (i & 15), 2 + (i & 7), width, height, 0x20304080U);
    }
    BENCH_LOOP_END();
  }
  image_destroy(dst);
}

static void run_gradient_bench(int width, int height, int iterations) {
  image_t* dst = image_create(width, height, NULL, 0);
  if (dst != NULL) {
    BENCH_LOOP_BEGIN(iterations);
    gfx_fill_vertical_gradient(dst, 0x102030ffU, 0x405060ffU);
    BENCH_LOOP_END();
  }
  image_destroy(dst);
}

// Round the corners of a popup sized image `count` times. Repeated rounding does not change the
// amount of work, since the work only depends on the radius.
static void run_round_corners_bench(int radius, unsigned corners, int count, int iterations) {
  image_t* dst = image_create(300, 200, NULL, 0);
  if (dst != NULL) {
    fill_background(dst);

    BENCH_LOOP_BEGIN(iterations);
    for (int i = 0; i < count; ++i) {
      gfx_round_corners(dst, radius, corners);
    }
    BENCH_LOOP_END();
  }
  image_destroy(dst);
}

BENCH_MAIN("gfx") {
  BENCH_CASE("Draw image 24x24 icon") {
    run_bench(24, 24, 10, 10, 200000);
  }

  BENCH_CASE("Draw image 48x48 icon") {
    run_bench(48, 48, 10, 8, 100000);
  }

  BENCH_CASE("Draw image 47x47 icon, clipped") {
    run_bench(47, 47, -5, -3, 100000);
  }

  BENCH_CASE("Draw mask 10x14 glyph x 20") {
    run_mask_bench(10, 14, 20, 10, 20, MASK_COLOR, 100000);
  }

  BENCH_CASE("Draw mask 9x14 glyph x 20, unaligned") {
    run_mask_bench(9, 14, 21, 10, 20, MASK_COLOR, 100000);
  }

  BENCH_CASE("Draw mask 10x14 glyph x 20, clipped") {
    run_mask_bench(10, 14, -3, 10, 20, MASK_COLOR, 100000);
  }

  BENCH_CASE("Draw mask 48x48") {
    run_mask_bench(48, 48, 10, 8, 1, MASK_COLOR, 100000);
  }

  BENCH_CASE("Draw mask 10x14 glyph x 20, translucent") {
    run_mask_bench(10, 14, 20, 10, 20, MASK_COLOR_TRANSLUCENT, 100000);
  }

  BENCH_CASE("Draw mask 48x48, translucent") {
    run_mask_bench(48, 48, 10, 8, 1, MASK_COLOR_TRANSLUCENT, 100000);
  }

  BENCH_CASE("Fill rect 7x5 x 100") {
    run_fill_rect_bench(7, 5, 100, 100000);
  }

  BENCH_CASE("Fill rect 200x40") {
    run_fill_rect_bench(200, 40, 1, 50000);
  }

  BENCH_CASE("Blend rect 7x5 x 100, translucent") {
    run_blend_rect_bench(7, 5, 100, 0x10182040U, 100000);
  }

  BENCH_CASE("Blend rect 200x40, translucent") {
    run_blend_rect_bench(200, 40, 1, 0x10182040U, 50000);
  }

  BENCH_CASE("Blend rect 200x40, opaque") {
    run_blend_rect_bench(200, 40, 1, 0x203040ffU, 50000);
  }

  BENCH_CASE("Fill vertical gradient 1920x32") {
    run_gradient_bench(1920, 32, 10000);
  }

  BENCH_CASE("Fill vertical gradient 61x300") {
    run_gradient_bench(61, 300, 20000);
  }

  BENCH_CASE("Round corners r=8, all x 100") {
    run_round_corners_bench(8, GFX_CORNERS_ALL, 100, 20000);
  }

  BENCH_CASE("Round corners r=8, bottom x 100") {
    run_round_corners_bench(8, GFX_CORNERS_BOTTOM, 100, 20000);
  }

  BENCH_CASE("Round corners r=32, all x 10") {
    run_round_corners_bench(32, GFX_CORNERS_ALL, 10, 10000);
  }
}
