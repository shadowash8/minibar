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

#include <base/time_utils.h>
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
  struct wl_callback* frame_cb;
  uint32_t color;
  int width;
  int height;
  int input_skip_height;
  bool input_skip_bottom;

  // Fade animation: the opacity (0..1, relative to the color alpha) goes from level_from to
  // level_to during duration_ms, starting at start_ms.
  float level_from;
  float level_to;
  uint64_t start_ms;
  int duration_ms;
  cover_faded_callback_t faded_callback;  // Called when a fade-out is done (may be NULL).
  void* faded_context;
};

// Convert an RGBA8888 color to a premultiplied B8G8R8A8 pixel.
static void cover_set_pixel(uint8_t* pixel, uint32_t color) {
  const uint32_t a = color & 0xffU;
  pixel[0] = (uint8_t)((((color >> 8) & 0xffU) * a + 127U) / 255U);
  pixel[1] = (uint8_t)((((color >> 16) & 0xffU) * a + 127U) / 255U);
  pixel[2] = (uint8_t)((((color >> 24) & 0xffU) * a + 127U) / 255U);
  pixel[3] = (uint8_t)a;
}

// Get the animation progress (0..1).
static float cover_progress(const cover_t* self) {
  if (self->duration_ms <= 0) {
    return 1.0F;
  }
  const uint64_t elapsed = time_now_ms() - self->start_ms;
  return elapsed >= (uint64_t)self->duration_ms ? 1.0F : (float)elapsed / (float)self->duration_ms;
}

static float cover_level(const cover_t* self) {
  return self->level_from + ((self->level_to - self->level_from) * cover_progress(self));
}

// Fade from the current level to level_to. A partial fade takes a part of full_duration_ms.
static void cover_start_fade(cover_t* self, float level_to, int full_duration_ms) {
  self->level_from = cover_level(self);
  self->level_to = level_to;
  self->start_ms = time_now_ms();
  const float distance =
      level_to > self->level_from ? level_to - self->level_from : self->level_from - level_to;
  self->duration_ms = (int)((float)full_duration_ms * distance);
}

// Set the input region: everything except the skip area, or nothing.
static void cover_set_input_region(cover_t* self, bool receive_input) {
  if (receive_input && self->input_skip_height <= 0) {
    // NULL means that the entire surface receives input.
    wl_surface_set_input_region(self->surf, NULL);
    return;
  }
  struct wl_region* region = wl_compositor_create_region(self->compositor);
  if (receive_input) {
    wl_region_add(region, 0, 0, self->width, self->height);
    const int32_t skip_y = self->input_skip_bottom ? self->height - self->input_skip_height : 0;
    wl_region_subtract(region, 0, skip_y, self->width, self->input_skip_height);
  }
  wl_surface_set_input_region(self->surf, region);
  wl_region_destroy(region);
}

static void cover_draw(cover_t* self);

static void cover_frame_callback(void* data, struct wl_callback* cb, uint32_t time) {
  (void)time;
  cover_t* self = (cover_t*)data;
  wl_callback_destroy(cb);
  self->frame_cb = NULL;
  cover_draw(self);
}

static const struct wl_callback_listener cover_frame_listener = {
    .done = &cover_frame_callback,
};

// Draw the current fade level, and request another frame while the animation is running. Calls
// the faded callback when a fade-out is done (after which the cover may have been destroyed).
static void cover_draw(cover_t* self) {
  if (self->frame_cb != NULL) {
    // The next frame callback draws the latest level.
    return;
  }

  const bool done = cover_progress(self) >= 1.0F;
  const float alpha = (float)(self->color & 0xffU) * cover_level(self);
  shm_buffer_t* buf = shm_pool_acquire(self->shm_pool, (uintptr_t)self);
  if (buf != NULL) {
    cover_set_pixel(buf->img->pixels, (self->color & ~0xffU) | (uint32_t)(alpha + 0.5F));
    wl_surface_attach(self->surf, buf->wl_buf, 0, 0);
    wl_surface_damage_buffer(self->surf, 0, 0, 1, 1);
  }
  if (!done || buf == NULL) {
    self->frame_cb = wl_surface_frame(self->surf);
    wl_callback_add_listener(self->frame_cb, &cover_frame_listener, self);
  }
  wl_surface_commit(self->surf);

  if (done && buf != NULL && self->level_to <= 0.0F && self->faded_callback != NULL) {
    cover_faded_callback_t callback = self->faded_callback;
    self->faded_callback = NULL;
    callback(self->faded_context, self);
  }
}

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
  self->width = (int)w;
  self->height = (int)h;

  // Let pointer input through to the area at the top or bottom of the surface (e.g. the bar), and
  // let all input through while fading out.
  cover_set_input_region(self, self->level_to > 0.0F);

  // Stretch the single pixel buffer to cover the entire surface.
  wp_viewport_set_destination(self->viewport, (int32_t)w, (int32_t)h);
  cover_draw(self);
}

static void cover_layer_surface_closed(void* data, struct zwlr_layer_surface_v1* surface) {
  (void)data;
  (void)surface;
}

static const struct zwlr_layer_surface_v1_listener cover_layer_surface_listener = {
    .configure = &cover_layer_surface_configure,
    .closed = &cover_layer_surface_closed,
};

cover_t* cover_create(struct wl_compositor* compositor,
                      struct zwlr_layer_shell_v1* layer_shell,
                      struct wp_viewporter* viewporter,
                      struct wl_shm* shm,
                      struct wl_output* output,
                      uint32_t color,
                      int fade_in_ms,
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
  if (self->shm_pool == NULL) {
    LOG_WARN("failed to allocate the cover buffer pool");
    cover_destroy(self);
    return NULL;
  }
  self->color = color;
  cover_start_fade(self, 1.0F, fade_in_ms);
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

  if (self->frame_cb != NULL) {
    wl_callback_destroy(self->frame_cb);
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

void cover_fade_in(cover_t* self, int duration_ms) {
  if (self == NULL) {
    return;
  }
  cover_start_fade(self, 1.0F, duration_ms);
  self->faded_callback = NULL;
  if (self->width > 0) {
    cover_set_input_region(self, true);
    cover_draw(self);
  }
}

void cover_fade_out(cover_t* self,
                    int duration_ms,
                    cover_faded_callback_t callback,
                    void* context) {
  if (self == NULL) {
    return;
  }
  cover_start_fade(self, 0.0F, duration_ms);
  self->faded_callback = callback;
  self->faded_context = context;
  if (self->width > 0) {
    cover_set_input_region(self, false);
    cover_draw(self);
  } else if (callback != NULL) {
    // Nothing has been shown yet.
    self->faded_callback = NULL;
    callback(context, self);
  }
}
