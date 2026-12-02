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

#ifndef MINIBAR_GFX_GFX_INTERNAL_H_
#define MINIBAR_GFX_GFX_INTERNAL_H_

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#ifdef __SSE2__
#include <emmintrin.h>
#elif defined(__ARM_NEON)
#include <arm_neon.h>
#endif

#include <base/color.h>
#include <gfx/image.h>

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

static inline void clip_rect(image_t* img, int* x1, int* y1, int* x2, int* y2) {
  *x1 = clamp(*x1, 0, img->width);
  *y1 = clamp(*y1, 0, img->height);
  *x2 = clamp(*x2, 0, img->width);
  *y2 = clamp(*y2, 0, img->height);
}

// Pixel words.
//
// A pixel is four bytes in memory (B, G, R, A, see image_t). The routines in this module handle a
// pixel as a "pixel word": the four bytes loaded as they are into a uint32_t (load32()), which is
// processed and stored back (store32()). Which bits of the word a component ends up in depends on
// the byte order of the machine, so a pixel word must never be taken apart with shifts: use
// pack_pixel() and color_to_pixel() to make one, and treat it as four anonymous byte lanes
// otherwise (all components of a premultiplied pixel are processed in the same way). The SSE2 and
// NEON code paths assume a little-endian machine, which holds for the targets that have them.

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
static inline void blend_row(uint8_t* dst, const uint8_t* src, int count) {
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
static inline void blend_row(uint8_t* dst, const uint8_t* src, int count) {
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
static inline void blend_row(uint8_t* dst, const uint8_t* src, int count) {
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

// Convert a color (a value, see color_t) to a pixel (bytes in memory, see image_t), as a pixel
// word. This is the only place where a color becomes a pixel.
static inline uint32_t color_to_pixel(color_t color) {
  return pack_pixel(color_b(color), color_g(color), color_r(color), color_a(color));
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

// Blend a solid color over a pixel: dst = pixel + dst * inv_alpha / 256, where pixel is the
// (premultiplied) color and inv_alpha is 256 - alpha (see blend_pixel()).
static inline void blend_color_pixel(uint8_t* dst, uint32_t pixel, uint32_t inv_alpha) {
  const uint32_t d = load32(dst);
  const uint32_t even = (((d & 0x00ff00ffU) * inv_alpha) >> 8) & 0x00ff00ffU;
  const uint32_t odd = (((d >> 8) & 0x00ff00ffU) * inv_alpha) & 0xff00ff00U;
  store32(dst, pixel + (even | odd));
}

// Blend a solid color over a row of pixels (see blend_color_pixel()).
static inline void blend_color_row(uint8_t* dst, uint32_t pixel, uint32_t inv_alpha, int count) {
  int i = 0;
#ifdef __SSE2__
  // 4 pixels at a time, as in blend_row().
  const __m128i s = _mm_set1_epi32((int)pixel);
  const __m128i ia = _mm_set1_epi16((short)inv_alpha);
  const __m128i hi_bytes = _mm_set1_epi16((short)0xff00);
  for (; i + 4 <= count; i += 4) {
    const __m128i d = _mm_loadu_si128((const __m128i*)dst);
    const __m128i even = _mm_mulhi_epu16(_mm_slli_epi16(d, 8), ia);
    const __m128i odd = _mm_and_si128(_mm_mullo_epi16(_mm_srli_epi16(d, 8), ia), hi_bytes);
    _mm_storeu_si128((__m128i*)dst, _mm_add_epi8(s, _mm_or_si128(even, odd)));
    dst += 16;
  }
#elif defined(__ARM_NEON)
  // 4 pixels at a time. The pixel bytes are widened to 16 bits, since inv_alpha can be 256.
  const uint8x16_t s = vreinterpretq_u8_u32(vdupq_n_u32(pixel));
  const uint16x8_t ia = vdupq_n_u16((uint16_t)inv_alpha);
  for (; i + 4 <= count; i += 4) {
    const uint8x16_t d = vld1q_u8(dst);
    const uint8x8_t lo = vshrn_n_u16(vmulq_u16(vmovl_u8(vget_low_u8(d)), ia), 8);
    const uint8x8_t hi = vshrn_n_u16(vmulq_u16(vmovl_u8(vget_high_u8(d)), ia), 8);
    vst1q_u8(dst, vaddq_u8(s, vcombine_u8(lo, hi)));
    dst += 16;
  }
#endif
  for (; i < count; ++i) {
    blend_color_pixel(dst, pixel, inv_alpha);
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

// Blend a solid, translucent color through an 8-bit coverage mask, with the "over" operator, for
// a single pixel. The color is scaled by the coverage, which gives a premultiplied source pixel
// that is blended as by blend_pixel(): src = color * w / 256, dst = src + dst * (256 - src_alpha) /
// 256, where the weight w is the coverage scaled to 0..256. A pixel that the mask does not cover
// is left untouched, and an opaque destination stays opaque.
// With an opaque color this gives the same result as blend_mask_pixel() (within a rounding error).
static inline void blend_mask_pixel_translucent(uint8_t* dst,
                                                uint32_t coverage,
                                                split_color_t c,
                                                uint32_t alpha) {
  const uint32_t w = coverage + (coverage >> 7);  // 0..256
  const uint32_t s_even = ((c.even * w) >> 8) & 0x00ff00ffU;
  const uint32_t s_odd = (c.odd * w) & 0xff00ff00U;
  const uint32_t inv_alpha = 256U - ((alpha * w) >> 8);
  const uint32_t d = load32(dst);
  const uint32_t d_even = (((d & 0x00ff00ffU) * inv_alpha) >> 8) & 0x00ff00ffU;
  const uint32_t d_odd = (((d >> 8) & 0x00ff00ffU) * inv_alpha) & 0xff00ff00U;
  store32(dst, (s_even | s_odd) + (d_even | d_odd));
}

// Blend a solid, translucent color through an 8-bit coverage mask (see
// blend_mask_pixel_translucent()). Opaque colors are drawn with blend_mask_row().
static inline void blend_mask_row_translucent(uint8_t* dst,
                                              const uint8_t* src,
                                              int count,
                                              const uint8_t bgra[4]) {
  const split_color_t c = split_color(bgra);
  const uint32_t alpha = bgra[3];
  int i = 0;
#ifdef __SSE2__
  // 4 pixels at a time, with the even (B, R) and odd (G, A) channels in 16-bit lanes.
  const __m128i lo_bytes = _mm_set1_epi16(0x00ff);
  const __m128i c256 = _mm_set1_epi16(256);
  const __m128i color = _mm_set1_epi32((int)load32(bgra));
  const __m128i c_even = _mm_and_si128(color, lo_bytes);
  const __m128i c_odd = _mm_srli_epi16(color, 8);
  const __m128i a = _mm_set1_epi16((short)alpha);
  for (; i + 4 <= count; i += 4) {
    // Load 4 mask bytes and replicate each weight to both 16-bit lanes of its pixel (0..256).
    __m128i w = _mm_cvtsi32_si128((int32_t)load32(src));
    w = _mm_unpacklo_epi8(w, w);
    w = _mm_and_si128(_mm_unpacklo_epi16(w, w), lo_bytes);
    w = _mm_add_epi16(w, _mm_srli_epi16(w, 7));

    // The source pixels: color * w / 256.
    const __m128i s_even = _mm_srli_epi16(_mm_mullo_epi16(c_even, w), 8);
    const __m128i s_odd = _mm_srli_epi16(_mm_mullo_epi16(c_odd, w), 8);

    // The destination pixels, scaled by 256 - source alpha.
    const __m128i ia = _mm_sub_epi16(c256, _mm_srli_epi16(_mm_mullo_epi16(a, w), 8));
    const __m128i d = _mm_loadu_si128((const __m128i*)dst);
    const __m128i d_even = _mm_srli_epi16(_mm_mullo_epi16(_mm_and_si128(d, lo_bytes), ia), 8);
    const __m128i d_odd = _mm_srli_epi16(_mm_mullo_epi16(_mm_srli_epi16(d, 8), ia), 8);

    const __m128i even = _mm_add_epi16(s_even, d_even);
    const __m128i odd = _mm_add_epi16(s_odd, d_odd);
    _mm_storeu_si128((__m128i*)dst, _mm_or_si128(even, _mm_slli_epi16(odd, 8)));

    src += 4;
    dst += 16;
  }
#elif defined(__ARM_NEON)
  // 8 pixels at a time, de-interleaved into B, G, R, A planes.
  const uint16x8_t c256 = vdupq_n_u16(256);
  for (; i + 8 <= count; i += 8) {
    const uint8x8_t w8 = vld1_u8(src);
    const uint16x8_t w = vaddl_u8(w8, vshr_n_u8(w8, 7));  // 0..256
    const uint16x8_t ia = vsubq_u16(c256, vshrq_n_u16(vmulq_n_u16(w, (uint16_t)alpha), 8));
    uint8x8x4_t d = vld4_u8(dst);
    for (int k = 0; k < 4; ++k) {
      const uint8x8_t s_k = vshrn_n_u16(vmulq_n_u16(w, bgra[k]), 8);
      const uint8x8_t d_k = vshrn_n_u16(vmulq_u16(vmovl_u8(d.val[k]), ia), 8);
      d.val[k] = vadd_u8(s_k, d_k);
    }
    vst4_u8(dst, d);
    src += 8;
    dst += 32;
  }
#endif
  for (; i < count; ++i) {
    blend_mask_pixel_translucent(dst, src[0], c, alpha);
    src += 1;
    dst += 4;
  }
}

#endif  // MINIBAR_GFX_GFX_INTERNAL_H_
