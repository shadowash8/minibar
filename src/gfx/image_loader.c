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

#include "image_loader.h"

#include <errno.h>
#include <fcntl.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "../../third_party/stb/stb_image.h"

#define LOG_MODULE "image_loader"
#define LOG_ENABLE_DBG 0
#include "base/log.h"

// Do not decode arbitrarily large files. Desktop icons are small; anything above these limits is
// either malformed or not a desktop icon.
#define MAX_FILE_BYTES ((uintmax_t)4U * 1024U * 1024U)
#define MAX_SOURCE_DIMENSION 1024
#define MAX_SOURCE_PIXELS ((int64_t)1024 * 1024)
#define MAX_TARGET_DIMENSION 4096

//-------------------------------------------------------------------------------------------------
// Private helpers.
//-------------------------------------------------------------------------------------------------

static bool is_png(const unsigned char* data, size_t size) {
  static const unsigned char PNG_SIGNATURE[8] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n'};
  if (size < sizeof(PNG_SIGNATURE)) {
    return false;
  }
  if (memcmp(data, PNG_SIGNATURE, sizeof(PNG_SIGNATURE)) != 0) {
    return false;
  }
  return true;
}

// Read a regular file into memory. The caller owns the returned buffer.
static unsigned char* read_file(const char* path, size_t* out_size) {
  const int fd = open(path, O_RDONLY | O_CLOEXEC);
  if (fd < 0) {
    return NULL;
  }

  struct stat st;
  if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode) || st.st_size <= 0 ||
      (uintmax_t)st.st_size > MAX_FILE_BYTES) {
    close(fd);
    return NULL;
  }

  const size_t size = (size_t)st.st_size;
  unsigned char* data = (unsigned char*)malloc(size);
  if (data == NULL) {
    close(fd);
    return NULL;
  }

  size_t done = 0;
  while (done < size) {
    const ssize_t num_read = read(fd, data + done, size - done);
    if (num_read < 0) {
      if (errno == EINTR) {
        continue;
      }
      free(data);
      close(fd);
      return NULL;
    }
    if (num_read == 0) {
      break;
    }
    done += (size_t)num_read;
  }

  close(fd);

  if (done != size) {
    free(data);
    return NULL;
  }

  *out_size = size;
  return data;
}

static void store_bgra(image_t* img,
                       int x,
                       int y,
                       unsigned int r,
                       unsigned int g,
                       unsigned int b,
                       unsigned int a) {
  unsigned char* pixel =
      img->pixels + ((ptrdiff_t)y * img->byte_stride) + ((ptrdiff_t)x * 4);
  pixel[0] = (unsigned char)b;
  pixel[1] = (unsigned char)g;
  pixel[2] = (unsigned char)r;
  pixel[3] = (unsigned char)a;
}

// Resample an RGBA source image into a destination rectangle using area averaging. This is used
// when the source is downscaled in at least one dimension.
static void resample_box(const unsigned char* src,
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
        const unsigned char* row = src + ((ptrdiff_t)sy * src_w * 4);
        for (int sx = sx0; sx < sx1; ++sx) {
          const unsigned char* pixel = row + ((ptrdiff_t)sx * 4);
          const uint64_t a = pixel[3];
          sum_r += (uint64_t)pixel[0] * a;
          sum_g += (uint64_t)pixel[1] * a;
          sum_b += (uint64_t)pixel[2] * a;
          sum_a += a;
          ++count;
        }
      }

      unsigned int r = 0;
      unsigned int g = 0;
      unsigned int b = 0;
      unsigned int a = 0;
      if (count > 0) {
        a = (unsigned int)((sum_a + (count / 2)) / count);
      }
      if (sum_a > 0) {
        r = (unsigned int)((sum_r + (sum_a / 2)) / sum_a);
        g = (unsigned int)((sum_g + (sum_a / 2)) / sum_a);
        b = (unsigned int)((sum_b + (sum_a / 2)) / sum_a);
      }
      store_bgra(dst, dst_x + x, dst_y + y, r, g, b, a);
    }
  }
}

static unsigned int lerp_channel(unsigned int c00,
                                 unsigned int c10,
                                 unsigned int c01,
                                 unsigned int c11,
                                 float tx,
                                 float ty) {
  const float top = (float)c00 + (((float)c10 - (float)c00) * tx);
  const float bottom = (float)c01 + (((float)c11 - (float)c01) * tx);
  return (unsigned int)(top + ((bottom - top) * ty) + 0.5f);
}

// Resample an RGBA source image into a destination rectangle using bilinear interpolation. This is
// used when the source is upscaled in both dimensions. Sources are interpolated in premultiplied
// form to avoid dark fringes around transparent pixels.
static void resample_bilinear(const unsigned char* src,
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

      const unsigned char* p00 = src + ((((ptrdiff_t)y0 * src_w) + x0) * 4);
      const unsigned char* p10 = src + ((((ptrdiff_t)y0 * src_w) + x1) * 4);
      const unsigned char* p01 = src + ((((ptrdiff_t)y1 * src_w) + x0) * 4);
      const unsigned char* p11 = src + ((((ptrdiff_t)y1 * src_w) + x1) * 4);

      const unsigned int a00 = p00[3];
      const unsigned int a10 = p10[3];
      const unsigned int a01 = p01[3];
      const unsigned int a11 = p11[3];

      const unsigned int r = lerp_channel((unsigned int)p00[0] * a00,
                                          (unsigned int)p10[0] * a10,
                                          (unsigned int)p01[0] * a01,
                                          (unsigned int)p11[0] * a11,
                                          tx,
                                          ty);
      const unsigned int g = lerp_channel((unsigned int)p00[1] * a00,
                                          (unsigned int)p10[1] * a10,
                                          (unsigned int)p01[1] * a01,
                                          (unsigned int)p11[1] * a11,
                                          tx,
                                          ty);
      const unsigned int b = lerp_channel((unsigned int)p00[2] * a00,
                                          (unsigned int)p10[2] * a10,
                                          (unsigned int)p01[2] * a01,
                                          (unsigned int)p11[2] * a11,
                                          tx,
                                          ty);
      const unsigned int a = lerp_channel(a00, a10, a01, a11, tx, ty);

      unsigned int out_r = 0;
      unsigned int out_g = 0;
      unsigned int out_b = 0;
      if (a > 0) {
        out_r = (r + (a / 2)) / a;
        out_g = (g + (a / 2)) / a;
        out_b = (b + (a / 2)) / a;
      }
      store_bgra(dst, dst_x + x, dst_y + y, out_r, out_g, out_b, a);
    }
  }
}

static void copy_rgba_to_bgra(const unsigned char* src,
                              int src_w,
                              int src_h,
                              image_t* dst,
                              int dst_x,
                              int dst_y) {
  for (int y = 0; y < src_h; ++y) {
    const unsigned char* src_pixel = src + ((ptrdiff_t)y * src_w * 4);
    for (int x = 0; x < src_w; ++x) {
      store_bgra(dst, dst_x + x, dst_y + y, src_pixel[0], src_pixel[1], src_pixel[2], src_pixel[3]);
      src_pixel += 4;
    }
  }
}

static image_t* resample_to_image(const unsigned char* src,
                                  int src_w,
                                  int src_h,
                                  int target_w,
                                  int target_h) {
  image_t* dst = image_create(target_w, target_h, NULL, 0);
  if (dst == NULL) {
    return NULL;
  }

  memset(dst->pixels, 0, (size_t)dst->byte_stride * (size_t)dst->height);

  float scale_x = (float)target_w / (float)src_w;
  float scale_y = (float)target_h / (float)src_h;
  const float scale = scale_x < scale_y ? scale_x : scale_y;

  int dst_w = (int)(((float)src_w * scale) + 0.5f);
  int dst_h = (int)(((float)src_h * scale) + 0.5f);
  if (dst_w < 1) {
    dst_w = 1;
  }
  if (dst_h < 1) {
    dst_h = 1;
  }
  if (dst_w > target_w) {
    dst_w = target_w;
  }
  if (dst_h > target_h) {
    dst_h = target_h;
  }

  const int dst_x = (target_w - dst_w) / 2;
  const int dst_y = (target_h - dst_h) / 2;

  if (dst_w == src_w && dst_h == src_h) {
    copy_rgba_to_bgra(src, src_w, src_h, dst, dst_x, dst_y);
  } else if (dst_w < src_w || dst_h < src_h) {
    resample_box(src, src_w, src_h, dst, dst_x, dst_y, dst_w, dst_h);
  } else {
    resample_bilinear(src, src_w, src_h, dst, dst_x, dst_y, dst_w, dst_h);
  }

  return dst;
}

//-------------------------------------------------------------------------------------------------
// Public API.
//-------------------------------------------------------------------------------------------------

image_t* image_load_memory(const unsigned char* data,
                           size_t size,
                           int target_width,
                           int target_height) {
  if (data == NULL || size == 0 || size > MAX_FILE_BYTES || target_width < 1 ||
      target_height < 1 || target_width > MAX_TARGET_DIMENSION ||
      target_height > MAX_TARGET_DIMENSION) {
    return NULL;
  }

  if (!is_png(data, size)) {
    return NULL;
  }

  int width = 0;
  int height = 0;
  int components = 0;
  if (!stbi_info_from_memory(data, (int)size, &width, &height, &components)) {
    return NULL;
  }

  if (width < 1 || height < 1 || width > MAX_SOURCE_DIMENSION || height > MAX_SOURCE_DIMENSION ||
      (int64_t)width * (int64_t)height > MAX_SOURCE_PIXELS) {
    return NULL;
  }

  stbi_uc* pixels = stbi_load_from_memory(data, (int)size, &width, &height, &components, 4);
  if (pixels == NULL) {
    return NULL;
  }

  image_t* img = resample_to_image(pixels, width, height, target_width, target_height);
  stbi_image_free(pixels);
  return img;
}

image_t* image_load_file(const char* path, int target_width, int target_height) {
  if (path == NULL) {
    return NULL;
  }

  size_t size = 0;
  unsigned char* data = read_file(path, &size);
  if (data == NULL) {
    return NULL;
  }

  image_t* img = image_load_memory(data, size, target_width, target_height);
  free(data);
  return img;
}
