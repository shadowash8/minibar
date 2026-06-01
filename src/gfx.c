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
