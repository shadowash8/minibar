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
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include <stb_image.h>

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

// Convert tightly packed RGBA pixels to premultiplied BGRA in place.
static void convert_rgba_to_premul_bgra(uint8_t* pixels, int width, int height, int byte_stride) {
  for (int y = 0; y < height; ++y) {
    uint8_t* row = pixels + (ptrdiff_t)y * byte_stride;
    for (int x = 0; x < width; ++x) {
      uint8_t* pixel = row + (ptrdiff_t)x * 4;
      const uint8_t r = pixel[0];
      const uint8_t g = pixel[1];
      const uint8_t b = pixel[2];
      const uint8_t a = pixel[3];
      pixel[0] = mul255_round(b, a);
      pixel[1] = mul255_round(g, a);
      pixel[2] = mul255_round(r, a);
      pixel[3] = a;
    }
  }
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

//-------------------------------------------------------------------------------------------------
// Public API.
//-------------------------------------------------------------------------------------------------

image_t* image_load_memory(const unsigned char* data,
                           size_t size,
                           int target_width,
                           int target_height) {
  if (data == NULL || size == 0 || size > MAX_FILE_BYTES || target_width < 1 || target_height < 1 ||
      target_width > MAX_TARGET_DIMENSION || target_height > MAX_TARGET_DIMENSION) {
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
