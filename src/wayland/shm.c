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

#include <wayland/shm.h>

#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/memfd.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <sys/types.h>
#include <tllist.h>
#include <unistd.h>
#include <wayland-client.h>

#include <gfx/image.h>

#define LOG_MODULE "shm"
#include <base/log.h>

#if !defined(MAP_UNINITIALIZED)
#define MAP_UNINITIALIZED 0
#endif

#if !defined(MFD_NOEXEC_SEAL)
#define MFD_NOEXEC_SEAL 0
#endif

// Number of buffers in a pool. Two buffers are enough for double buffering; a third only helps
// when the compositor holds both of the first two, at the cost of another full-size buffer.
#define MAX_BUFFERS 2

struct shm_pool_s {
  struct wl_shm* shm;
  int width;
  int height;
  int max_buffers;
  tll(shm_buffer_t*) buffers;
};

//-------------------------------------------------------------------------------------------------
// Helpers.
//-------------------------------------------------------------------------------------------------

static int stride_for_width(int width) {
  static const int BITS_PER_PIXEL = 32;
  return (((BITS_PER_PIXEL * width + 7) / 8 + 4 - 1) & -4);
}

static void buffer_destroy(shm_buffer_t* buf) {
  image_destroy(buf->img);
  wl_buffer_destroy(buf->wl_buf);
  munmap(buf->mmapped, buf->size);
  free(buf);
}

static void buffer_release(void* data, struct wl_buffer* wl_buffer) {
  shm_buffer_t* buffer = data;
  (void)wl_buffer;

  if (buffer->pool != NULL) {
    buffer->busy = false;
  } else {
    buffer_destroy(buffer);
  }
}

static const struct wl_buffer_listener buffer_listener = {
    .release = &buffer_release,
};

static shm_buffer_t* shm_get_buffer(struct wl_shm* shm,
                                    int width,
                                    int height,
                                    unsigned long cookie) {
  // 1. open a memory backed "file" with memfd_create()
  // 2. mmap() the memory file, to be used by the image
  // 3. create a wayland shm buffer for the same memory file
  //
  // The image and the wayland buffer are now sharing memory.

  int pool_fd = -1;
  void* mmapped = NULL;
  size_t size = 0;

  struct wl_shm_pool* pool = NULL;
  struct wl_buffer* buf = NULL;
  image_t* pix = NULL;

  // Backing memory for SHM.

  // Older kernels reject MFD_NOEXEC_SEAL with EINVAL. Try first *with* it, and if that fails, try
  // again *without* it.
  errno = 0;
  pool_fd = memfd_create("minibar-wayland-shm-buffer-pool",
                         MFD_CLOEXEC | MFD_ALLOW_SEALING | MFD_NOEXEC_SEAL);

  if (pool_fd < 0 && errno == EINVAL) {
    pool_fd = memfd_create("minibar-wayland-shm-buffer-pool", MFD_CLOEXEC | MFD_ALLOW_SEALING);
  }

  if (pool_fd < 0) {
    LOG_ERRNO("failed to create SHM backing memory file");
    goto err;
  }

  // Total size.
  const uint32_t stride = (uint32_t)stride_for_width(width);
  size = (size_t)stride * (size_t)height;
  if (ftruncate(pool_fd, (off_t)size) == -1) {
    LOG_ERRNO("failed to truncate SHM pool");
    goto err;
  }

  mmapped = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, pool_fd, 0);
  if (mmapped == MAP_FAILED) {
    LOG_ERR("failed to mmap SHM backing memory file");
    goto err;
  }

  // Seal file - we no longer allow any kind of resizing.
  // TODO: wayland mmaps(PROT_WRITE), for some unknown reason, hence we cannot use
  // F_SEAL_FUTURE_WRITE
  if (fcntl(pool_fd,
            F_ADD_SEALS,
            F_SEAL_GROW | F_SEAL_SHRINK | /*F_SEAL_FUTURE_WRITE |*/ F_SEAL_SEAL) < 0) {
    LOG_ERRNO("failed to seal SHM backing memory file");
    // This is not a fatal error.
  }

  pool = wl_shm_create_pool(shm, pool_fd, (int32_t)size);
  if (pool == NULL) {
    LOG_ERR("failed to create SHM pool");
    goto err;
  }

  buf = wl_shm_pool_create_buffer(pool, 0, width, height, (int32_t)stride, WL_SHM_FORMAT_ARGB8888);
  if (buf == NULL) {
    LOG_ERR("failed to create SHM buffer");
    goto err;
  }

  // We use the entire pool for our single buffer
  wl_shm_pool_destroy(pool);
  pool = NULL;
  close(pool_fd);
  pool_fd = -1;

  pix = image_create(width, height, mmapped, (int)stride);
  if (pix == NULL) {
    LOG_ERR("failed to create image");
    goto err;
  }

  shm_buffer_t* self = (shm_buffer_t*)malloc(sizeof(shm_buffer_t));
  *self = (shm_buffer_t){
      .width = width,
      .height = height,
      .stride = (int)stride,
      .cookie = cookie,
      .busy = true,
      .size = size,
      .mmapped = mmapped,
      .wl_buf = buf,
      .img = pix,
  };

  wl_buffer_add_listener(self->wl_buf, &buffer_listener, self);
  return self;

err:
  if (pix != NULL) {
    image_destroy(pix);
  }
  if (buf != NULL) {
    wl_buffer_destroy(buf);
  }
  if (pool != NULL) {
    wl_shm_pool_destroy(pool);
  }
  if (pool_fd >= 0) {
    close(pool_fd);
  }
  if (mmapped != NULL) {
    munmap(mmapped, size);
  }

  return NULL;
}

//-------------------------------------------------------------------------------------------------
// Public API.
//-------------------------------------------------------------------------------------------------

shm_pool_t* shm_pool_create(struct wl_shm* shm, int width, int height) {
  shm_pool_t* self = (shm_pool_t*)malloc(sizeof(shm_pool_t));
  if (self == NULL) {
    return NULL;
  }

  *self = (shm_pool_t){
      .shm = shm,
      .width = width,
      .height = height,
      .max_buffers = MAX_BUFFERS,
      .buffers = tll_init(),
  };

  // Pre-allocate one buffer so the common case avoids an allocation.
  shm_buffer_t* buf = shm_get_buffer(shm, width, height, 0);
  if (buf != NULL) {
    buf->pool = self;
    buf->busy = false;
    tll_push_back(self->buffers, buf);
  }

  return self;
}

void shm_pool_destroy(shm_pool_t* self) {
  if (self == NULL) {
    return;
  }

  tll_foreach(self->buffers, it) {
    buffer_destroy(it->item);
  }
  tll_free(self->buffers);
  free(self);
}

shm_buffer_t* shm_pool_acquire(shm_pool_t* self, unsigned long cookie) {
  // Try to find a non-busy buffer.
  tll_foreach(self->buffers, it) {
    if (!it->item->busy) {
      shm_buffer_t* buf = it->item;
      buf->cookie = cookie;
      buf->busy = true;
      return buf;
    }
  }

  // All buffers busy — create a new one if under the limit.
  if (tll_length(self->buffers) < (size_t)self->max_buffers) {
    shm_buffer_t* buf = shm_get_buffer(self->shm, self->width, self->height, cookie);
    if (buf != NULL) {
      buf->pool = self;
      tll_push_back(self->buffers, buf);
      return buf;
    }
  }

  return NULL;
}
