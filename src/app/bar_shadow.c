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

#include "bar_shadow.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <viewporter.h>
#include <wayland-client.h>
#include <wlr-layer-shell-unstable-v1.h>

#include <base/color.h>
#include <gfx/box_shadow.h>
#include <gfx/image.h>
#include <wayland/scale.h>
#include <wayland/shm.h>

#define LOG_MODULE "bar_shadow"
#define LOG_ENABLE_DBG 0
#include <base/log.h>

struct bar_shadow_s {
  struct wl_shm* shm;
  struct wl_surface* surf;
  struct zwlr_layer_surface_v1* layer;
  struct wp_viewport* viewport;
  box_shadow_t* shadow;
  shm_pool_t* shm_pool;
  int width;  // The configured width (0 until the first configure).

  // The current parameters (the size is 0 until the first update).
  enum bar_position_t position;
  int size;
  int scale_120;
  color_t color;
};

// Draw the shadow into a one pixel wide buffer, which the viewport stretches to the surface size.
static void bar_shadow_draw(bar_shadow_t* self) {
  if (self->width <= 0 || self->size <= 0) {
    return;
  }

  int height = wayland_scale_to_buffer(self->size, self->scale_120);
  if (height < 1) {
    height = 1;
  }
  if (self->shm_pool == NULL) {
    self->shm_pool = shm_pool_create(self->shm, 1, height);
    if (self->shm_pool == NULL) {
      LOG_WARN("failed to allocate the shadow buffer pool");
      return;
    }
  }
  shm_buffer_t* buf = shm_pool_acquire(self->shm_pool, (uintptr_t)self);
  if (buf == NULL) {
    return;
  }

  box_shadow_configure(self->shadow, height, 0, self->color);
  box_shadow_draw_edge(self->shadow, buf->img, self->position == BAR_POSITION_TOP);
  wp_viewport_set_destination(self->viewport, self->width, self->size);
  wl_surface_attach(self->surf, buf->wl_buf, 0, 0);
  wl_surface_damage_buffer(self->surf, 0, 0, 1, height);
  wl_surface_commit(self->surf);
}

static void bar_shadow_configure(void* data,
                                 struct zwlr_layer_surface_v1* surface,
                                 uint32_t serial,
                                 uint32_t w,
                                 uint32_t h) {
  (void)h;
  bar_shadow_t* self = data;
  zwlr_layer_surface_v1_ack_configure(surface, serial);
  self->width = (int)w;
  if (self->width > 0) {
    bar_shadow_draw(self);
  } else {
    wl_surface_commit(self->surf);
  }
}

static void bar_shadow_closed(void* data, struct zwlr_layer_surface_v1* surface) {
  (void)data;
  (void)surface;
}

static const struct zwlr_layer_surface_v1_listener bar_shadow_layer_listener = {
    .configure = &bar_shadow_configure,
    .closed = &bar_shadow_closed,
};

bar_shadow_t* bar_shadow_create(struct wl_compositor* compositor,
                                struct zwlr_layer_shell_v1* layer_shell,
                                struct wp_viewporter* viewporter,
                                struct wl_shm* shm,
                                struct wl_output* output) {
  if (compositor == NULL || layer_shell == NULL || viewporter == NULL || shm == NULL ||
      output == NULL) {
    return NULL;
  }

  bar_shadow_t* self = calloc(1, sizeof(*self));
  if (self == NULL) {
    return NULL;
  }
  self->shm = shm;
  self->shadow = box_shadow_create();
  if (self->shadow == NULL) {
    free(self);
    return NULL;
  }

  self->surf = wl_compositor_create_surface(compositor);
  self->viewport = wp_viewporter_get_viewport(viewporter, self->surf);

  // Take no pointer input.
  struct wl_region* region = wl_compositor_create_region(compositor);
  wl_surface_set_input_region(self->surf, region);
  wl_region_destroy(region);

  // The bottom layer is below all windows, but above the wallpaper (the background layer).
  self->layer = zwlr_layer_shell_v1_get_layer_surface(
      layer_shell, self->surf, output, ZWLR_LAYER_SHELL_V1_LAYER_BOTTOM, "minibar-shadow");

  // An exclusive zone of zero places the surface next to the exclusive zone of the bar.
  zwlr_layer_surface_v1_set_exclusive_zone(self->layer, 0);
  zwlr_layer_surface_v1_set_keyboard_interactivity(
      self->layer, ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_NONE);
  zwlr_layer_surface_v1_add_listener(self->layer, &bar_shadow_layer_listener, self);

  return self;
}

void bar_shadow_destroy(bar_shadow_t* self) {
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
  box_shadow_destroy(self->shadow);
  free(self);
}

void bar_shadow_update(bar_shadow_t* self,
                       enum bar_position_t position,
                       int size,
                       int scale_120,
                       color_t color) {
  if (self == NULL || size <= 0) {
    return;
  }
  scale_120 = wayland_scale_normalize(scale_120);

  const int old_height = wayland_scale_to_buffer(self->size, self->scale_120);
  const int new_height = wayland_scale_to_buffer(size, scale_120);
  const bool placement_changed = (self->size != size || self->position != position);
  const bool buffer_changed = (old_height != new_height);
  const bool changed = placement_changed || self->scale_120 != scale_120 || self->color != color;
  if (!changed) {
    return;
  }

  self->position = position;
  self->size = size;
  self->scale_120 = scale_120;
  self->color = color;
  if (buffer_changed) {
    // The pool holds buffers of one size.
    shm_pool_destroy(self->shm_pool);
    self->shm_pool = NULL;
  }

  if (placement_changed) {
    // Anchored to the same edges as the bar. The configure event that follows draws the shadow.
    const uint32_t edge = position == BAR_POSITION_BOTTOM ? ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM
                                                          : ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP;
    zwlr_layer_surface_v1_set_anchor(
        self->layer, edge | ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT | ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT);
    zwlr_layer_surface_v1_set_size(self->layer, 0, (uint32_t)size);
    wl_surface_commit(self->surf);
    return;
  }

  bar_shadow_draw(self);
}
