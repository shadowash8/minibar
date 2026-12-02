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

struct image_s;
typedef struct image_s image_t;

struct wl_buffer;
struct wl_shm;

/// @brief A pool of shared memory buffers for Wayland rendering.
typedef struct shm_pool_s shm_pool_t;

/// @brief A single shared memory buffer backed by a Wayland wl_buffer.
typedef struct {
  int width;             ///< Buffer width in pixels.
  int height;            ///< Buffer height in pixels.
  int stride;            ///< Number of bytes per row.
  unsigned long cookie;  ///< Caller-supplied identifier for this buffer slot.

  bool busy;      ///< Internal: true while the compositor holds the buffer.
  size_t size;    ///< Internal: size of the mapped memory region in bytes.
  void* mmapped;  ///< Internal: pointer to the mapped memory region.

  struct wl_buffer* wl_buf;  ///< Internal: the underlying Wayland buffer object.
  image_t* img;              ///< Image view over the buffer's pixel memory (the buffer format is
                             ///< ARGB8888, which is the pixel layout of image_t).

  shm_pool_t* pool;  ///< Internal: owning pool.
} shm_buffer_t;

/// @brief Create a shared memory pool sized for buffers of the given dimensions.
/// @param shm The Wayland SHM global.
/// @param width Buffer width in pixels.
/// @param height Buffer height in pixels.
/// @returns A pointer to the new pool, or NULL on failure.
shm_pool_t* shm_pool_create(struct wl_shm* shm, int width, int height);

/// @brief Destroy a shared memory pool and releases all associated resources.
/// @param self The pool to destroy.
void shm_pool_destroy(shm_pool_t* self);

/// @brief Acquire a free buffer from the pool.
///
/// Return a buffer whose cookie matches, or allocates a new slot if none is free.
///
/// @param self The pool to acquire from.
/// @param cookie A caller-supplied value stored in the returned buffer's cookie field.
/// @returns A pointer to a free buffer, or NULL if none is available.
shm_buffer_t* shm_pool_acquire(shm_pool_t* self, unsigned long cookie);

#endif  // MINIBAR_SHM_H_
