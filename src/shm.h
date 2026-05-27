//-------------------------------------------------------------------------------------------------
// Copyright (c) 2020-2025 Daniel Eklöf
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

#ifndef MINIBAR_SHM_H_
#define MINIBAR_SHM_H_

#include <stdbool.h>
#include <stddef.h>

#include <wayland-client.h>

#include "image.h"

typedef struct shm_pool_s shm_pool_t;

typedef struct {
  int width;
  int height;
  int stride;
  unsigned long cookie;

  bool busy;
  size_t size;
  void* mmapped;

  struct wl_buffer* wl_buf;
  image_t* img;

  shm_pool_t* pool;
} shm_buffer_t;

shm_pool_t* shm_pool_create(struct wl_shm* shm, int width, int height);
void shm_pool_destroy(shm_pool_t* pool);
shm_buffer_t* shm_pool_acquire(shm_pool_t* pool, unsigned long cookie);

#endif  // MINIBAR_SHM_H_
