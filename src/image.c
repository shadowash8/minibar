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

#include "image.h"

#include <stdlib.h>

#define LOG_MODULE "image"
#define LOG_ENABLE_DBG 0
#include "log.h"

#define RGBA_BYTES_PER_PIXEL 4

image_t* image_create_no_pixels(int width, int height, int byte_stride) {
  if (width < 1 || height < 1) {
    LOG_ERR("bad image dimensions (%d x %d)", width, height);
    return NULL;
  }

  if (byte_stride < 1) {
    byte_stride = width * RGBA_BYTES_PER_PIXEL;
  }

  // Create the image object.
  image_t* img = malloc(sizeof(image_t));
  if (img == NULL) {
    return NULL;
  }
  *img = (image_t){
      .width = width,
      .height = height,
      .byte_stride = byte_stride,
      .pixels_are_owned = false,
  };

  return img;
}

image_t* image_create(int width, int height, void* mem, int byte_stride) {
  image_t* img = image_create_no_pixels(width, height, byte_stride);
  if (img == NULL) {
    return NULL;
  }

  if (mem != NULL) {
    img->pixels = (uint8_t*)mem;
  } else {
    size_t num_pixel_bytes = ((size_t)img->height) * ((size_t)img->byte_stride);
    img->pixels = (uint8_t*)malloc(num_pixel_bytes);
    if (img->pixels == NULL) {
      free(img);
      return NULL;
    }
    img->pixels_are_owned = true;
  }

  return img;
}

void image_destroy(image_t* img) {
  if (img == NULL) {
    return;
  }
  if (img->pixels_are_owned) {
    free(img->pixels);
  }
  free(img);
}
