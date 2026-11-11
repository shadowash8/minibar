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

#include <gfx/image_loader.h>

#include <errno.h>
#include <fcntl.h>
#include <stb_image.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#ifdef HAS_SVG
#include <nanosvg.h>
#include <nanosvgrast.h>
#endif

#if defined(__SSE2__)
#include <emmintrin.h>
#elif defined(__ARM_NEON)
#include <arm_neon.h>
#endif

#include <gfx/image.h>
#include <gfx/image_resample.h>

#define LOG_MODULE "image_loader"
#define LOG_ENABLE_DBG 0
#include <base/log.h>

// Do not decode arbitrarily large files. Desktop icons are small; anything above these limits is
// either malformed or not a desktop icon.
#define MAX_FILE_BYTES ((uintmax_t)4U * 1024U * 1024U)
#define MAX_SOURCE_DIMENSION 1024
#define MAX_SOURCE_PIXELS ((int64_t)1024 * 1024)
#define MAX_TARGET_DIMENSION 4096

// SVG lengths are converted to pixels with the CSS reference resolution.
#define SVG_DPI 96.0F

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

// Rounded multiplication followed by division by 255.
static inline uint8_t mul255_round(uint32_t x, uint32_t a) {
  return (uint8_t)((x * a + 127U) / 255U);
}

static inline void convert_pixel_rgba_to_premul_bgra(uint8_t* pixel) {
  const uint8_t r = pixel[0];
  const uint8_t g = pixel[1];
  const uint8_t b = pixel[2];
  const uint8_t a = pixel[3];
  pixel[0] = mul255_round(b, a);
  pixel[1] = mul255_round(g, a);
  pixel[2] = mul255_round(r, a);
  pixel[3] = a;
}

#if defined(__SSE2__)
// Premultiply two BGRA pixels packed as 16-bit lanes. The alpha lane uses 255 as the multiplier so
// that the original alpha value is preserved.
static inline __m128i premul_rgba16_sse2(__m128i rgba) {
  __m128i alpha = _mm_shufflelo_epi16(rgba, _MM_SHUFFLE(3, 3, 3, 3));
  alpha = _mm_shufflehi_epi16(alpha, _MM_SHUFFLE(3, 3, 3, 3));
  alpha = _mm_insert_epi16(alpha, 255, 3);
  alpha = _mm_insert_epi16(alpha, 255, 7);

  const __m128i product = _mm_add_epi16(_mm_mullo_epi16(rgba, alpha), _mm_set1_epi16(127));
  return _mm_srli_epi16(_mm_mulhi_epu16(product, _mm_set1_epi16((short)0x8081)), 7);
}

static void convert_rgba_to_premul_bgra_sse2(uint8_t* pixels,
                                             int width,
                                             int height,
                                             int byte_stride) {
  const __m128i ga_mask = _mm_set1_epi32((int)0xFF00FF00U);
  const __m128i rb_mask = _mm_set1_epi32(0x00FF00FF);
  const __m128i zero = _mm_setzero_si128();

  for (int y = 0; y < height; ++y) {
    uint8_t* pixel = pixels + ((ptrdiff_t)y * byte_stride);
    int x = 0;

    for (; x <= width - 4; x += 4) {
      const __m128i src = _mm_loadu_si128((const __m128i*)pixel);
      const __m128i rb = _mm_and_si128(src, rb_mask);
      const __m128i swapped_rb = _mm_or_si128(_mm_slli_epi32(rb, 16), _mm_srli_epi32(rb, 16));
      const __m128i bgra = _mm_or_si128(_mm_and_si128(src, ga_mask), swapped_rb);

      const __m128i lo = premul_rgba16_sse2(_mm_unpacklo_epi8(bgra, zero));
      const __m128i hi = premul_rgba16_sse2(_mm_unpackhi_epi8(bgra, zero));

      _mm_storeu_si128((__m128i*)pixel, _mm_packus_epi16(lo, hi));
      pixel += 16;
    }

    for (; x < width; ++x) {
      convert_pixel_rgba_to_premul_bgra(pixel);
      pixel += 4;
    }
  }
}
#elif defined(__ARM_NEON)
// Premultiply two BGRA pixels packed as 16-bit lanes. The alpha lane uses 255 as the multiplier so
// that the original alpha value is preserved.
static inline uint16x8_t premul_rgba16_neon(uint16x8_t rgba) {
  uint16x4_t alpha_lo = vdup_lane_u16(vget_low_u16(rgba), 3);
  uint16x4_t alpha_hi = vdup_lane_u16(vget_high_u16(rgba), 3);
  alpha_lo = vset_lane_u16(255, alpha_lo, 3);
  alpha_hi = vset_lane_u16(255, alpha_hi, 3);

  const uint16x8_t alpha = vcombine_u16(alpha_lo, alpha_hi);
  const uint16x8_t product = vaddq_u16(vmulq_u16(rgba, alpha), vdupq_n_u16(127));

  const uint32x4_t lo = vmulq_n_u32(vmovl_u16(vget_low_u16(product)), 0x8081U);
  const uint32x4_t hi = vmulq_n_u32(vmovl_u16(vget_high_u16(product)), 0x8081U);
  return vcombine_u16(vmovn_u32(vshrq_n_u32(lo, 23)), vmovn_u32(vshrq_n_u32(hi, 23)));
}

static void convert_rgba_to_premul_bgra_neon(uint8_t* pixels,
                                             int width,
                                             int height,
                                             int byte_stride) {
  const uint32x4_t ga_mask = vdupq_n_u32(0xFF00FF00U);
  const uint32x4_t rb_mask = vdupq_n_u32(0x00FF00FFU);

  for (int y = 0; y < height; ++y) {
    uint8_t* pixel = pixels + (ptrdiff_t)y * byte_stride;
    int x = 0;

    for (; x <= width - 4; x += 4) {
      const uint32x4_t src = vreinterpretq_u32_u8(vld1q_u8(pixel));
      const uint32x4_t rb = vandq_u32(src, rb_mask);
      const uint32x4_t swapped_rb = vorrq_u32(vshlq_n_u32(rb, 16), vshrq_n_u32(rb, 16));
      const uint8x16_t bgra = vreinterpretq_u8_u32(vorrq_u32(vandq_u32(src, ga_mask), swapped_rb));

      const uint16x8_t lo = premul_rgba16_neon(vmovl_u8(vget_low_u8(bgra)));
      const uint16x8_t hi = premul_rgba16_neon(vmovl_u8(vget_high_u8(bgra)));

      vst1q_u8(pixel, vcombine_u8(vmovn_u16(lo), vmovn_u16(hi)));
      pixel += 16;
    }

    for (; x < width; ++x) {
      convert_pixel_rgba_to_premul_bgra(pixel);
      pixel += 4;
    }
  }
}
#endif

// Convert tightly packed RGBA pixels to premultiplied BGRA in place.
static void convert_rgba_to_premul_bgra(uint8_t* pixels, int width, int height, int byte_stride) {
#if defined(__SSE2__)
  convert_rgba_to_premul_bgra_sse2(pixels, width, height, byte_stride);
#elif defined(__ARM_NEON)
  convert_rgba_to_premul_bgra_neon(pixels, width, height, byte_stride);
#else
  for (int y = 0; y < height; ++y) {
    uint8_t* pixel = pixels + (ptrdiff_t)y * byte_stride;
    for (int x = 0; x < width; ++x) {
      convert_pixel_rgba_to_premul_bgra(pixel);
      pixel += 4;
    }
  }
#endif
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

static image_t* load_png(const unsigned char* data,
                         size_t size,
                         int target_width,
                         int target_height) {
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

  // Convert from stb_image's RGBA to premultiplied BGRA.
  convert_rgba_to_premul_bgra(pixels, width, height, width * 4);

  // Wrap the loaded pixels in an image_t object.
  image_t* original_img = image_create(width, height, pixels, width * 4);
  if (original_img == NULL) {
    stbi_image_free(pixels);
    return NULL;
  }

  // Resample the image.
  image_t* img = image_resample(original_img, target_width, target_height);

  // Free resources.
  image_destroy(original_img);
  stbi_image_free(pixels);

  return img;
}

#ifdef HAS_SVG
static bool is_svg(const unsigned char* data, size_t size) {
  // The root element may be preceded by an XML declaration, a doctype and comments.
  return memmem(data, size, "<svg", 4) != NULL;
}

static image_t* load_svg(const unsigned char* data,
                         size_t size,
                         int target_width,
                         int target_height) {
  // The parser needs a NUL terminated string, which it modifies.
  char* text = (char*)malloc(size + 1);
  if (text == NULL) {
    return NULL;
  }
  memcpy(text, data, size);
  text[size] = 0;

  NSVGimage* svg = nsvgParse(text, "px", SVG_DPI);
  free(text);
  if (svg == NULL) {
    return NULL;
  }

  image_t* img = NULL;
  NSVGrasterizer* rasterizer = NULL;
  if (svg->width > 0.0F && svg->height > 0.0F) {
    rasterizer = nsvgCreateRasterizer();
  }
  if (rasterizer != NULL) {
    img = image_create(target_width, target_height, NULL, target_width * 4);
  }
  if (img != NULL) {
    // Render at the target size, centered in the target box.
    const float scale_x = (float)target_width / svg->width;
    const float scale_y = (float)target_height / svg->height;
    const float scale = scale_x < scale_y ? scale_x : scale_y;
    const float offset_x = ((float)target_width - svg->width * scale) * 0.5F;
    const float offset_y = ((float)target_height - svg->height * scale) * 0.5F;
    nsvgRasterize(rasterizer,
                  svg,
                  offset_x,
                  offset_y,
                  scale,
                  img->pixels,
                  img->width,
                  img->height,
                  img->byte_stride);

    // Convert from nanosvg's RGBA to premultiplied BGRA.
    convert_rgba_to_premul_bgra(img->pixels, img->width, img->height, img->byte_stride);
  }

  nsvgDeleteRasterizer(rasterizer);
  nsvgDelete(svg);
  return img;
}
#endif  // HAS_SVG

static image_t* load_memory(const unsigned char* data,
                            size_t size,
                            int target_width,
                            int target_height) {
  if (data == NULL || size == 0 || size > MAX_FILE_BYTES || target_width < 1 || target_height < 1 ||
      target_width > MAX_TARGET_DIMENSION || target_height > MAX_TARGET_DIMENSION) {
    return NULL;
  }

  if (is_png(data, size)) {
    return load_png(data, size, target_width, target_height);
  }

#ifdef HAS_SVG
  if (is_svg(data, size)) {
    return load_svg(data, size, target_width, target_height);
  }
#endif

  return NULL;
}

//-------------------------------------------------------------------------------------------------
// Public API.
//-------------------------------------------------------------------------------------------------

image_t* image_load_file(const char* path, int target_width, int target_height) {
  if (path == NULL) {
    return NULL;
  }

  size_t size = 0;
  unsigned char* data = read_file(path, &size);
  if (data == NULL) {
    return NULL;
  }

  image_t* img = load_memory(data, size, target_width, target_height);
  free(data);
  return img;
}
