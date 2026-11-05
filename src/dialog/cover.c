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

#include <dialog/cover.h>

#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <viewporter.h>
#include <wayland-client.h>
#include <wlr-layer-shell-unstable-v1.h>

#include <gfx/image.h>
#include <wayland/shm.h>

#define LOG_MODULE "cover"
#define LOG_ENABLE_DBG 0
#include <base/log.h>

struct cover_s {
  struct wl_compositor* compositor;
  struct wl_surface* surf;
  struct zwlr_layer_surface_v1* layer;
  struct wp_viewport* viewport;
  shm_pool_t* shm_pool;
  shm_buffer_t* buf;
  int input_skip_height;
  bool input_skip_bottom;
};

static void cover_layer_surface_configure(void* data,
                                          struct zwlr_layer_surface_v1* surface,
                                          uint32_t serial,
                                          uint32_t w,
                                          uint32_t h) {
  cover_t* self = (cover_t*)data;
  zwlr_layer_surface_v1_ack_configure(surface, serial);
  if (w == 0 || h == 0) {
    return;
  }

  // Let pointer input through to the area at the top or bottom of the surface (e.g. the bar).
  if (self->input_skip_height > 0) {
    struct wl_region* region = wl_compositor_create_region(self->compositor);
    wl_region_add(region, 0, 0, (int32_t)w, (int32_t)h);
    const int32_t skip_y = self->input_skip_bottom ? (int32_t)h - self->input_skip_height : 0;
    wl_region_subtract(region, 0, skip_y, (int32_t)w, self->input_skip_height);
    wl_surface_set_input_region(self->surf, region);
    wl_region_destroy(region);
  }

  // Stretch the single pixel buffer to cover the entire surface.
  wp_viewport_set_destination(self->viewport, (int32_t)w, (int32_t)h);
  wl_surface_attach(self->surf, self->buf->wl_buf, 0, 0);
  wl_surface_damage_buffer(self->surf, 0, 0, 1, 1);
  wl_surface_commit(self->surf);
}

static void cover_layer_surface_closed(void* data, struct zwlr_layer_surface_v1* surface) {
  (void)data;
  (void)surface;
}

static const struct zwlr_layer_surface_v1_listener cover_layer_surface_listener = {
    .configure = &cover_layer_surface_configure,
    .closed = &cover_layer_surface_closed,
};

// Convert an RGBA8888 color to a premultiplied B8G8R8A8 pixel.
static void cover_set_pixel(uint8_t* pixel, uint32_t color) {
  const uint32_t a = color & 0xffU;
  pixel[0] = (uint8_t)((((color >> 8) & 0xffU) * a + 127U) / 255U);
  pixel[1] = (uint8_t)((((color >> 16) & 0xffU) * a + 127U) / 255U);
  pixel[2] = (uint8_t)((((color >> 24) & 0xffU) * a + 127U) / 255U);
  pixel[3] = (uint8_t)a;
}

cover_t* cover_create(struct wl_compositor* compositor,
                      struct zwlr_layer_shell_v1* layer_shell,
                      struct wp_viewporter* viewporter,
                      struct wl_shm* shm,
                      struct wl_output* output,
                      uint32_t color,
                      int input_skip_height,
                      bool input_skip_bottom) {
  if (compositor == NULL || layer_shell == NULL || viewporter == NULL || shm == NULL ||
      output == NULL) {
    return NULL;
  }

  cover_t* self = calloc(1, sizeof(*self));
  if (self == NULL) {
    return NULL;
  }

  self->shm_pool = shm_pool_create(shm, 1, 1);
  self->buf = shm_pool_acquire(self->shm_pool, (uintptr_t)self);
  if (self->buf == NULL) {
    LOG_WARN("failed to allocate the cover buffer");
    cover_destroy(self);
    return NULL;
  }
  cover_set_pixel(self->buf->img->pixels, color);
  self->compositor = compositor;
  self->input_skip_height = input_skip_height;
  self->input_skip_bottom = input_skip_bottom;

  self->surf = wl_compositor_create_surface(compositor);
  self->viewport = wp_viewporter_get_viewport(viewporter, self->surf);
  self->layer = zwlr_layer_shell_v1_get_layer_surface(
      layer_shell, self->surf, output, ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY, "minibar-cover");

  // Cover the entire output, including the exclusive zones of panels.
  zwlr_layer_surface_v1_set_anchor(
      self->layer,
      ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP | ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM |
          ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT | ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT);
  zwlr_layer_surface_v1_set_size(self->layer, 0, 0);
  zwlr_layer_surface_v1_set_exclusive_zone(self->layer, -1);
  zwlr_layer_surface_v1_set_keyboard_interactivity(
      self->layer, ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_NONE);

  zwlr_layer_surface_v1_add_listener(self->layer, &cover_layer_surface_listener, self);
  wl_surface_commit(self->surf);

  return self;
}

void cover_destroy(cover_t* self) {
  if (self == NULL) {
    return;
  }

  if (self->layer != NULL) {
    zwlr_layer_surface_v1_destroy(self->layer);
  }
  if (self->viewport != NULL) {
    wp_viewport_destroy(self->viewport);
  }
  if (self->surf != NULL) {
    wl_surface_destroy(self->surf);
  }
  shm_pool_destroy(self->shm_pool);
  free(self);
}

struct wl_surface* cover_get_surface(const cover_t* self) {
  return self != NULL ? self->surf : NULL;
}
