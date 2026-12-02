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

#include <math.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <gfx/image.h>
#include <gfx/mask.h>

#include "gfx_internal.h"

//-------------------------------------------------------------------------------------------------
// Public API.
//-------------------------------------------------------------------------------------------------

void gfx_fill_vertical_gradient(image_t* img, color_t color1, color_t color2) {
  if (img == NULL) {
    return;
  }

  // Draw a vertical gradient from color1 to color2.
  const uint32_t r1 = color_r(color1);
  const uint32_t g1 = color_g(color1);
  const uint32_t b1 = color_b(color1);
  const uint32_t a1 = color_a(color1);
  const uint32_t r2 = color_r(color2);
  const uint32_t g2 = color_g(color2);
  const uint32_t b2 = color_b(color2);
  const uint32_t a2 = color_a(color2);

  // w2 = (y * 256) / denom, computed incrementally to avoid a division per row.
  const uint32_t denom = img->height > 1 ? (uint32_t)img->height - 1U : 1U;
  const uint32_t w2_step = 256U / denom;
  const uint32_t w2_rem_step = 256U % denom;
  uint32_t w2 = 0U;
  uint32_t w2_rem = 0U;

  uint8_t* row = img->pixels;
  for (int y = 0; y < img->height; ++y) {
    const uint32_t w1 = 256U - w2;
    const uint32_t r = ((r1 * w1) + (r2 * w2)) >> 8;
    const uint32_t g = ((g1 * w1) + (g2 * w2)) >> 8;
    const uint32_t b = ((b1 * w1) + (b2 * w2)) >> 8;
    const uint32_t a = ((a1 * w1) + (a2 * w2)) >> 8;
    fill_row(row, pack_pixel(b, g, r, a), img->width);
    row += img->byte_stride;

    w2 += w2_step;
    w2_rem += w2_rem_step;
    if (w2_rem >= denom) {
      w2_rem -= denom;
      ++w2;
    }
  }
}

void gfx_draw_rect(image_t* img, int x, int y, int width, int height, color_t color) {
  if (width <= 0 || height <= 0) {
    return;
  }

  // Horizontal lines (top, bottom).
  gfx_blend_rect(img, x, y, width, 1, color);
  if (height > 1) {
    gfx_blend_rect(img, x, y + height - 1, width, 1, color);
  }

  // Vertical lines (left, right), between the horizontal lines.
  gfx_blend_rect(img, x, y + 1, 1, height - 2, color);
  if (width > 1) {
    gfx_blend_rect(img, x + width - 1, y + 1, 1, height - 2, color);
  }
}

void gfx_fill_rect(image_t* img, int x, int y, int width, int height, color_t color) {
  if (img == NULL) {
    return;
  }

  // Clip the rect to the image bounds.
  int x2 = x + width;
  int y2 = y + height;
  clip_rect(img, &x, &y, &x2, &y2);
  if (x2 <= x || y2 <= y) {
    return;
  }

  // Fill.
  const uint32_t pixel = color_to_pixel(color);
  uint8_t* row = &img->pixels[((ptrdiff_t)img->byte_stride * y) + ((ptrdiff_t)x * 4)];
  for (int j = y; j < y2; ++j) {
    fill_row(row, pixel, x2 - x);
    row += img->byte_stride;
  }
}

void gfx_blend_rect(image_t* img, int x, int y, int width, int height, color_t color) {
  // An opaque color replaces the pixels.
  const uint32_t alpha = color_a(color);
  if (alpha == 255U) {
    gfx_fill_rect(img, x, y, width, height, color);
    return;
  }
  if (img == NULL || alpha == 0U) {
    return;
  }

  // Clip the rect to the image bounds.
  int x2 = x + width;
  int y2 = y + height;
  clip_rect(img, &x, &y, &x2, &y2);
  if (x2 <= x || y2 <= y) {
    return;
  }

  // Blend.
  const uint32_t pixel = color_to_pixel(color);
  uint8_t* row = &img->pixels[((ptrdiff_t)img->byte_stride * y) + ((ptrdiff_t)x * 4)];
  for (int j = y; j < y2; ++j) {
    blend_color_row(row, pixel, 256U - alpha, x2 - x);
    row += img->byte_stride;
  }
}

void gfx_draw_image(image_t* img, int x, int y, const image_t* src) {
  if (img == NULL || src == NULL || src->pixels == NULL) {
    return;
  }

  // Clip the source rectangle to the destination image.
  const int src_x = x < 0 ? -x : 0;
  const int src_y = y < 0 ? -y : 0;
  const int dst_x = x + src_x;
  const int dst_y = y + src_y;
  int width = src->width - src_x;
  int height = src->height - src_y;
  if (dst_x + width > img->width) {
    width = img->width - dst_x;
  }
  if (dst_y + height > img->height) {
    height = img->height - dst_y;
  }
  if (width <= 0 || height <= 0) {
    return;
  }

  const uint8_t* src_row =
      src->pixels + ((ptrdiff_t)src_y * src->byte_stride) + ((ptrdiff_t)src_x * 4);
  uint8_t* dst_row = img->pixels + ((ptrdiff_t)dst_y * img->byte_stride) + ((ptrdiff_t)dst_x * 4);
  for (int row = 0; row < height; ++row) {
    blend_row(dst_row, src_row, width);
    src_row += src->byte_stride;
    dst_row += img->byte_stride;
  }
}

void gfx_draw_mask(image_t* img, int x, int y, const mask_t* mask, color_t color) {
  if (img == NULL || mask == NULL) {
    return;
  }

  // Decompose the color into pixel byte order.
  const uint8_t bgra[4] = {(uint8_t)color_b(color),
                           (uint8_t)color_g(color),
                           (uint8_t)color_r(color),
                           (uint8_t)color_a(color)};

  // Clip the mask bounding box to the image rectangle so that the inner loops
  // need no per-pixel bounds checks.
  const int row_start = y < 0 ? -y : 0;
  const int row_end = y + mask->height > img->height ? img->height - y : mask->height;
  const int col_start = x < 0 ? -x : 0;
  const int col_end = x + mask->width > img->width ? img->width - x : mask->width;
  if (row_start >= row_end || col_start >= col_end) {
    return;
  }

  const uint8_t* src = &mask->pixels[((ptrdiff_t)row_start * mask->width) + col_start];
  uint8_t* dst = &img->pixels[((ptrdiff_t)(y + row_start) * img->byte_stride) +
                              ((ptrdiff_t)(x + col_start) * 4)];
  if (bgra[3] == 255U) {
    for (int row = row_start; row < row_end; ++row) {
      blend_mask_row(dst, src, col_end - col_start, bgra);
      src += mask->width;
      dst += img->byte_stride;
    }
  } else {
    for (int row = row_start; row < row_end; ++row) {
      blend_mask_row_translucent(dst, src, col_end - col_start, bgra);
      src += mask->width;
      dst += img->byte_stride;
    }
  }
}

void gfx_round_corners(image_t* img, int radius, unsigned corners) {
  if (img == NULL || corners == 0U) {
    return;
  }
  if (radius > img->width / 2) {
    radius = img->width / 2;
  }
  if (radius > img->height / 2) {
    radius = img->height / 2;
  }
  if (radius < 1) {
    return;
  }

  const int64_t two_r = 2 * (int64_t)radius;
  const int x_right = img->width - 1;
  const int y_bottom = img->height - 1;

  // Thresholds for the squared (scaled) distance, so the square root is only needed for
  // anti-aliased edge pixels.
  //   full = 256 * (2r + 1): coverage * 256 = (full - sqrt(N)) / 2
  //   inner_sq: N below this means coverage >= 1 (inside the circle)
  //   outer_sq: N at or above this means coverage <= 0 (outside the circle)
  const uint64_t full = 256U * (uint64_t)(two_r + 1);
  const uint64_t k1 = (256U * (uint64_t)(two_r - 1)) + 1U;  // K + 1, K = 256 * (2r - 1)
  const uint64_t inner_sq = k1 * k1;
  const uint64_t outer_sq = full * full;

  for (int i = 0; i < radius; ++i) {
    uint8_t* row_top = img->pixels + ((ptrdiff_t)i * img->byte_stride);
    uint8_t* row_bottom = img->pixels + ((ptrdiff_t)(y_bottom - i) * img->byte_stride);

    // Doubled offset from the circle center: 2 * (r - (i + 0.5)).
    const int64_t dy = two_r - (2 * (int64_t)i) - 1;

    for (int j = 0; j < radius; ++j) {
      // Doubled offset from the circle center along x.
      const int64_t dx = two_r - (2 * (int64_t)j) - 1;

      // N = (2 * distance)^2 * 256^2 / 4 scaled so that sqrt(N) = 256 * distance
      // in half-pixel units. Shifting by 16 gives the Q8 scale.
      const uint64_t n = ((uint64_t)((dx * dx) + (dy * dy))) << 16;

      if (n < inner_sq) {
        // coverage >= 1: the rest of the row is inside the circle.
        break;
      }

      if (n < outer_sq) {
        // Only edge pixels reach the square root.
        const uint64_t t = full - (uint64_t)(sqrtf((float)n) + 0.5F);
        const uint32_t w = (uint32_t)((t + 1U) >> 1);  // Round half up, result in [0, 256].

        if ((corners & GFX_CORNER_TOP_LEFT) != 0U) {
          scale_pixel(&row_top[(ptrdiff_t)j * 4], w);
        }
        if ((corners & GFX_CORNER_TOP_RIGHT) != 0U) {
          scale_pixel(&row_top[(ptrdiff_t)(x_right - j) * 4], w);
        }
        if ((corners & GFX_CORNER_BOTTOM_LEFT) != 0U) {
          scale_pixel(&row_bottom[(ptrdiff_t)j * 4], w);
        }
        if ((corners & GFX_CORNER_BOTTOM_RIGHT) != 0U) {
          scale_pixel(&row_bottom[(ptrdiff_t)(x_right - j) * 4], w);
        }
      } else {
        // Outside of the radius, just set the pixels to zero.
        if ((corners & GFX_CORNER_TOP_LEFT) != 0U) {
          store32(&row_top[(ptrdiff_t)j * 4], 0U);
        }
        if ((corners & GFX_CORNER_TOP_RIGHT) != 0U) {
          store32(&row_top[(ptrdiff_t)(x_right - j) * 4], 0U);
        }
        if ((corners & GFX_CORNER_BOTTOM_LEFT) != 0U) {
          store32(&row_bottom[(ptrdiff_t)j * 4], 0U);
        }
        if ((corners & GFX_CORNER_BOTTOM_RIGHT) != 0U) {
          store32(&row_bottom[(ptrdiff_t)(x_right - j) * 4], 0U);
        }
      }
    }
  }
}
