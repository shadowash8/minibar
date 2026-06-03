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

#include "gfx.h"

#include <stddef.h>

#ifdef __SSE2__
#include <emmintrin.h>
#endif

//-------------------------------------------------------------------------------------------------
// Helpers.
//-------------------------------------------------------------------------------------------------

static inline int clamp(int x, int lo, int hi) {
  if (x < lo) {
    return lo;
  }
  if (x > hi) {
    return hi;
  }
  return x;
}

static void clip_rect(image_t* img, int* x1, int* y1, int* x2, int* y2) {
  *x1 = clamp(*x1, 0, img->width);
  *y1 = clamp(*y1, 0, img->height);
  *x2 = clamp(*x2, 0, img->width);
  *y2 = clamp(*y2, 0, img->height);
}

//-------------------------------------------------------------------------------------------------
// Public API.
//-------------------------------------------------------------------------------------------------

void gfx_fill_vertical_gradient(image_t* img, uint32_t color1, uint32_t color2) {
  if (img == NULL) {
    return;
  }

  // Draw a vertical gradient from color1 to color2.
  uint32_t r1 = (color1 >> 24) & 0xffU;
  uint32_t g1 = (color1 >> 16) & 0xffU;
  uint32_t b1 = (color1 >> 8) & 0xffU;
  uint32_t a1 = (color1 >> 0) & 0xffU;
  uint32_t r2 = (color2 >> 24) & 0xffU;
  uint32_t g2 = (color2 >> 16) & 0xffU;
  uint32_t b2 = (color2 >> 8) & 0xffU;
  uint32_t a2 = (color2 >> 0) & 0xffU;
  uint32_t denom = img->height > 1 ? (uint32_t)(img->height - 1U) : 1U;
  for (int y = 0; y < img->height; ++y) {
    uint32_t w2 = (y * 256U) / denom;
    uint32_t w1 = 256U - w2;
    uint32_t r = (r1 * w1 + r2 * w2) >> 8;
    uint32_t g = (g1 * w1 + g2 * w2) >> 8;
    uint32_t b = (b1 * w1 + b2 * w2) >> 8;
    uint32_t a = (a1 * w1 + a2 * w2) >> 8;
    uint8_t* pixel = img->pixels + img->byte_stride * y;
    int x = 0;
#ifdef __SSE2__
    uint32_t pixel32 = b | (g << 8) | (r << 16) | (a << 24);
    __m128i pixels = _mm_set1_epi32((int)pixel32);
    for (; x <= (img->width - 4); x += 4) {
      _mm_storeu_si128((__m128i*)pixel, pixels);
      pixel += 16;
    }
#else
    for (; x <= (img->width - 4); x += 4) {
      pixel[0] = b;
      pixel[1] = g;
      pixel[2] = r;
      pixel[3] = a;
      pixel[4] = b;
      pixel[5] = g;
      pixel[6] = r;
      pixel[7] = a;
      pixel[8] = b;
      pixel[9] = g;
      pixel[10] = r;
      pixel[11] = a;
      pixel[12] = b;
      pixel[13] = g;
      pixel[14] = r;
      pixel[15] = a;
      pixel += 16;
    }
#endif
    for (; x < img->width; ++x) {
      pixel[0] = b;
      pixel[1] = g;
      pixel[2] = r;
      pixel[3] = a;
      pixel += 4;
    }
  }
}

void gfx_draw_rect(image_t* img, int x, int y, int width, int height, uint32_t color) {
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

  // Decompose the color.
  uint32_t r = (color >> 24) & 0xffU;
  uint32_t g = (color >> 16) & 0xffU;
  uint32_t b = (color >> 8) & 0xffU;
  uint32_t a = (color >> 0) & 0xffU;

  // Horizontal lines (top, bottom).
  uint8_t* row1 = &img->pixels[img->byte_stride * y + x * 4];
  uint8_t* row2 = &img->pixels[img->byte_stride * (y2 - 1) + x * 4];
  for (int k = x; k < x2; ++k) {
    row1[0] = row2[0] = b;
    row1[1] = row2[1] = g;
    row1[2] = row2[2] = r;
    row1[3] = row2[3] = a;
    row1 += 4;
    row2 += 4;
  }

  // Vertical lines (left, right).
  uint8_t* col1 = &img->pixels[img->byte_stride * y + x * 4];
  uint8_t* col2 = &img->pixels[img->byte_stride * y + (x2 - 1) * 4];
  for (int k = y; k < y2; ++k) {
    col1[0] = col2[0] = b;
    col1[1] = col2[1] = g;
    col1[2] = col2[2] = r;
    col1[3] = col2[3] = a;
    col1 += img->byte_stride;
    col2 += img->byte_stride;
  }
}

void gfx_fill_rect(image_t* img, int x, int y, int width, int height, uint32_t color) {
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

  // Decompose the color.
  uint32_t r = (color >> 24) & 0xffU;
  uint32_t g = (color >> 16) & 0xffU;
  uint32_t b = (color >> 8) & 0xffU;
  uint32_t a = (color >> 0) & 0xffU;

  // Fill.
  // TODO(m): Optimize this.
  for (int j = y; j < y2; ++j) {
    uint8_t* row = &img->pixels[img->byte_stride * j + x * 4];
    for (int k = x; k < x2; ++k) {
      row[0] = b;
      row[1] = g;
      row[2] = r;
      row[3] = a;
      row += 4;
    }
  }
}
