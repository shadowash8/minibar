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
#include <gfx/image.h>
#include <gfx/mask.h>

#include <stddef.h>
#include <stdint.h>
#include <string.h>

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
  uint32_t denom = img->height > 1 ? (uint32_t)img->height - 1U : 1U;
  for (int y = 0; y < img->height; ++y) {
    uint32_t w2 = ((uint32_t)y * 256U) / denom;
    uint32_t w1 = 256U - w2;
    uint32_t r = (r1 * w1 + r2 * w2) >> 8;
    uint32_t g = (g1 * w1 + g2 * w2) >> 8;
    uint32_t b = (b1 * w1 + b2 * w2) >> 8;
    uint32_t a = (a1 * w1 + a2 * w2) >> 8;
    uint8_t* pixel = img->pixels + ((ptrdiff_t)img->byte_stride * y);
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
  uint8_t* row1 = &img->pixels[(img->byte_stride * y) + (x * 4)];
  uint8_t* row2 = &img->pixels[(img->byte_stride * (y2 - 1)) + (x * 4)];
  for (int k = x; k < x2; ++k) {
    row1[0] = row2[0] = b;
    row1[1] = row2[1] = g;
    row1[2] = row2[2] = r;
    row1[3] = row2[3] = a;
    row1 += 4;
    row2 += 4;
  }

  // Vertical lines (left, right).
  uint8_t* col1 = &img->pixels[(img->byte_stride * y) + (x * 4)];
  uint8_t* col2 = &img->pixels[(img->byte_stride * y) + ((x2 - 1) * 4)];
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
    uint8_t* row = &img->pixels[(img->byte_stride * j) + (x * 4)];
    for (int k = x; k < x2; ++k) {
      row[0] = b;
      row[1] = g;
      row[2] = r;
      row[3] = a;
      row += 4;
    }
  }
}

static inline uint8_t mul255_round(uint32_t x, uint32_t a) {
  return (uint8_t)((x * a + 127U) / 255U);
}

void gfx_draw_image(image_t* img, int x, int y, const image_t* src) {
  if (img == NULL || src == NULL || src->pixels == NULL) {
    return;
  }

  // Clip the source rectangle to the destination image.
  int src_x = x < 0 ? -x : 0;
  int src_y = y < 0 ? -y : 0;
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

  for (int row = 0; row < height; ++row) {
    const uint8_t* src_pixel =
        src->pixels + ((ptrdiff_t)(src_y + row) * src->byte_stride) + ((ptrdiff_t)src_x * 4);
    uint8_t* dst_pixel =
        img->pixels + ((ptrdiff_t)(dst_y + row) * img->byte_stride) + ((ptrdiff_t)dst_x * 4);

    for (int col = 0; col < width; ++col) {
      const uint32_t alpha = src_pixel[3];
      if (alpha == 255U) {
        dst_pixel[0] = src_pixel[0];
        dst_pixel[1] = src_pixel[1];
        dst_pixel[2] = src_pixel[2];
        dst_pixel[3] = 255U;
      } else if (alpha != 0U) {
        const uint32_t inv_alpha = 255U - alpha;
        const uint32_t b = (uint32_t)src_pixel[0] + mul255_round(dst_pixel[0], inv_alpha);
        const uint32_t g = (uint32_t)src_pixel[1] + mul255_round(dst_pixel[1], inv_alpha);
        const uint32_t r = (uint32_t)src_pixel[2] + mul255_round(dst_pixel[2], inv_alpha);
        const uint32_t a = alpha + mul255_round(dst_pixel[3], inv_alpha);
        dst_pixel[0] = (uint8_t)(b > 255U ? 255U : b);
        dst_pixel[1] = (uint8_t)(g > 255U ? 255U : g);
        dst_pixel[2] = (uint8_t)(r > 255U ? 255U : r);
        dst_pixel[3] = (uint8_t)(a > 255U ? 255U : a);
      }
      src_pixel += 4;
      dst_pixel += 4;
    }
  }
}

void gfx_draw_mask(image_t* img, int x, int y, const mask_t* mask, uint32_t color) {
  if (img == NULL || mask == NULL) {
    return;
  }

  // Decompose the color.
  const uint32_t r = (color >> 24) & 255U;
  const uint32_t g = (color >> 16) & 255U;
  const uint32_t b = (color >> 8) & 255U;
  const uint32_t a = (color >> 0) & 255U;

  // Clip the mask bounding box to the image rectangle so that the inner loops
  // need no per-pixel bounds checks.
  int row_start = y < 0 ? -y : 0;
  int row_end = y + mask->height > img->height ? img->height - y : mask->height;
  int col_start = x < 0 ? -x : 0;
  int col_end = x + mask->width > img->width ? img->width - x : mask->width;
  if (row_start >= row_end || col_start >= col_end) {
    return;
  }

#if defined(__SSE2__)
  // SSE2 fast path: used when the glyph is not horizontally clipped, allowing
  // us to process all e->width pixels per row with 4-pixel SIMD vectors.
  if (col_start == 0 && col_end == mask->width) {
    // [b, g, r, a, b, g, r, a] as uint16 — broadcast color to two pixel slots.
    const __m128i color_v = _mm_set_epi16(
        (short)a, (short)r, (short)g, (short)b, (short)a, (short)r, (short)g, (short)b);
    const __m128i zero = _mm_setzero_si128();
    const __m128i c255 = _mm_set1_epi16(255);
    const int vec_end = mask->width & ~3;  // largest multiple of 4 ≤ e->width

    for (int row = row_start; row < row_end; ++row) {
      const uint8_t* src = &mask->pixels[(ptrdiff_t)row * mask->width];
      uint8_t* dst = &img->pixels[((y + row) * img->byte_stride) + (x * 4)];

      // 4-pixel SIMD loop.
      for (int col = 0; col < vec_end; col += 4) {
        // Load 4 glyph alpha bytes.
        uint32_t alpha4;
        memcpy(&alpha4, src + col, sizeof(alpha4));
        __m128i src4 = _mm_cvtsi32_si128((int32_t)alpha4);

        // Expand bytes to uint16: [w0, w1, w2, w3, 0, 0, 0, 0].
        __m128i w8 = _mm_unpacklo_epi8(src4, zero);

        // Replicate each weight across 4 channels (RGBA).
        // [w0,w0,w1,w1, w2,w2,w3,w3] → [w0×4, w1×4] and [w2×4, w3×4].
        __m128i wp = _mm_unpacklo_epi16(w8, w8);
        __m128i w_lo = _mm_unpacklo_epi32(wp, wp);  // [w0,w0,w0,w0, w1,w1,w1,w1]
        __m128i w_hi = _mm_unpackhi_epi32(wp, wp);  // [w2,w2,w2,w2, w3,w3,w3,w3]
        __m128i iw_lo = _mm_sub_epi16(c255, w_lo);
        __m128i iw_hi = _mm_sub_epi16(c255, w_hi);

        // Load 4 destination pixels and expand to uint16.
        __m128i dst4 = _mm_loadu_si128((const __m128i*)(dst + ((ptrdiff_t)col * 4)));
        __m128i d_lo = _mm_unpacklo_epi8(dst4, zero);  // pixels 0,1
        __m128i d_hi = _mm_unpackhi_epi8(dst4, zero);  // pixels 2,3

        // Blend: (d * inv_w + color * w) >> 8.
        // The sum fits in uint16 because inv_w + w = 255, so
        // d*inv_w + color*w ≤ 255*255 = 65025 < 65536.
        __m128i out_lo = _mm_srli_epi16(
            _mm_add_epi16(_mm_mullo_epi16(d_lo, iw_lo), _mm_mullo_epi16(color_v, w_lo)), 8);
        __m128i out_hi = _mm_srli_epi16(
            _mm_add_epi16(_mm_mullo_epi16(d_hi, iw_hi), _mm_mullo_epi16(color_v, w_hi)), 8);

        _mm_storeu_si128((__m128i*)(dst + ((ptrdiff_t)col * 4)), _mm_packus_epi16(out_lo, out_hi));
      }

      // Scalar tail for the remaining 0–3 pixels.
      dst += (ptrdiff_t)vec_end * 4;
      for (int col = vec_end; col < mask->width; ++col) {
        uint32_t w = (uint32_t)src[col];
        uint32_t inv_w = 255U - w;
        dst[0] = (uint8_t)(((uint32_t)dst[0] * inv_w + b * w) >> 8);
        dst[1] = (uint8_t)(((uint32_t)dst[1] * inv_w + g * w) >> 8);
        dst[2] = (uint8_t)(((uint32_t)dst[2] * inv_w + r * w) >> 8);
        dst[3] = (uint8_t)(((uint32_t)dst[3] * inv_w + a * w) >> 8);
        dst += 4;
      }
    }
    return;
  }
#endif  // __SSE2__

  // Scalar fallback (also handles horizontally-clipped glyphs).
  for (int row = row_start; row < row_end; ++row) {
    const uint8_t* src = &mask->pixels[(ptrdiff_t)row * mask->width];
    uint8_t* dst =
        &img->pixels[((ptrdiff_t)(y + row) * img->byte_stride) + ((ptrdiff_t)(x + col_start) * 4)];
    for (int col = col_start; col < col_end; ++col) {
      uint32_t w = (uint32_t)src[col];
      uint32_t inv_w = 255U - w;
      dst[0] = (uint8_t)(((uint32_t)dst[0] * inv_w + b * w) >> 8);
      dst[1] = (uint8_t)(((uint32_t)dst[1] * inv_w + g * w) >> 8);
      dst[2] = (uint8_t)(((uint32_t)dst[2] * inv_w + r * w) >> 8);
      dst[3] = (uint8_t)(((uint32_t)dst[3] * inv_w + a * w) >> 8);
      dst += 4;
    }
  }
}
