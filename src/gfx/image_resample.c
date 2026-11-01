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
#include <string.h>

//-------------------------------------------------------------------------------------------------
// Private.
//-------------------------------------------------------------------------------------------------

static void store_bgra(image_t* img, int x, int y, uint32_t r, uint32_t g, uint32_t b, uint32_t a) {
  uint8_t* pixel = img->pixels + ((ptrdiff_t)y * img->byte_stride) + ((ptrdiff_t)x * 4);
  pixel[0] = (uint8_t)b;
  pixel[1] = (uint8_t)g;
  pixel[2] = (uint8_t)r;
  pixel[3] = (uint8_t)a;
}

// Resample an RGBA source image into a destination rectangle using area averaging. This is used
// when the source is downscaled in at least one dimension.
static void resample_box(const uint8_t* src,
                         int src_w,
                         int src_h,
                         image_t* dst,
                         int dst_x,
                         int dst_y,
                         int dst_w,
                         int dst_h) {
  for (int y = 0; y < dst_h; ++y) {
    const int sy0 = y * src_h / dst_h;
    int sy1 = (y + 1) * src_h / dst_h;
    if (sy1 <= sy0) {
      sy1 = sy0 + 1;
    }

    for (int x = 0; x < dst_w; ++x) {
      const int sx0 = x * src_w / dst_w;
      int sx1 = (x + 1) * src_w / dst_w;
      if (sx1 <= sx0) {
        sx1 = sx0 + 1;
      }

      uint64_t sum_r = 0;
      uint64_t sum_g = 0;
      uint64_t sum_b = 0;
      uint64_t sum_a = 0;
      uint64_t count = 0;

      for (int sy = sy0; sy < sy1; ++sy) {
        const uint8_t* row = src + ((ptrdiff_t)sy * src_w * 4);
        for (int sx = sx0; sx < sx1; ++sx) {
          const uint8_t* pixel = row + ((ptrdiff_t)sx * 4);
          const uint64_t a = (uint64_t)pixel[3];
          sum_r += a * (uint64_t)pixel[0];
          sum_g += a * (uint64_t)pixel[1];
          sum_b += a * (uint64_t)pixel[2];
          sum_a += a;
          ++count;
        }
      }

      uint32_t r = 0;
      uint32_t g = 0;
      uint32_t b = 0;
      uint32_t a = 0;
      if (count > 0) {
        a = (uint32_t)((sum_a + (count / 2)) / count);
      }
      if (sum_a > 0) {
        r = (uint32_t)((sum_r + (sum_a / 2)) / sum_a);
        g = (uint32_t)((sum_g + (sum_a / 2)) / sum_a);
        b = (uint32_t)((sum_b + (sum_a / 2)) / sum_a);
      }
      store_bgra(dst, dst_x + x, dst_y + y, r, g, b, a);
    }
  }
}

static uint32_t lerp_channel(uint32_t c00,
                             uint32_t c10,
                             uint32_t c01,
                             uint32_t c11,
                             float tx,
                             float ty) {
  const float top = (float)c00 + (((float)c10 - (float)c00) * tx);
  const float bottom = (float)c01 + (((float)c11 - (float)c01) * tx);
  return (uint32_t)(top + ((bottom - top) * ty) + 0.5f);
}

// Resample an RGBA source image into a destination rectangle using bilinear interpolation. This is
// used when the source is upscaled in both dimensions. Sources are interpolated in premultiplied
// form to avoid dark fringes around transparent pixels.
static void resample_bilinear(const uint8_t* src,
                              int src_w,
                              int src_h,
                              image_t* dst,
                              int dst_x,
                              int dst_y,
                              int dst_w,
                              int dst_h) {
  for (int y = 0; y < dst_h; ++y) {
    float fy = ((((float)y + 0.5f) * (float)src_h) / (float)dst_h) - 0.5f;
    if (fy < 0.0f) {
      fy = 0.0f;
    }
    if (fy > (float)(src_h - 1)) {
      fy = (float)(src_h - 1);
    }
    const int y0 = (int)fy;
    const int y1 = (y0 + 1 < src_h) ? y0 + 1 : y0;
    const float ty = fy - (float)y0;

    for (int x = 0; x < dst_w; ++x) {
      float fx = ((((float)x + 0.5f) * (float)src_w) / (float)dst_w) - 0.5f;
      if (fx < 0.0f) {
        fx = 0.0f;
      }
      if (fx > (float)(src_w - 1)) {
        fx = (float)(src_w - 1);
      }
      const int x0 = (int)fx;
      const int x1 = (x0 + 1 < src_w) ? x0 + 1 : x0;
      const float tx = fx - (float)x0;

      const uint8_t* p00 = src + ((((ptrdiff_t)y0 * src_w) + x0) * 4);
      const uint8_t* p10 = src + ((((ptrdiff_t)y0 * src_w) + x1) * 4);
      const uint8_t* p01 = src + ((((ptrdiff_t)y1 * src_w) + x0) * 4);
      const uint8_t* p11 = src + ((((ptrdiff_t)y1 * src_w) + x1) * 4);

      const uint32_t a00 = p00[3];
      const uint32_t a10 = p10[3];
      const uint32_t a01 = p01[3];
      const uint32_t a11 = p11[3];

      const uint32_t r = lerp_channel((uint32_t)p00[0] * a00,
                                      (uint32_t)p10[0] * a10,
                                      (uint32_t)p01[0] * a01,
                                      (uint32_t)p11[0] * a11,
                                      tx,
                                      ty);
      const uint32_t g = lerp_channel((uint32_t)p00[1] * a00,
                                      (uint32_t)p10[1] * a10,
                                      (uint32_t)p01[1] * a01,
                                      (uint32_t)p11[1] * a11,
                                      tx,
                                      ty);
      const uint32_t b = lerp_channel((uint32_t)p00[2] * a00,
                                      (uint32_t)p10[2] * a10,
                                      (uint32_t)p01[2] * a01,
                                      (uint32_t)p11[2] * a11,
                                      tx,
                                      ty);
      const uint32_t a = lerp_channel(a00, a10, a01, a11, tx, ty);

      uint32_t out_r = 0;
      uint32_t out_g = 0;
      uint32_t out_b = 0;
      if (a > 0) {
        out_r = (r + (a / 2)) / a;
        out_g = (g + (a / 2)) / a;
        out_b = (b + (a / 2)) / a;
      }
      store_bgra(dst, dst_x + x, dst_y + y, out_r, out_g, out_b, a);
    }
  }
}

static void copy_rgba_to_bgra(const uint8_t* src,
                              int src_w,
                              int src_h,
                              image_t* dst,
                              int dst_x,
                              int dst_y) {
  for (int y = 0; y < src_h; ++y) {
    const uint8_t* src_pixel = src + ((ptrdiff_t)y * src_w * 4);
    for (int x = 0; x < src_w; ++x) {
      store_bgra(dst, dst_x + x, dst_y + y, src_pixel[0], src_pixel[1], src_pixel[2], src_pixel[3]);
      src_pixel += 4;
    }
  }
}

//-------------------------------------------------------------------------------------------------
// Public API.
//-------------------------------------------------------------------------------------------------

image_t* image_resample(const image_t* self, int target_width, int target_height) {
  if (self == NULL || target_width <= 0 || target_height <= 0) {
    return NULL;
  }

  image_t* target = image_create(target_width, target_height, NULL, 0);
  if (target == NULL) {
    return NULL;
  }

  memset(target->pixels, 0, (size_t)target->byte_stride * (size_t)target->height);

  float scale_x = (float)target->height / (float)self->width;
  float scale_y = (float)target->height / (float)self->height;
  const float scale = scale_x < scale_y ? scale_x : scale_y;

  int dst_w = (int)(((float)self->width * scale) + 0.5f);
  int dst_h = (int)(((float)self->height * scale) + 0.5f);
  if (dst_w < 1) {
    dst_w = 1;
  }
  if (dst_h < 1) {
    dst_h = 1;
  }
  if (dst_w > target->width) {
    dst_w = target->width;
  }
  if (dst_h > target->height) {
    dst_h = target->height;
  }

  const int dst_x = (target->width - dst_w) / 2;
  const int dst_y = (target->height - dst_h) / 2;

  if (dst_w == self->width && dst_h == self->height) {
    copy_rgba_to_bgra(self->pixels, self->width, self->height, target, dst_x, dst_y);
  } else if (dst_w < self->width || dst_h < self->height) {
    resample_box(self->pixels, self->width, self->height, target, dst_x, dst_y, dst_w, dst_h);
  } else {
    resample_bilinear(self->pixels, self->width, self->height, target, dst_x, dst_y, dst_w, dst_h);
  }

  return target;
}
