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

#include <gfx/image_resample.h>

#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#if defined(__SSE2__)
#include <emmintrin.h>
#elif defined(__ARM_NEON)
#include <arm_neon.h>
#endif

#include <gfx/image.h>

typedef struct level_s {
  const uint8_t* pixels;
  int width;
  int height;
  int byte_stride;
} level_t;

typedef struct axis_s {
  int pos;
  int step;
  int max;
} axis_t;

//-------------------------------------------------------------------------------------------------
// Private.
//-------------------------------------------------------------------------------------------------

static inline int half_ceil(int value) {
  return (value / 2) + (value & 1);
}

static inline void axis_init(axis_t* axis, int src_size, int dst_size) {
  axis->step = (int)(((int64_t)src_size << 8) / dst_size);
  axis->pos = (axis->step - 256) >> 1;
  axis->max = (src_size - 1) << 8;
}

static inline void axis_sample(axis_t* axis, int src_size, int* idx0, int* idx1, uint32_t* frac) {
  int pos = axis->pos;
  if (pos < 0) {
    pos = 0;
  } else if (pos > axis->max) {
    pos = axis->max;
  }

  const int i0 = pos >> 8;
  *idx0 = i0;
  *idx1 = (i0 + 1 < src_size) ? i0 + 1 : i0;
  *frac = (uint32_t)(pos & 255);
  axis->pos += axis->step;
}

static inline void bilerp_premul(const level_t* src,
                                 int x0,
                                 int x1,
                                 int y0,
                                 int y1,
                                 uint32_t fx,
                                 uint32_t fy,
                                 uint32_t out[4]) {
  const uint8_t* p00 = src->pixels + ((ptrdiff_t)y0 * src->byte_stride) + ((ptrdiff_t)x0 * 4);
  const uint8_t* p10 = src->pixels + ((ptrdiff_t)y0 * src->byte_stride) + ((ptrdiff_t)x1 * 4);
  const uint8_t* p01 = src->pixels + ((ptrdiff_t)y1 * src->byte_stride) + ((ptrdiff_t)x0 * 4);
  const uint8_t* p11 = src->pixels + ((ptrdiff_t)y1 * src->byte_stride) + ((ptrdiff_t)x1 * 4);

  const uint32_t wx0 = 256U - fx;
  const uint32_t wx1 = fx;
  const uint32_t wy0 = 256U - fy;
  const uint32_t wy1 = fy;

  for (int c = 0; c < 4; ++c) {
    const uint32_t top = ((uint32_t)p00[c] * wx0 + (uint32_t)p10[c] * wx1 + 128U) >> 8;
    const uint32_t bottom = ((uint32_t)p01[c] * wx0 + (uint32_t)p11[c] * wx1 + 128U) >> 8;
    out[c] = (top * wy0 + bottom * wy1 + 128U) >> 8;
  }
}

static inline void halve_pixel_scalar(const uint8_t* row0,
                                      const uint8_t* row1,
                                      int sx0,
                                      int sx1,
                                      uint8_t* dst) {
  const uint8_t* p00 = row0 + ((ptrdiff_t)sx0 * 4);
  const uint8_t* p10 = row0 + ((ptrdiff_t)sx1 * 4);
  const uint8_t* p01 = row1 + ((ptrdiff_t)sx0 * 4);
  const uint8_t* p11 = row1 + ((ptrdiff_t)sx1 * 4);

  for (int c = 0; c < 4; ++c) {
    const uint32_t sum = (uint32_t)p00[c] + (uint32_t)p10[c] + (uint32_t)p01[c] + (uint32_t)p11[c];
    dst[c] = (uint8_t)((sum + 2U) >> 2);
  }
}

#if !defined(__SSE2__) && !defined(__ARM_NEON)
static void halve_pixels_scalar(const uint8_t* src_pixels,
                                int src_w,
                                int src_h,
                                int src_stride,
                                uint8_t* dst_pixels,
                                int dst_w,
                                int dst_h,
                                int dst_stride) {
  for (int y = 0; y < dst_h; ++y) {
    const int sy0 = y * 2;
    const int sy1 = (sy0 + 1 < src_h) ? sy0 + 1 : sy0;
    const uint8_t* row0 = src_pixels + (ptrdiff_t)sy0 * src_stride;
    const uint8_t* row1 = src_pixels + (ptrdiff_t)sy1 * src_stride;
    uint8_t* dst_row = dst_pixels + (ptrdiff_t)y * dst_stride;

    for (int x = 0; x < dst_w; ++x) {
      const int sx0 = x * 2;
      const int sx1 = (sx0 + 1 < src_w) ? sx0 + 1 : sx0;
      halve_pixel_scalar(row0, row1, sx0, sx1, dst_row);
      dst_row += 4;
    }
  }
}
#endif

#if defined(__SSE2__)
// Sum adjacent pixels in a 16-byte chunk. The result for each pixel pair is in the low four 16-bit
// lanes of p01 (pixels 0+1) and p23 (pixels 2+3).
static inline void hpair_sse2(__m128i bytes, __m128i zero, __m128i* p01, __m128i* p23) {
  const __m128i lo = _mm_unpacklo_epi8(bytes, zero);
  const __m128i hi = _mm_unpackhi_epi8(bytes, zero);
  *p01 = _mm_add_epi16(lo, _mm_shuffle_epi32(lo, _MM_SHUFFLE(1, 0, 3, 2)));
  *p23 = _mm_add_epi16(hi, _mm_shuffle_epi32(hi, _MM_SHUFFLE(1, 0, 3, 2)));
}

static void halve_pixels_sse2(const uint8_t* src_pixels,
                              int src_w,
                              int src_h,
                              int src_stride,
                              uint8_t* dst_pixels,
                              int dst_w,
                              int dst_h,
                              int dst_stride) {
  const __m128i zero = _mm_setzero_si128();
  const __m128i two = _mm_set1_epi16(2);

  for (int y = 0; y < dst_h; ++y) {
    const int sy0 = y * 2;
    const int sy1 = (sy0 + 1 < src_h) ? sy0 + 1 : sy0;
    const uint8_t* row0 = src_pixels + ((ptrdiff_t)sy0 * src_stride);
    const uint8_t* row1 = src_pixels + ((ptrdiff_t)sy1 * src_stride);
    const uint8_t* s0 = row0;
    const uint8_t* s1 = row1;
    uint8_t* dst_row = dst_pixels + ((ptrdiff_t)y * dst_stride);
    uint8_t* d = dst_row;
    int x = 0;

    for (; x <= dst_w - 4 && ((int64_t)x * 2) + 8 <= src_w; x += 4) {
      const __m128i r0a = _mm_loadu_si128((const __m128i*)s0);
      const __m128i r0b = _mm_loadu_si128((const __m128i*)(s0 + 16));
      const __m128i r1a = _mm_loadu_si128((const __m128i*)s1);
      const __m128i r1b = _mm_loadu_si128((const __m128i*)(s1 + 16));

      __m128i h00;
      __m128i h01;
      __m128i h02;
      __m128i h03;
      hpair_sse2(r0a, zero, &h00, &h01);
      hpair_sse2(r0b, zero, &h02, &h03);

      __m128i h10;
      __m128i h11;
      __m128i h12;
      __m128i h13;
      hpair_sse2(r1a, zero, &h10, &h11);
      hpair_sse2(r1b, zero, &h12, &h13);

      const __m128i o0 = _mm_srli_epi16(_mm_add_epi16(_mm_add_epi16(h00, h10), two), 2);
      const __m128i o1 = _mm_srli_epi16(_mm_add_epi16(_mm_add_epi16(h01, h11), two), 2);
      const __m128i o2 = _mm_srli_epi16(_mm_add_epi16(_mm_add_epi16(h02, h12), two), 2);
      const __m128i o3 = _mm_srli_epi16(_mm_add_epi16(_mm_add_epi16(h03, h13), two), 2);

      const __m128i out01 = _mm_unpacklo_epi64(o0, o1);
      const __m128i out23 = _mm_unpacklo_epi64(o2, o3);
      _mm_storeu_si128((__m128i*)d, _mm_packus_epi16(out01, out23));

      s0 += 32;
      s1 += 32;
      d += 16;
    }

    for (; x < dst_w; ++x) {
      const int sx0 = x * 2;
      const int sx1 = (sx0 + 1 < src_w) ? sx0 + 1 : sx0;
      halve_pixel_scalar(row0, row1, sx0, sx1, d);
      d += 4;
    }
  }
}
#elif defined(__ARM_NEON)
// Sum adjacent pixels in a 16-bit vector. The result for pixels 0+1 is in the low four lanes.
static inline uint16x4_t hpair_neon(uint16x8_t px) {
  return vget_low_u16(vaddq_u16(px, vextq_u16(px, px, 4)));
}

static void halve_pixels_neon(const uint8_t* src_pixels,
                              int src_w,
                              int src_h,
                              int src_stride,
                              uint8_t* dst_pixels,
                              int dst_w,
                              int dst_h,
                              int dst_stride) {
  const uint16x4_t two = vdup_n_u16(2);

  for (int y = 0; y < dst_h; ++y) {
    const int sy0 = y * 2;
    const int sy1 = (sy0 + 1 < src_h) ? sy0 + 1 : sy0;
    const uint8_t* row0 = src_pixels + (ptrdiff_t)sy0 * src_stride;
    const uint8_t* row1 = src_pixels + (ptrdiff_t)sy1 * src_stride;
    const uint8_t* s0 = row0;
    const uint8_t* s1 = row1;
    uint8_t* dst_row = dst_pixels + (ptrdiff_t)y * dst_stride;
    uint8_t* d = dst_row;
    int x = 0;

    for (; x <= dst_w - 4 && (int64_t)x * 2 + 8 <= src_w; x += 4) {
      const uint8x16_t r0a = vld1q_u8(s0);
      const uint8x16_t r0b = vld1q_u8(s0 + 16);
      const uint8x16_t r1a = vld1q_u8(s1);
      const uint8x16_t r1b = vld1q_u8(s1 + 16);

      const uint16x4_t h00 = hpair_neon(vmovl_u8(vget_low_u8(r0a)));
      const uint16x4_t h01 = hpair_neon(vmovl_u8(vget_high_u8(r0a)));
      const uint16x4_t h02 = hpair_neon(vmovl_u8(vget_low_u8(r0b)));
      const uint16x4_t h03 = hpair_neon(vmovl_u8(vget_high_u8(r0b)));

      const uint16x4_t h10 = hpair_neon(vmovl_u8(vget_low_u8(r1a)));
      const uint16x4_t h11 = hpair_neon(vmovl_u8(vget_high_u8(r1a)));
      const uint16x4_t h12 = hpair_neon(vmovl_u8(vget_low_u8(r1b)));
      const uint16x4_t h13 = hpair_neon(vmovl_u8(vget_high_u8(r1b)));

      const uint16x4_t o0 = vshr_n_u16(vadd_u16(vadd_u16(h00, h10), two), 2);
      const uint16x4_t o1 = vshr_n_u16(vadd_u16(vadd_u16(h01, h11), two), 2);
      const uint16x4_t o2 = vshr_n_u16(vadd_u16(vadd_u16(h02, h12), two), 2);
      const uint16x4_t o3 = vshr_n_u16(vadd_u16(vadd_u16(h03, h13), two), 2);

      const uint8x8_t out01 = vmovn_u16(vcombine_u16(o0, o1));
      const uint8x8_t out23 = vmovn_u16(vcombine_u16(o2, o3));
      vst1q_u8(d, vcombine_u8(out01, out23));

      s0 += 32;
      s1 += 32;
      d += 16;
    }

    for (; x < dst_w; ++x) {
      const int sx0 = x * 2;
      const int sx1 = (sx0 + 1 < src_w) ? sx0 + 1 : sx0;
      halve_pixel_scalar(row0, row1, sx0, sx1, d);
      d += 4;
    }
  }
}
#endif

static void halve_pixels(const uint8_t* src_pixels,
                         int src_w,
                         int src_h,
                         int src_stride,
                         uint8_t* dst_pixels,
                         int dst_w,
                         int dst_h,
                         int dst_stride) {
#if defined(__SSE2__)
  halve_pixels_sse2(src_pixels, src_w, src_h, src_stride, dst_pixels, dst_w, dst_h, dst_stride);
#elif defined(__ARM_NEON)
  halve_pixels_neon(src_pixels, src_w, src_h, src_stride, dst_pixels, dst_w, dst_h, dst_stride);
#else
  halve_pixels_scalar(src_pixels, src_w, src_h, src_stride, dst_pixels, dst_w, dst_h, dst_stride);
#endif
}

static void resample_row_horizontal(const level_t* src,
                                    int y,
                                    const axis_t* x_axis,
                                    int dst_w,
                                    uint8_t* dst_row) {
  const uint8_t* src_row = src->pixels + ((ptrdiff_t)y * src->byte_stride);
  axis_t row_axis = *x_axis;

  for (int ox = 0; ox < dst_w; ++ox) {
    int x0;
    int x1;
    uint32_t fx;
    axis_sample(&row_axis, src->width, &x0, &x1, &fx);

    const uint8_t* p0 = src_row + ((ptrdiff_t)x0 * 4);
    const uint8_t* p1 = src_row + ((ptrdiff_t)x1 * 4);
    const uint32_t wx0 = 256U - fx;
    const uint32_t wx1 = fx;

    for (int c = 0; c < 4; ++c) {
      dst_row[c] = (uint8_t)(((uint32_t)p0[c] * wx0 + (uint32_t)p1[c] * wx1 + 128U) >> 8);
    }
    dst_row += 4;
  }
}

static inline void blend_pixel_scalar(const uint8_t* row0,
                                      const uint8_t* row1,
                                      uint32_t wy0,
                                      uint32_t wy1,
                                      uint8_t* dst) {
  for (int c = 0; c < 4; ++c) {
    dst[c] = (uint8_t)(((uint32_t)row0[c] * wy0 + (uint32_t)row1[c] * wy1 + 128U) >> 8);
  }
}

#if !defined(__SSE2__) && !defined(__ARM_NEON)
static void blend_rows_scalar(const uint8_t* row0,
                              const uint8_t* row1,
                              uint32_t fy,
                              int dst_w,
                              uint8_t* dst_row) {
  const uint32_t wy0 = 256U - fy;
  const uint32_t wy1 = fy;

  for (int x = 0; x < dst_w; ++x) {
    blend_pixel_scalar(row0, row1, wy0, wy1, dst_row);
    row0 += 4;
    row1 += 4;
    dst_row += 4;
  }
}
#endif

#if defined(__SSE2__)
static void blend_rows_sse2(const uint8_t* row0,
                            const uint8_t* row1,
                            uint32_t fy,
                            int dst_w,
                            uint8_t* dst_row) {
  const uint32_t wy0 = 256U - fy;
  const uint32_t wy1 = fy;

  const __m128i zero = _mm_setzero_si128();
  const __m128i w0 = _mm_set1_epi16((short)(wy0 << 8));
  const __m128i w1 = _mm_set1_epi16((short)(wy1 << 8));
  const __m128i bias = _mm_set1_epi16(1);

  const int n = dst_w * 4;
  int i = 0;

  for (; i <= n - 16; i += 16) {
    const __m128i r0 = _mm_loadu_si128((const __m128i*)(row0 + i));
    const __m128i r1 = _mm_loadu_si128((const __m128i*)(row1 + i));

    const __m128i a0 = _mm_unpacklo_epi8(r0, zero);
    const __m128i a1 = _mm_unpackhi_epi8(r0, zero);
    const __m128i b0 = _mm_unpacklo_epi8(r1, zero);
    const __m128i b1 = _mm_unpackhi_epi8(r1, zero);

    const __m128i s0 =
        _mm_add_epi16(_mm_add_epi16(_mm_mulhi_epu16(a0, w0), _mm_mulhi_epu16(b0, w1)), bias);
    const __m128i s1 =
        _mm_add_epi16(_mm_add_epi16(_mm_mulhi_epu16(a1, w0), _mm_mulhi_epu16(b1, w1)), bias);

    _mm_storeu_si128((__m128i*)(dst_row + i), _mm_packus_epi16(s0, s1));
  }

  for (; i < n; i += 4) {
    blend_pixel_scalar(row0 + i, row1 + i, wy0, wy1, dst_row + i);
  }
}
#elif defined(__ARM_NEON)
static void blend_rows_neon(const uint8_t* row0,
                            const uint8_t* row1,
                            uint32_t fy,
                            int dst_w,
                            uint8_t* dst_row) {
  const uint32_t wy0 = 256U - fy;
  const uint32_t wy1 = fy;

  const uint16x8_t w0 = vdupq_n_u16((uint16_t)wy0);
  const uint16x8_t w1 = vdupq_n_u16((uint16_t)wy1);
  const uint16x8_t rounding = vdupq_n_u16(128);

  const int n = dst_w * 4;
  int i = 0;

  for (; i <= n - 16; i += 16) {
    const uint8x16_t r0 = vld1q_u8(row0 + i);
    const uint8x16_t r1 = vld1q_u8(row1 + i);

    const uint16x8_t a0 = vmovl_u8(vget_low_u8(r0));
    const uint16x8_t a1 = vmovl_u8(vget_high_u8(r0));
    const uint16x8_t b0 = vmovl_u8(vget_low_u8(r1));
    const uint16x8_t b1 = vmovl_u8(vget_high_u8(r1));

    const uint16x8_t s0 =
        vshrq_n_u16(vaddq_u16(vaddq_u16(vmulq_u16(a0, w0), vmulq_u16(b0, w1)), rounding), 8);
    const uint16x8_t s1 =
        vshrq_n_u16(vaddq_u16(vaddq_u16(vmulq_u16(a1, w0), vmulq_u16(b1, w1)), rounding), 8);

    vst1q_u8(dst_row + i, vcombine_u8(vmovn_u16(s0), vmovn_u16(s1)));
  }

  for (; i < n; i += 4) {
    blend_pixel_scalar(row0 + i, row1 + i, wy0, wy1, dst_row + i);
  }
}
#endif

static void blend_rows(const uint8_t* row0,
                       const uint8_t* row1,
                       uint32_t fy,
                       int dst_w,
                       uint8_t* dst_row) {
  if (fy == 0) {
    memcpy(dst_row, row0, (size_t)dst_w * 4);
    return;
  }

#if defined(__SSE2__)
  blend_rows_sse2(row0, row1, fy, dst_w, dst_row);
#elif defined(__ARM_NEON)
  blend_rows_neon(row0, row1, fy, dst_w, dst_row);
#else
  blend_rows_scalar(row0, row1, fy, dst_w, dst_row);
#endif
}

typedef struct hrow_cache_s {
  int y[2];
  uint8_t* rows[2];
  int next;
} hrow_cache_t;

static int hrow_cache_find(const hrow_cache_t* cache, int y) {
  if (cache->y[0] == y) {
    return 0;
  }
  if (cache->y[1] == y) {
    return 1;
  }
  return -1;
}

static int hrow_cache_store(hrow_cache_t* cache, int y, int protected_slot) {
  int slot = cache->next;
  if (slot == protected_slot) {
    slot ^= 1;
  }
  cache->y[slot] = y;
  cache->next = slot ^ 1;
  return slot;
}

// This fallback routine should never be used (only for OOM situations). Consider removing it or
// replacing it with a much cruder and simpler nearest neighbor sampler.
static void resample_bilinear_fallback(const level_t* src,
                                       image_t* target,
                                       int dst_x,
                                       int dst_y,
                                       int dst_w,
                                       int dst_h) {
  axis_t x_axis;
  axis_t y_axis;
  axis_init(&x_axis, src->width, dst_w);
  axis_init(&y_axis, src->height, dst_h);

  for (int oy = 0; oy < dst_h; ++oy) {
    int y0;
    int y1;
    uint32_t fy;
    axis_sample(&y_axis, src->height, &y0, &y1, &fy);

    axis_t row_x_axis = x_axis;
    uint8_t* dst_row =
        target->pixels + ((ptrdiff_t)(dst_y + oy) * target->byte_stride) + ((ptrdiff_t)dst_x * 4);

    for (int ox = 0; ox < dst_w; ++ox) {
      int x0;
      int x1;
      uint32_t fx;
      axis_sample(&row_x_axis, src->width, &x0, &x1, &fx);

      uint32_t out[4];
      bilerp_premul(src, x0, x1, y0, y1, fx, fy, out);

      for (int c = 0; c < 4; ++c) {
        dst_row[c] = (uint8_t)out[c];
      }
      dst_row += 4;
    }
  }
}

static void resample_bilinear(const level_t* src,
                              image_t* target,
                              int dst_x,
                              int dst_y,
                              int dst_w,
                              int dst_h) {
  const size_t row_bytes = (size_t)dst_w * 4;
  uint8_t* cache_mem = malloc(row_bytes * 2);
  if (cache_mem == NULL) {
    resample_bilinear_fallback(src, target, dst_x, dst_y, dst_w, dst_h);
    return;
  }

  axis_t x_axis;
  axis_t y_axis;
  axis_init(&x_axis, src->width, dst_w);
  axis_init(&y_axis, src->height, dst_h);

  hrow_cache_t cache = {
      .y = {-1, -1},
      .rows = {cache_mem, cache_mem + row_bytes},
      .next = 0,
  };

  for (int oy = 0; oy < dst_h; ++oy) {
    int y0;
    int y1;
    uint32_t fy;
    axis_sample(&y_axis, src->height, &y0, &y1, &fy);

    int slot0 = hrow_cache_find(&cache, y0);
    if (slot0 < 0) {
      const int y1_slot = (y1 != y0) ? hrow_cache_find(&cache, y1) : -1;
      slot0 = hrow_cache_store(&cache, y0, y1_slot);
      resample_row_horizontal(src, y0, &x_axis, dst_w, cache.rows[slot0]);
    }

    int slot1 = slot0;
    if (y1 != y0) {
      slot1 = hrow_cache_find(&cache, y1);
      if (slot1 < 0) {
        slot1 = hrow_cache_store(&cache, y1, slot0);
        resample_row_horizontal(src, y1, &x_axis, dst_w, cache.rows[slot1]);
      }
    }

    uint8_t* dst_row =
        target->pixels + ((ptrdiff_t)(dst_y + oy) * target->byte_stride) + ((ptrdiff_t)dst_x * 4);
    blend_rows(cache.rows[slot0], cache.rows[slot1], fy, dst_w, dst_row);
  }

  free(cache_mem);
}

static void blit_level(const level_t* src, image_t* target, int dst_x, int dst_y) {
  for (int y = 0; y < src->height; ++y) {
    const uint8_t* src_row = src->pixels + ((ptrdiff_t)y * src->byte_stride);
    uint8_t* dst_row =
        target->pixels + ((ptrdiff_t)(dst_y + y) * target->byte_stride) + ((ptrdiff_t)dst_x * 4);
    memcpy(dst_row, src_row, (size_t)src->width * 4);
  }
}

static void compute_dest_rect(int src_w,
                              int src_h,
                              int target_w,
                              int target_h,
                              int* dst_w,
                              int* dst_h,
                              int* dst_x,
                              int* dst_y) {
  const int64_t lhs = (int64_t)target_w * src_h;
  const int64_t rhs = (int64_t)target_h * src_w;

  if (lhs <= rhs) {
    *dst_w = target_w;
    *dst_h = (int)(((int64_t)src_h * target_w + src_w / 2) / src_w);
  } else {
    *dst_h = target_h;
    *dst_w = (int)(((int64_t)src_w * target_h + src_h / 2) / src_h);
  }

  if (*dst_w < 1) {
    *dst_w = 1;
  } else if (*dst_w > target_w) {
    *dst_w = target_w;
  }
  if (*dst_h < 1) {
    *dst_h = 1;
  } else if (*dst_h > target_h) {
    *dst_h = target_h;
  }

  *dst_x = (target_w - *dst_w) / 2;
  *dst_y = (target_h - *dst_h) / 2;
}

//-------------------------------------------------------------------------------------------------
// Public API.
//-------------------------------------------------------------------------------------------------

image_t* image_resample(const image_t* self, int target_width, int target_height) {
  if (self == NULL || self->pixels == NULL || self->width <= 0 || self->height <= 0 ||
      target_width <= 0 || target_height <= 0) {
    return NULL;
  }

  image_t* target = image_create(target_width, target_height, NULL, 0);
  if (target == NULL) {
    return NULL;
  }

  int dst_w;
  int dst_h;
  int dst_x;
  int dst_y;
  compute_dest_rect(
      self->width, self->height, target->width, target->height, &dst_w, &dst_h, &dst_x, &dst_y);

  if (dst_w != target->width || dst_h != target->height) {
    // If the target needs zero-padding, fill the entire image with zeros.
    // TODO(m): This could be optimized to only zero out the rows/columns that need to be zero.
    memset(target->pixels, 0, (size_t)target->byte_stride * (size_t)target->height);
  }

  int mip_w = self->width;
  int mip_h = self->height;
  int num_halvings = 0;
  while (mip_w > dst_w || mip_h > dst_h) {
    const int next_w = half_ceil(mip_w);
    const int next_h = half_ceil(mip_h);
    if (next_w < dst_w || next_h < dst_h) {
      break;
    }
    mip_w = next_w;
    mip_h = next_h;
    ++num_halvings;
  }

  const uint8_t* mip_pixels = self->pixels;
  int mip_stride = self->byte_stride;
  uint8_t* scratch = NULL;

  if (num_halvings > 0) {
    const int first_w = half_ceil(self->width);
    const int first_h = half_ceil(self->height);
    const int first_stride = first_w * 4;
    const size_t scratch_size = (size_t)first_h * (size_t)first_stride;

    scratch = malloc(scratch_size);
    if (scratch != NULL) {
      halve_pixels(self->pixels,
                   self->width,
                   self->height,
                   self->byte_stride,
                   scratch,
                   first_w,
                   first_h,
                   first_stride);

      int cur_w = first_w;
      int cur_h = first_h;
      for (int i = 1; i < num_halvings; ++i) {
        const int next_w = half_ceil(cur_w);
        const int next_h = half_ceil(cur_h);
        halve_pixels(scratch, cur_w, cur_h, cur_w * 4, scratch, next_w, next_h, next_w * 4);
        cur_w = next_w;
        cur_h = next_h;
      }

      mip_pixels = scratch;
      mip_stride = cur_w * 4;
      mip_w = cur_w;
      mip_h = cur_h;
    } else {
      mip_w = self->width;
      mip_h = self->height;
    }
  }

  const level_t mip = {
      .pixels = mip_pixels,
      .width = mip_w,
      .height = mip_h,
      .byte_stride = mip_stride,
  };

  if (mip_w == dst_w && mip_h == dst_h) {
    blit_level(&mip, target, dst_x, dst_y);
  } else {
    resample_bilinear(&mip, target, dst_x, dst_y, dst_w, dst_h);
  }

  free(scratch);
  return target;
}
