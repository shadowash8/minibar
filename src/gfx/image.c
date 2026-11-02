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

#include <gfx/image.h>

#include <stdint.h>
#include <stdlib.h>

#define LOG_MODULE "image"
#define LOG_ENABLE_DBG 0
#include <base/log.h>

#define RGBA_BYTES_PER_PIXEL 4

//-------------------------------------------------------------------------------------------------
// Public API.
//-------------------------------------------------------------------------------------------------

image_t* image_create(int width, int height, void* mem, int byte_stride) {
  if (width < 1 || height < 1) {
    LOG_ERR("bad image dimensions (%d x %d)", width, height);
    return NULL;
  }

  if (byte_stride < 1) {
    byte_stride = width * RGBA_BYTES_PER_PIXEL;
  }

  // Create the image object.
  image_t* self = malloc(sizeof(image_t));
  if (self == NULL) {
    return NULL;
  }
  *self = (image_t){
      .width = width,
      .height = height,
      .byte_stride = byte_stride,
      .pixels_are_owned = false,
  };

  // Use externally or internally allocated memory?
  if (mem != NULL) {
    self->pixels = (uint8_t*)mem;
  } else {
    size_t num_pixel_bytes = ((size_t)self->height) * ((size_t)self->byte_stride);
    self->pixels = (uint8_t*)malloc(num_pixel_bytes);
    if (self->pixels == NULL) {
      free(self);
      return NULL;
    }
    self->pixels_are_owned = true;
  }

  return self;
}

void image_destroy(image_t* self) {
  if (self == NULL) {
    return;
  }
  if (self->pixels_are_owned) {
    free(self->pixels);
  }
  free(self);
}
