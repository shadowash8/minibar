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

#include <gfx/mask.h>

#include <stdint.h>
#include <stdlib.h>

mask_t* mask_create(int width, int height) {
  if (width < 1 || height < 1) {
    return NULL;
  }

  // We allocate both the struct and the pixels in one contigous chunk.
  size_t total_bytes = sizeof(mask_t) + (((size_t)width) * ((size_t)height));
  mask_t* self = (mask_t*)malloc(total_bytes);
  if (self == NULL) {
    return NULL;
  }

  *self = (mask_t){
      .width = width,
      .height = height,
      .pixels = ((uint8_t*)self) + sizeof(mask_t),
  };

  return self;
}

void mask_destroy(mask_t* self) {
  // This frees both the struct and the pixel buffer.
  free(self);
}
