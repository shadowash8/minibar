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

#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#ifdef __SSE2__
#include <emmintrin.h>
#elif defined(__ARM_NEON)
#include <arm_neon.h>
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

// Load a 32-bit integer from memory, using machine endianness interpretation. No alignment
// requirements.
static inline uint32_t load32(const uint8_t* data) {
  uint32_t d;
  memcpy(&d, data, sizeof(d));
  return d;
}

// Store a 32-bit integer to memory, using machine endianness interpretation. No alignment
// requirements.
static inline void store32(uint8_t* data, const uint32_t d) {
  memcpy(data, &d, sizeof(d));
}

// Scale all channels of a pixel by a weight in the range [0, 256].
static inline void scale_pixel(uint8_t* pixel, uint32_t w) {
  const uint32_t p = load32(pixel);
  const uint32_t even = (((p & 0x00ff00ffU) * w) >> 8) & 0x00ff00ffU;
  const uint32_t odd = (((p >> 8) & 0x00ff00ffU) * w) & 0xff00ff00U;
  store32(pixel, even | odd);
}

// Blend a premultiplied source pixel over a destination pixel: dst = src + dst * (256 - a) / 256.
// Two channels are processed per multiply: the even (B, R) and odd (G, A) channels are split into
// the 16-bit lanes of a uint32_t. Each lane product is at most 255 * 256, so it never carries into
// the neighboring lane. Using 256 - a (rather than 255 - a) makes a = 0 and a = 255 exact.
// For valid premultiplied pixels (color <= alpha) the sum never exceeds 255, so no clamping is
// needed.
static inline void blend_pixel(uint8_t* dst, const uint8_t* src) {
  const uint32_t s = load32(src);
  const uint32_t d = load32(dst);
  const uint32_t inv_alpha = 256U - (uint32_t)src[3];
  const uint32_t even = (((d & 0x00ff00ffU) * inv_alpha) >> 8) & 0x00ff00ffU;
  const uint32_t odd = (((d >> 8) & 0x00ff00ffU) * inv_alpha) & 0xff00ff00U;
  store32(dst, s + (even | odd));
}

#if defined(__SSE2__) || defined(__ARM_NEON)
// Blend the remaining 0-3 (SSE2) or 0-7 (NEON) pixels of a SIMD row. Unrolled in steps of up to 3
// pixels rather than written as a loop: an auto-vectorized loop has a high setup cost for such
// short runs.
static inline void blend_tail(uint8_t* dst, const uint8_t* src, int count) {
  for (; count > 0; count -= 3, src += 12, dst += 12) {
    blend_pixel(dst, src);
    if (count > 1) {
      blend_pixel(dst + 4, src + 4);
    }
    if (count > 2) {
      blend_pixel(dst + 8, src + 8);
    }
  }
}
#endif

#ifdef __SSE2__
// Blend a row of premultiplied source pixels over destination pixels, 4 pixels at a time.
//
// As in blend_pixel(), the even (B, R) and odd (G, A) channels are processed in place as 16-bit
// lanes, which avoids unpacking (shuffling) the pixels.
static void blend_row(uint8_t* dst, const uint8_t* src, int count) {
  const __m128i c256 = _mm_set1_epi32(256);
  const __m128i hi_bytes = _mm_set1_epi16((short)0xff00);

  int i = 0;
  for (; i + 4 <= count; i += 4) {
    const __m128i s = _mm_loadu_si128((const __m128i*)src);
    const __m128i d = _mm_loadu_si128((const __m128i*)dst);

    // Inverse alpha (256 - a), replicated to both 16-bit lanes of each pixel.
    __m128i ia = _mm_sub_epi32(c256, _mm_srli_epi32(s, 24));
    ia = _mm_or_si128(ia, _mm_slli_epi32(ia, 16));

    // d * (256 - a) / 256. Even channels: mulhi(d << 8, ia) leaves the result in the low byte.
    // Odd channels: mullo(d >> 8, ia) leaves the result in the high byte.
    const __m128i even = _mm_mulhi_epu16(_mm_slli_epi16(d, 8), ia);
    const __m128i odd = _mm_and_si128(_mm_mullo_epi16(_mm_srli_epi16(d, 8), ia), hi_bytes);

    // Premultiplied "over": s + d * (1 - a).
    _mm_storeu_si128((__m128i*)dst, _mm_adds_epu8(s, _mm_or_si128(even, odd)));

    src += 16;
    dst += 16;
  }

  blend_tail(dst, src, count - i);
}
#elif defined(__ARM_NEON)
// Blend a row of premultiplied source pixels over destination pixels, 8 pixels at a time.
static void blend_row(uint8_t* dst, const uint8_t* src, int count) {
  int i = 0;
  for (; i + 8 <= count; i += 8) {
    // De-interleave into B, G, R, A planes.
    const uint8x8x4_t s = vld4_u8(src);
    uint8x8x4_t d = vld4_u8(dst);

    // Premultiplied "over": s + d * (255 - a) / 255, approximated as (d * (255 - a) + 128) >> 8.
    const uint8x8_t ia = vmvn_u8(s.val[3]);
    d.val[0] = vqadd_u8(s.val[0], vrshrn_n_u16(vmull_u8(d.val[0], ia), 8));
    d.val[1] = vqadd_u8(s.val[1], vrshrn_n_u16(vmull_u8(d.val[1], ia), 8));
    d.val[2] = vqadd_u8(s.val[2], vrshrn_n_u16(vmull_u8(d.val[2], ia), 8));
    d.val[3] = vqadd_u8(s.val[3], vrshrn_n_u16(vmull_u8(d.val[3], ia), 8));
    vst4_u8(dst, d);

    src += 32;
    dst += 32;
  }

  blend_tail(dst, src, count - i);
}
#else
static void blend_row(uint8_t* dst, const uint8_t* src, int count) {
  for (int i = 0; i < count; ++i) {
    blend_pixel(dst + ((ptrdiff_t)i * 4), src + ((ptrdiff_t)i * 4));
  }
}
#endif

// Pack B, G, R, A bytes into a 32-bit value with the same memory layout as an image pixel.
static inline uint32_t pack_pixel(uint32_t b, uint32_t g, uint32_t r, uint32_t a) {
  const uint8_t bgra[4] = {(uint8_t)b, (uint8_t)g, (uint8_t)r, (uint8_t)a};
  return load32(bgra);
}

// Fill a row of pixels with a single pixel value.
static inline void fill_row(uint8_t* dst, uint32_t pixel, int count) {
  int i = 0;
#if defined(__SSE2__) || defined(__ARM_NEON)
  if (count >= 4) {
#ifdef __SSE2__
    const __m128i v = _mm_set1_epi32((int)pixel);
#define STORE4(p) _mm_storeu_si128((__m128i*)(p), v)
#else
    const uint8x16_t v = vreinterpretq_u8_u32(vdupq_n_u32(pixel));
#define STORE4(p) vst1q_u8((p), v)
#endif
    for (; i + 16 <= count; i += 16) {
      STORE4(dst);
      STORE4(dst + 16);
      STORE4(dst + 32);
      STORE4(dst + 48);
      dst += 64;
    }
    for (; i + 4 <= count; i += 4) {
      STORE4(dst);
      dst += 16;
    }

    // Remaining 0-3 pixels: one store that overlaps already filled pixels.
    if (i < count) {
      STORE4(dst - ((ptrdiff_t)(i + 4 - count) * 4));
    }
#undef STORE4
    return;
  }
#endif
  for (; i < count; ++i) {
    store32(dst, pixel);
    dst += 4;
  }
}

// A mask color split into even (B, R) and odd (G, A) channels, each in a 16-bit lane of a uint32_t.
typedef struct {
  uint32_t even;
  uint32_t odd;
} split_color_t;

static inline split_color_t split_color(const uint8_t bgra[4]) {
  const uint32_t color32 = load32(bgra);
  const split_color_t c = {color32 & 0x00ff00ffU, (color32 >> 8) & 0x00ff00ffU};
  return c;
}

// Blend a solid color through an 8-bit coverage mask, for a single pixel:
// dst = (dst * (255 - w) + color * w) >> 8.
// Two channels are processed per multiply. Each 16-bit lane sum is at most 255 * 255, so it never
// carries into the neighboring lane.
static inline void blend_mask_pixel(uint8_t* dst, uint32_t w, split_color_t c) {
  const uint32_t inv_w = 255U - w;
  const uint32_t d = load32(dst);
  const uint32_t even = ((((d & 0x00ff00ffU) * inv_w) + (c.even * w)) >> 8) & 0x00ff00ffU;
  const uint32_t odd = ((((d >> 8) & 0x00ff00ffU) * inv_w) + (c.odd * w)) & 0xff00ff00U;
  store32(dst, even | odd);
}

#if defined(__SSE2__) || defined(__ARM_NEON)
// Blend the 0-3 remaining pixels of a SIMD row. This is deliberately not a loop: an
// auto-vectorized loop has a high setup cost for such short runs.
static inline void blend_mask_tail(uint8_t* dst,
                                   const uint8_t* src,
                                   int count,
                                   const uint8_t bgra[4]) {
  const split_color_t c = split_color(bgra);
  if (count > 0) {
    blend_mask_pixel(dst, src[0], c);
  }
  if (count > 1) {
    blend_mask_pixel(dst + 4, src[1], c);
  }
  if (count > 2) {
    blend_mask_pixel(dst + 8, src[2], c);
  }
}
#endif

#ifdef __SSE2__
// Blend a solid color through an 8-bit coverage mask, 4 pixels at a time.
//
// To minimize shuffles, the pixels are not unpacked to 16-bit lanes. Instead the even (B, R) and
// odd (G, A) channels are processed as 16-bit lanes in place, and the blend is computed as a lerp:
// d + ((c - d) * w) >> 8 = d + mulhi((c - d) << 7, w << 1).
static inline void blend_mask_row(uint8_t* dst,
                                  const uint8_t* src,
                                  int count,
                                  const uint8_t bgra[4]) {
  const __m128i lo_bytes = _mm_set1_epi16(0x00ff);

  const __m128i color = _mm_set1_epi32((int)load32(bgra));
  const __m128i c_even = _mm_and_si128(color, lo_bytes);
  const __m128i c_odd = _mm_srli_epi16(color, 8);

  int i = 0;
  for (; i + 4 <= count; i += 4) {
    // Load 4 mask bytes and replicate each weight to both 16-bit lanes of its pixel (as 2 * w).
    __m128i w = _mm_cvtsi32_si128((int32_t)load32(src));
    w = _mm_unpacklo_epi8(w, w);   // [w0 w0 w1 w1 w2 w2 w3 w3 ...]
    w = _mm_unpacklo_epi16(w, w);  // [w0 x 4, w1 x 4, w2 x 4, w3 x 4]
    w = _mm_slli_epi16(_mm_and_si128(w, lo_bytes), 1);

    // Split 4 destination pixels into even and odd channels.
    const __m128i d = _mm_loadu_si128((const __m128i*)dst);
    const __m128i d_even = _mm_and_si128(d, lo_bytes);
    const __m128i d_odd = _mm_srli_epi16(d, 8);

    // Lerp towards the color. (c - d) << 7 and 2 * w both fit in int16. The results stay in
    // [0, 255], so no clamping is needed.
    const __m128i even =
        _mm_add_epi16(d_even, _mm_mulhi_epi16(_mm_slli_epi16(_mm_sub_epi16(c_even, d_even), 7), w));
    const __m128i odd =
        _mm_add_epi16(d_odd, _mm_mulhi_epi16(_mm_slli_epi16(_mm_sub_epi16(c_odd, d_odd), 7), w));
    _mm_storeu_si128((__m128i*)dst, _mm_or_si128(even, _mm_slli_epi16(odd, 8)));

    src += 4;
    dst += 16;
  }

  blend_mask_tail(dst, src, count - i, bgra);
}
#elif defined(__ARM_NEON)
// Blend a solid color through an 8-bit coverage mask, 8 (then 4) pixels at a time.
static inline void blend_mask_row(uint8_t* dst,
                                  const uint8_t* src,
                                  int count,
                                  const uint8_t bgra[4]) {
  int i = 0;

  // 8 pixels at a time, de-interleaved into B, G, R, A planes.
  if (count >= 8) {
    const uint8x8_t cb = vdup_n_u8(bgra[0]);
    const uint8x8_t cg = vdup_n_u8(bgra[1]);
    const uint8x8_t cr = vdup_n_u8(bgra[2]);
    const uint8x8_t ca = vdup_n_u8(bgra[3]);
    for (; i + 8 <= count; i += 8) {
      const uint8x8_t w = vld1_u8(src);
      const uint8x8_t iw = vmvn_u8(w);
      uint8x8x4_t d = vld4_u8(dst);
      d.val[0] = vshrn_n_u16(vmlal_u8(vmull_u8(d.val[0], iw), cb, w), 8);
      d.val[1] = vshrn_n_u16(vmlal_u8(vmull_u8(d.val[1], iw), cg, w), 8);
      d.val[2] = vshrn_n_u16(vmlal_u8(vmull_u8(d.val[2], iw), cr, w), 8);
      d.val[3] = vshrn_n_u16(vmlal_u8(vmull_u8(d.val[3], iw), ca, w), 8);
      vst4_u8(dst, d);
      src += 8;
      dst += 32;
    }
  }

  // 4 pixels, interleaved: replicate each weight across the 4 channels of its pixel.
  if (i + 4 <= count) {
    const uint8x8_t w = vreinterpret_u8_u32(vdup_n_u32(load32(src)));
    const uint8x8_t w2 = vzip_u8(w, w).val[0];  // [w0 w0 w1 w1 w2 w2 w3 w3]
    const uint8x8x2_t w4x = vzip_u8(w2, w2);    // [w0 x 4, w1 x 4], [w2 x 4, w3 x 4]
    const uint8x8_t c = vreinterpret_u8_u32(vdup_n_u32(load32(bgra)));
    const uint8x16_t d = vld1q_u8(dst);
    const uint8x8_t lo =
        vshrn_n_u16(vmlal_u8(vmull_u8(vget_low_u8(d), vmvn_u8(w4x.val[0])), c, w4x.val[0]), 8);
    const uint8x8_t hi =
        vshrn_n_u16(vmlal_u8(vmull_u8(vget_high_u8(d), vmvn_u8(w4x.val[1])), c, w4x.val[1]), 8);
    vst1q_u8(dst, vcombine_u8(lo, hi));
    i += 4;
    src += 4;
    dst += 16;
  }

  blend_mask_tail(dst, src, count - i, bgra);
}
#else
// Blend a solid color through an 8-bit coverage mask (scalar version).
static inline void blend_mask_row(uint8_t* dst,
                                  const uint8_t* src,
                                  int count,
                                  const uint8_t bgra[4]) {
  const split_color_t c = split_color(bgra);
  for (int i = 0; i < count; ++i) {
    blend_mask_pixel(dst + ((ptrdiff_t)i * 4), src[i], c);
  }
}
#endif

//-------------------------------------------------------------------------------------------------
// Public API.
//-------------------------------------------------------------------------------------------------

void gfx_fill_vertical_gradient(image_t* img, uint32_t color1, uint32_t color2) {
  if (img == NULL) {
    return;
  }

  // Draw a vertical gradient from color1 to color2.
  const uint32_t r1 = (color1 >> 24) & 0xffU;
  const uint32_t g1 = (color1 >> 16) & 0xffU;
  const uint32_t b1 = (color1 >> 8) & 0xffU;
  const uint32_t a1 = (color1 >> 0) & 0xffU;
  const uint32_t r2 = (color2 >> 24) & 0xffU;
  const uint32_t g2 = (color2 >> 16) & 0xffU;
  const uint32_t b2 = (color2 >> 8) & 0xffU;
  const uint32_t a2 = (color2 >> 0) & 0xffU;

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
  const uint32_t pixel = pack_pixel(b, g, r, a);
  uint8_t* row = &img->pixels[((ptrdiff_t)img->byte_stride * y) + ((ptrdiff_t)x * 4)];
  for (int j = y; j < y2; ++j) {
    fill_row(row, pixel, x2 - x);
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

void gfx_draw_mask(image_t* img, int x, int y, const mask_t* mask, uint32_t color) {
  if (img == NULL || mask == NULL) {
    return;
  }

  // Decompose the color (RGBA8888) into pixel byte order.
  const uint8_t bgra[4] = {
      (uint8_t)(color >> 8), (uint8_t)(color >> 16), (uint8_t)(color >> 24), (uint8_t)color};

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
  for (int row = row_start; row < row_end; ++row) {
    blend_mask_row(dst, src, col_end - col_start, bgra);
    src += mask->width;
    dst += img->byte_stride;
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
