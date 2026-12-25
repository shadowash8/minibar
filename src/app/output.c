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

#include <app/output.h>

#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include <alpha-modifier-v1.h>
#include <fractional-scale-v1.h>
#include <tllist.h>
#include <viewporter.h>
#include <wayland-client.h>
#include <wlr-layer-shell-unstable-v1.h>
#include <wlr-output-management-unstable-v1.h>

#include <bar/bar.h>
#include <config/config.h>
#include <dialog/cover.h>
#include <wayland/scale.h>
#include <wayland/shm.h>

#include "bar_shadow.h"

#define LOG_MODULE "output"
#define LOG_ENABLE_DBG 0
#include <base/log.h>

// Configuration.
#define COVER_FADE_IN_MS 100  // Duration of the fade-in of the dim cover behind popups.
#define COVER_FADE_OUT_MS 60  // Duration of the fade-out of the dim cover.

typedef struct {
  struct zwlr_output_head_v1* head;
  char* name;
  int scale_120;
} wlr_head_t;

struct output_s {
  output_manager_t* manager;

  struct wl_output* wl_output;
  uint32_t wl_name;

  char* make;
  char* model;

  int wl_scale;
  int head_scale_120;
  int fractional_scale_120;
  int scale_120;
  int width;
  int height;

  int render_width;
  int render_height;

  struct wl_surface* surf;
  struct wp_viewport* viewport;
  struct wp_fractional_scale_v1* fractional_scale;
  struct zwlr_layer_surface_v1* layer;
  enum bar_position_t position;  // The edge that the layer surface is anchored to.
  bool configured;

  struct wl_callback* frame_callback;

  char* wlr_name;                    // from wl_output.name (v4)
  struct zwlr_output_head_v1* head;  // linked zwlr_output_head_v1
  bool is_primary;                   // primary display flag

  bar_t* bar;
  bar_shadow_t* shadow;  // The shadow that the bar casts on the desktop (NULL if disabled).
  cover_t* cover;
  cover_t* fading_cover;  // A dim cover that is fading out (destroyed when done).
  shm_pool_t* shm_pool;
  int pool_width;
  int pool_height;
};

struct output_manager_s {
  const config_t* cfg;
  struct notify_store_s* notifications;

  struct wl_compositor* compositor;
  struct zwlr_layer_shell_v1* layer_shell;
  struct wl_shm* shm;
  struct wp_viewporter* viewporter;
  struct wp_fractional_scale_manager_v1* fractional_scale_mgr;
  struct wp_alpha_modifier_v1* alpha_modifier;
  struct zwlr_output_manager_v1* manager;

  tll(output_t) outputs;
  tll(wlr_head_t) heads;
  output_t* focused_output;
  enum bar_cover_t cover;  // The kind of cover shown on all outputs.
};

static output_t* get_primary_output(output_manager_t* self) {
  tll_foreach(self->outputs, it) {
    if (it->item.is_primary) {
      return &it->item;
    }
  }
  return (tll_length(self->outputs) > 0) ? &tll_front(self->outputs) : NULL;
}

static bool is_primary_output(output_manager_t* self, const output_t* output) {
  return (output != NULL) && (output == get_primary_output(self));
}

// Returns true if the surface was redrawn and committed.
static bool render(output_t* output);

static void frame_callback(void* data, struct wl_callback* cb, uint32_t time) {
  (void)time;

  output_t* output = (output_t*)data;

  // The latest frame has been shown. The next tick (see output_manager_tick()) draws the bar again
  // if it has changed meanwhile.
  wl_callback_destroy(cb);
  output->frame_callback = NULL;
}

static const struct wl_callback_listener frame_listener = {
    .done = &frame_callback,
};

// Effective scale factor in 1/120th units: prefer per-surface fractional scale, then wlr head
// scale, then wl_output integer scale.
static int output_effective_scale_120(const output_t* output) {
  if (output == NULL) {
    return WAYLAND_SCALE_UNIT;
  }
  if (output->fractional_scale_120 > 0) {
    return output->fractional_scale_120;
  }
  if (output->head_scale_120 > 0) {
    return output->head_scale_120;
  }
  if (output->wl_scale > 0) {
    return wayland_scale_from_integer(output->wl_scale);
  }
  return WAYLAND_SCALE_UNIT;
}

static void update_bar_output_geometry(output_t* output, int scale_120) {
  if (output->bar == NULL || !output->configured) {
    return;
  }
  const int logical_output_height = wayland_scale_to_logical(output->height, scale_120);
  bar_set_output(output->bar, output->wl_output, output->render_width, logical_output_height);
}

// Draw the bar if its visual state has changed. The bar is drawn on demand: this is called when
// something may have changed (see output_manager_tick()), and while the bar is being redrawn the
// redraws are paced by the display refresh (frame callbacks). An idle bar is not woken up by the
// display refresh at all.
static bool render(output_t* output) {
  if (output->frame_callback != NULL) {
    // The latest frame has not been shown yet. The bar is drawn on the first tick after it has.
    return false;
  }

  // Check whether the visual state of the bar has changed (or the dimensions/scale differ) before
  // acquiring a buffer. Skip the entire render if nothing needs repainting.
  const int scale_120 = output_effective_scale_120(output);
  output->scale_120 = scale_120;
  update_bar_output_geometry(output, scale_120);

  const int buf_width = wayland_scale_to_buffer(output->render_width, scale_120);
  const int buf_height = wayland_scale_to_buffer(output->render_height, scale_120);
  if (output->bar == NULL || !bar_check_dirty(output->bar, buf_width, buf_height, scale_120)) {
    return false;
  }

  if (output->shm_pool == NULL || output->pool_width != buf_width ||
      output->pool_height != buf_height) {
    shm_pool_destroy(output->shm_pool);
    output->shm_pool = shm_pool_create(output->manager->shm, buf_width, buf_height);
    output->pool_width = buf_width;
    output->pool_height = buf_height;
  }

  shm_buffer_t* buf = shm_pool_acquire(output->shm_pool, (uintptr_t)output);
  if (buf == NULL) {
    // No free buffer: The bar stays dirty, and we try again on the next tick (e.g. when the
    // compositor releases a buffer).
    return false;
  }

  // Request a frame callback, so that further redraws are paced by the display refresh.
  output->frame_callback = wl_surface_frame(output->surf);
  wl_callback_add_listener(output->frame_callback, &frame_listener, output);

  if (output->viewport != NULL && output->render_width > 0 && output->render_height > 0) {
    wp_viewport_set_destination(output->viewport, output->render_width, output->render_height);
  }
  wl_surface_attach(output->surf, buf->wl_buf, 0, 0);

  bar_draw(output->bar, buf->img);

  wl_surface_damage_buffer(output->surf, 0, 0, buf_width, buf_height);
  wl_surface_commit(output->surf);
  return true;
}

static void layer_surface_configure(void* data,
                                    struct zwlr_layer_surface_v1* surface,
                                    uint32_t serial,
                                    uint32_t w,
                                    uint32_t h) {
  output_t* output = data;
  zwlr_layer_surface_v1_ack_configure(surface, serial);

  output->render_width = (int)w;
  output->render_height = (int)h;
  output->configured = true;

  update_bar_output_geometry(output, output_effective_scale_120(output));

  if (!render(output)) {
    // Nothing was drawn, but the acknowledgement of the configure event must still be committed.
    wl_surface_commit(output->surf);
  }
}

static void output_layer_destroy(output_t* output) {
  bar_shadow_destroy(output->shadow);
  output->shadow = NULL;

  if (output->frame_callback != NULL) {
    wl_callback_destroy(output->frame_callback);
    output->frame_callback = NULL;
  }

  if (output->shm_pool != NULL) {
    shm_pool_destroy(output->shm_pool);
    output->shm_pool = NULL;
  }

  if (output->layer != NULL) {
    zwlr_layer_surface_v1_destroy(output->layer);
    output->layer = NULL;
  }
  if (output->fractional_scale != NULL) {
    wp_fractional_scale_v1_destroy(output->fractional_scale);
    output->fractional_scale = NULL;
  }
  if (output->viewport != NULL) {
    wp_viewport_destroy(output->viewport);
    output->viewport = NULL;
  }
  if (output->surf != NULL) {
    wl_surface_destroy(output->surf);
    output->surf = NULL;
  }
  if (output->bar != NULL) {
    bar_destroy(output->bar);
    output->bar = NULL;
  }

  output->fractional_scale_120 = 0;
  output->configured = false;
}

static void layer_surface_closed(void* data, struct zwlr_layer_surface_v1* surface) {
  (void)surface;
  output_t* output = data;

  // Don’t trust ‘output’ to be valid, in case compositor destroyed
  // if before calling closed()
  tll_foreach(output->manager->outputs, it) {
    if (&it->item == output) {
      output_layer_destroy(output);
      break;
    }
  }
}

static const struct zwlr_layer_surface_v1_listener layer_surface_listener = {
    .configure = &layer_surface_configure,
    .closed = &layer_surface_closed,
};

static void output_destroy(output_manager_t* self, output_t* output) {
  if (self->focused_output == output) {
    self->focused_output = NULL;
  }

  output_layer_destroy(output);
  cover_destroy(output->cover);
  output->cover = NULL;
  cover_destroy(output->fading_cover);
  output->fading_cover = NULL;

  if (output->wl_output != NULL) {
    wl_output_release(output->wl_output);
  }
  output->wl_output = NULL;

  free(output->make);
  free(output->model);
  free(output->wlr_name);
}

static void output_geometry(void* data,
                            struct wl_output* wl_output,
                            int32_t x,
                            int32_t y,
                            int32_t physical_width,
                            int32_t physical_height,
                            int32_t subpixel,
                            const char* make,
                            const char* model,
                            int32_t transform) {
  (void)wl_output;
  (void)x;
  (void)y;
  (void)physical_width;
  (void)physical_height;
  (void)subpixel;
  (void)transform;

  output_t* output = data;

  free(output->make);
  free(output->model);

  output->make = make != NULL ? strdup(make) : NULL;
  output->model = model != NULL ? strdup(model) : NULL;
}

static void output_mode(void* data,
                        struct wl_output* wl_output,
                        uint32_t flags,
                        int32_t width,
                        int32_t height,
                        int32_t refresh) {
  (void)wl_output;
  (void)refresh;

  if ((flags & WL_OUTPUT_MODE_CURRENT) == 0) {
    return;
  }

  output_t* output = data;
  output->width = width;
  output->height = height;
}

static void output_done(void* data, struct wl_output* wl_output) {
  (void)wl_output;
  output_t* output = data;
  const int width = output->width;
  const int height = output->height;
  const int scale = output->wl_scale;

  LOG_INFO("output: %s %s (%dx%d, scale=%d)", output->make, output->model, width, height, scale);
}

static void output_scale(void* data, struct wl_output* wl_output, int32_t factor) {
  (void)wl_output;
  output_t* output = data;
  output->wl_scale = factor;
}

static void output_name(void* data, struct wl_output* wl_output, const char* name) {
  (void)wl_output;
  output_t* output = data;
  free(output->wlr_name);
  output->wlr_name = name != NULL ? strdup(name) : NULL;
  if (output->wlr_name != NULL && output->manager != NULL) {
    tll_foreach(output->manager->heads, it) {
      if (it->item.name != NULL && strcmp(it->item.name, output->wlr_name) == 0) {
        output->head = it->item.head;
        if (it->item.scale_120 > 0) {
          output->head_scale_120 = it->item.scale_120;
        }
        break;
      }
    }
  }
}

static void output_description(void* data, struct wl_output* wl_output, const char* description) {
  (void)data;
  (void)wl_output;
  (void)description;
}

static const struct wl_output_listener output_listener = {
    .geometry = &output_geometry,
    .mode = &output_mode,
    .done = &output_done,
    .scale = &output_scale,
    .name = &output_name,
    .description = &output_description,
};

static void add_cover_to_output(output_manager_t* self, output_t* output) {
  if (self->cover == BAR_COVER_NONE || output->cover != NULL) {
    return;
  }

  // Bring back a dim cover that is still fading out, rather than stacking a new one on top of it.
  if (self->cover == BAR_COVER_DIM && output->fading_cover != NULL) {
    output->cover = output->fading_cover;
    output->fading_cover = NULL;
    cover_fade_in(output->cover, COVER_FADE_IN_MS);
    return;
  }

  // The clear cover (behind menus) is transparent, and leaves the bar clickable.
  const bool clear = (self->cover == BAR_COVER_CLEAR);
  output->cover = cover_create(self->compositor,
                               self->layer_shell,
                               self->viewporter,
                               self->shm,
                               output->wl_output,
                               clear ? 0U : self->cfg->popup_color_cover,
                               clear ? 0 : COVER_FADE_IN_MS,
                               clear && output->bar != NULL ? bar_unscaled_height(output->bar) : 0,
                               self->cfg->bar_position == BAR_POSITION_BOTTOM);
}

static void on_cover_faded(void* context, cover_t* cover) {
  output_t* output = context;
  if (output->fading_cover == cover) {
    output->fading_cover = NULL;
  }
  cover_destroy(cover);
}

// Remove the cover of an output. A dim cover fades out, and lets input through meanwhile.
static void remove_cover_from_output(output_t* output, bool fade) {
  if (output->cover == NULL) {
    return;
  }
  if (!fade) {
    cover_destroy(output->cover);
    output->cover = NULL;
    return;
  }
  cover_destroy(output->fading_cover);
  output->fading_cover = output->cover;
  output->cover = NULL;
  cover_fade_out(output->fading_cover, COVER_FADE_OUT_MS, &on_cover_faded, output);
}

// Show a full-screen cover of the given kind on all outputs (used as the bar's cover callback).
static void set_cover(void* context, enum bar_cover_t cover) {
  output_manager_t* self = context;
  if (cover == self->cover) {
    return;
  }
  const bool fade = (self->cover == BAR_COVER_DIM);
  self->cover = cover;
  tll_foreach(self->outputs, it) {
    remove_cover_from_output(&it->item, fade);
    add_cover_to_output(self, &it->item);
  }
}

// The layer surface anchor for a bar at the given position (spanning the output width).
static uint32_t bar_anchor(enum bar_position_t position) {
  const uint32_t edge = position == BAR_POSITION_BOTTOM ? ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM
                                                        : ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP;
  return edge | ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT | ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT;
}

static void fractional_scale_preferred_scale(void* data,
                                             struct wp_fractional_scale_v1* fractional_scale,
                                             uint32_t scale) {
  (void)fractional_scale;
  output_t* output = data;
  if (scale > 0) {
    output->fractional_scale_120 = (int)scale;
  }
}

static const struct wp_fractional_scale_v1_listener fractional_scale_listener = {
    .preferred_scale = &fractional_scale_preferred_scale,
};

static void attach_fractional_scale(output_manager_t* self, output_t* output) {
  if (self->fractional_scale_mgr == NULL || output->surf == NULL ||
      output->fractional_scale != NULL) {
    return;
  }
  output->fractional_scale =
      wp_fractional_scale_manager_v1_get_fractional_scale(self->fractional_scale_mgr, output->surf);
  if (output->fractional_scale != NULL) {
    wp_fractional_scale_v1_add_listener(
        output->fractional_scale, &fractional_scale_listener, output);
  }
}

static void add_surface_to_output(output_manager_t* self, output_t* output) {
  if (self->compositor == NULL || self->layer_shell == NULL || self->shm == NULL ||
      self->viewporter == NULL) {
    return;
  }

  if (output->surf != NULL) {
    return;
  }

  if (!is_primary_output(self, output)) {
    return;
  }

  if (output->bar == NULL) {
    output->bar = bar_create(self->cfg,
                             self->compositor,
                             self->layer_shell,
                             self->viewporter,
                             self->shm,
                             self->notifications);
    if (output->bar == NULL) {
      LOG_WARN("failed to create the bar");
      return;
    }
    bar_set_alpha_modifier(output->bar, self->alpha_modifier);
    bar_set_cover_callback(output->bar, &set_cover, self);
  }

  struct wl_surface* surf = wl_compositor_create_surface(self->compositor);

  // Surface is fully opaque (i.e. non-transparent)
  struct wl_region* opaque_region = wl_compositor_create_region(self->compositor);
  wl_surface_set_opaque_region(surf, opaque_region);
  wl_region_destroy(opaque_region);

  struct wp_viewport* viewport = wp_viewporter_get_viewport(self->viewporter, surf);
  struct zwlr_layer_surface_v1* layer = zwlr_layer_shell_v1_get_layer_surface(
      self->layer_shell, surf, output->wl_output, ZWLR_LAYER_SHELL_V1_LAYER_TOP, "minibar");

  const int bar_height = bar_unscaled_height(output->bar);
  output->position = self->cfg->bar_position;
  zwlr_layer_surface_v1_set_anchor(layer, bar_anchor(output->position));
  zwlr_layer_surface_v1_set_size(layer, 0, (uint32_t)bar_height);
  zwlr_layer_surface_v1_set_exclusive_zone(layer, bar_height);

  output->surf = surf;
  output->viewport = viewport;
  output->layer = layer;
  attach_fractional_scale(self, output);

  zwlr_layer_surface_v1_add_listener(layer, &layer_surface_listener, output);
  wl_surface_commit(surf);
}

static wlr_head_t* find_wlr_head(output_manager_t* self, struct zwlr_output_head_v1* head) {
  tll_foreach(self->heads, it) {
    if (it->item.head == head) {
      return &it->item;
    }
  }
  return NULL;
}

static void head_handle_name(void* data, struct zwlr_output_head_v1* head, const char* name) {
  output_manager_t* self = data;
  wlr_head_t* entry = find_wlr_head(self, head);
  if (entry != NULL) {
    free(entry->name);
    entry->name = name != NULL ? strdup(name) : NULL;
  }
  if (name == NULL) {
    return;
  }
  tll_foreach(self->outputs, it) {
    if (it->item.wlr_name != NULL && strcmp(it->item.wlr_name, name) == 0) {
      it->item.head = head;
      if (entry != NULL && entry->scale_120 > 0) {
        it->item.head_scale_120 = entry->scale_120;
      }
      return;
    }
  }
}

static void head_handle_finished(void* data, struct zwlr_output_head_v1* head) {
  output_manager_t* self = data;
  tll_foreach(self->outputs, it) {
    if (it->item.head == head) {
      it->item.head = NULL;
      break;
    }
  }
  tll_foreach(self->heads, it) {
    if (it->item.head == head) {
      zwlr_output_head_v1_destroy(it->item.head);
      free(it->item.name);
      tll_remove(self->heads, it);
      return;
    }
  }
}

static void head_handle_description(void* data,
                                    struct zwlr_output_head_v1* head,
                                    const char* description) {
  (void)data;
  (void)head;
  (void)description;
}

static void head_handle_physical_size(void* data,
                                      struct zwlr_output_head_v1* head,
                                      int32_t width,
                                      int32_t height) {
  (void)data;
  (void)head;
  (void)width;
  (void)height;
}

static void head_handle_mode(void* data,
                             struct zwlr_output_head_v1* head,
                             struct zwlr_output_mode_v1* mode) {
  (void)data;
  (void)head;
  (void)mode;
}

static void head_handle_enabled(void* data, struct zwlr_output_head_v1* head, int32_t enabled) {
  (void)data;
  (void)head;
  (void)enabled;
}

static void head_handle_current_mode(void* data,
                                     struct zwlr_output_head_v1* head,
                                     struct zwlr_output_mode_v1* mode) {
  (void)data;
  (void)head;
  (void)mode;
}

static void head_handle_position(void* data,
                                 struct zwlr_output_head_v1* head,
                                 int32_t x,
                                 int32_t y) {
  (void)data;
  (void)head;
  (void)x;
  (void)y;
}

static void head_handle_transform(void* data, struct zwlr_output_head_v1* head, int32_t transform) {
  (void)data;
  (void)head;
  (void)transform;
}

static void head_handle_scale(void* data, struct zwlr_output_head_v1* head, wl_fixed_t scale) {
  output_manager_t* self = data;
  const int scale_120 = wayland_scale_from_fixed(scale);
  wlr_head_t* entry = find_wlr_head(self, head);
  if (entry != NULL) {
    entry->scale_120 = scale_120;
  }
  tll_foreach(self->outputs, it) {
    if (it->item.head == head) {
      it->item.head_scale_120 = scale_120;
      return;
    }
  }
}

static void head_handle_make(void* data, struct zwlr_output_head_v1* head, const char* make) {
  (void)data;
  (void)head;
  (void)make;
}

static void head_handle_model(void* data, struct zwlr_output_head_v1* head, const char* model) {
  (void)data;
  (void)head;
  (void)model;
}

static void head_handle_serial_number(void* data,
                                      struct zwlr_output_head_v1* head,
                                      const char* serial_number) {
  (void)data;
  (void)head;
  (void)serial_number;
}

static const struct zwlr_output_head_v1_listener head_listener = {
    .name = &head_handle_name,
    .description = &head_handle_description,
    .physical_size = &head_handle_physical_size,
    .mode = &head_handle_mode,
    .enabled = &head_handle_enabled,
    .current_mode = &head_handle_current_mode,
    .position = &head_handle_position,
    .transform = &head_handle_transform,
    .scale = &head_handle_scale,
    .finished = &head_handle_finished,
    .make = &head_handle_make,
    .model = &head_handle_model,
    .serial_number = &head_handle_serial_number,
};

static void manager_handle_head(void* data,
                                struct zwlr_output_manager_v1* manager,
                                struct zwlr_output_head_v1* head) {
  (void)manager;
  output_manager_t* self = data;
  tll_push_back(self->heads, ((wlr_head_t){.head = head}));
  zwlr_output_head_v1_add_listener(head, &head_listener, self);
}

static void manager_handle_done(void* data,
                                struct zwlr_output_manager_v1* manager,
                                uint32_t serial) {
  (void)data;
  (void)manager;
  (void)serial;
}

static void manager_handle_finished(void* data, struct zwlr_output_manager_v1* manager) {
  (void)manager;
  output_manager_t* self = data;
  self->manager = NULL;
}

static const struct zwlr_output_manager_v1_listener output_manager_listener = {
    .head = &manager_handle_head,
    .done = &manager_handle_done,
    .finished = &manager_handle_finished,
};

static output_t* output_for_surface(output_manager_t* self, struct wl_surface* surface) {
  tll_foreach(self->outputs, it) {
    if (it->item.surf == surface) {
      return &it->item;
    }
  }
  return NULL;
}

// Map a Wayland surface (bar, menu, dialog, launcher or notification banner) back to the bar that
// owns it.
static bar_t* bar_for_surface(output_manager_t* self, struct wl_surface* surface) {
  output_t* output = output_for_surface(self, surface);
  if (output != NULL) {
    return output->bar;
  }

  tll_foreach(self->outputs, it) {
    bar_t* bar = it->item.bar;
    if (bar == NULL) {
      continue;
    }
    if ((bar_has_menu(bar) && surface == bar_menu_surface(bar)) ||
        (bar_has_dialog(bar) && surface == bar_dialog_surface(bar)) ||
        (bar_has_launcher(bar) && surface == bar_launcher_surface(bar)) ||
        bar_banners_own_surface(bar, surface)) {
      return bar;
    }
  }
  return NULL;
}

static void reconfigure_output(output_t* output) {
  if (output == NULL || output->bar == NULL) {
    return;
  }

  const bool height_changed = bar_reconfigure(output->bar);
  const enum bar_position_t position = output->manager->cfg->bar_position;
  const bool position_changed = (position != output->position);

  if ((height_changed || position_changed) && output->layer != NULL) {
    const int bar_height = bar_unscaled_height(output->bar);
    output->position = position;
    zwlr_layer_surface_v1_set_anchor(output->layer, bar_anchor(position));
    zwlr_layer_surface_v1_set_size(output->layer, 0, (uint32_t)bar_height);
    zwlr_layer_surface_v1_set_exclusive_zone(output->layer, bar_height);
    if (output->surf != NULL) {
      wl_surface_commit(output->surf);
    }
  }
}

//-------------------------------------------------------------------------------------------------
// Public API.
//-------------------------------------------------------------------------------------------------

output_manager_t* output_manager_create(const config_t* cfg, struct notify_store_s* notifications) {
  output_manager_t* self = calloc(1, sizeof(*self));
  if (self == NULL) {
    return NULL;
  }

  self->cfg = cfg;
  self->notifications = notifications;
  return self;
}

void output_manager_destroy(output_manager_t* self) {
  if (self == NULL) {
    return;
  }

  tll_foreach(self->outputs, it) {
    output_destroy(self, &it->item);
  }
  tll_free(self->outputs);

  tll_foreach(self->heads, it) {
    zwlr_output_head_v1_destroy(it->item.head);
    free(it->item.name);
  }
  tll_free(self->heads);

  if (self->manager != NULL) {
    zwlr_output_manager_v1_destroy(self->manager);
  }

  free(self);
}

void output_manager_set_globals(output_manager_t* self,
                                struct wl_compositor* compositor,
                                struct zwlr_layer_shell_v1* layer_shell,
                                struct wl_shm* shm) {
  if (compositor != NULL) {
    self->compositor = compositor;
  }
  if (layer_shell != NULL) {
    self->layer_shell = layer_shell;
  }
  if (shm != NULL) {
    self->shm = shm;
  }

  output_t* primary = get_primary_output(self);
  if (primary != NULL) {
    add_surface_to_output(self, primary);
  }
}

void output_manager_set_viewporter(output_manager_t* self, struct wp_viewporter* viewporter) {
  self->viewporter = viewporter;

  output_t* primary = get_primary_output(self);
  if (primary != NULL) {
    add_surface_to_output(self, primary);
  }
}

void output_manager_set_fractional_scale_manager(
    output_manager_t* self,
    struct wp_fractional_scale_manager_v1* fractional_scale_mgr) {
  self->fractional_scale_mgr = fractional_scale_mgr;

  tll_foreach(self->outputs, it) {
    attach_fractional_scale(self, &it->item);
  }
}

void output_manager_set_alpha_modifier(output_manager_t* self,
                                       struct wp_alpha_modifier_v1* alpha_modifier) {
  self->alpha_modifier = alpha_modifier;

  tll_foreach(self->outputs, it) {
    bar_set_alpha_modifier(it->item.bar, alpha_modifier);
  }
}

bool output_manager_is_cover_surface(output_manager_t* self, struct wl_surface* surface) {
  tll_foreach(self->outputs, it) {
    if (it->item.cover != NULL && cover_get_surface(it->item.cover) == surface) {
      return true;
    }
  }
  return false;
}

void output_manager_handle_output(output_manager_t* self,
                                  struct wl_output* wl_output,
                                  uint32_t name) {
  tll_push_back(self->outputs,
                ((output_t){
                    .manager = self,
                    .wl_output = wl_output,
                    .wl_name = name,
                    .wl_scale = 1,
                }));

  output_t* output = &tll_back(self->outputs);
  wl_output_add_listener(wl_output, &output_listener, output);
  add_surface_to_output(self, output);
  add_cover_to_output(self, output);
}

void output_manager_handle_output_remove(output_manager_t* self, uint32_t name) {
  bool removed = false;
  tll_foreach(self->outputs, it) {
    if (it->item.wl_name == name) {
      LOG_DBG("destroyed: %s %s", it->item.make, it->item.model);
      output_destroy(self, &it->item);
      tll_remove(self->outputs, it);
      removed = true;
      break;
    }
  }
  if (removed && tll_length(self->outputs) > 0) {
    add_surface_to_output(self, get_primary_output(self));
  }
}

void output_manager_handle_output_manager(output_manager_t* self,
                                          struct zwlr_output_manager_v1* manager) {
  self->manager = manager;
  zwlr_output_manager_v1_add_listener(manager, &output_manager_listener, self);
}

output_t* output_manager_primary(output_manager_t* self) {
  return get_primary_output(self);
}

output_t* output_manager_focused(output_manager_t* self) {
  return self->focused_output;
}

void output_manager_set_focused(output_manager_t* self, output_t* output) {
  self->focused_output = output;
}

output_t* output_manager_output_for_surface(output_manager_t* self, struct wl_surface* surface) {
  return output_for_surface(self, surface);
}

bar_t* output_manager_bar_for_surface(output_manager_t* self, struct wl_surface* surface) {
  return bar_for_surface(self, surface);
}

bar_t* output_manager_active_bar(output_manager_t* self) {
  // Get the bar that is currently focused or has a focused menu/dialog/launcher.
  bar_t* bar = self->focused_output != NULL ? self->focused_output->bar : NULL;
  if (bar == NULL) {
    tll_foreach(self->outputs, it) {
      if (it->item.bar != NULL &&
          (bar_menu_is_focused(it->item.bar) || bar_dialog_is_focused(it->item.bar) ||
           bar_launcher_is_focused(it->item.bar) || bar_banners_have_pointer(it->item.bar))) {
        bar = it->item.bar;
        break;
      }
    }
  }
  return bar;
}

// Create, update or destroy the shadow of the bar of an output, to match the configuration.
static void update_bar_shadow(output_manager_t* self, output_t* output) {
  const int size = self->cfg->bar_shadow_size;
  if (size <= 0 || !output->configured) {
    bar_shadow_destroy(output->shadow);
    output->shadow = NULL;
    return;
  }
  if (output->shadow == NULL) {
    output->shadow = bar_shadow_create(
        self->compositor, self->layer_shell, self->viewporter, self->shm, output->wl_output);
  }
  bar_shadow_update(output->shadow,
                    output->position,
                    size,
                    output_effective_scale_120(output),
                    self->cfg->main_color_shadow);
}

void output_manager_tick(output_manager_t* self) {
  tll_foreach(self->outputs, it) {
    output_t* output = &it->item;
    if (output->bar == NULL) {
      continue;
    }

    // The widgets are always updated, since that is also how they request their next wake-up.
    bar_update(output->bar);
    if (output->configured && output->surf != NULL) {
      (void)render(output);
    }
    update_bar_shadow(self, output);
  }
}

void output_manager_reconfigure_all(output_manager_t* self) {
  tll_foreach(self->outputs, it) {
    reconfigure_output(&it->item);
  }
}

void output_manager_toggle(output_manager_t* self, enum bar_item_t item) {
  bool closed = false;
  tll_foreach(self->outputs, it) {
    closed = bar_close_item(it->item.bar, item) || closed;
  }
  if (closed) {
    return;
  }

  output_t* output = get_primary_output(self);
  if (output == NULL || output->bar == NULL) {
    LOG_WARN("toggle: no bar available");
    return;
  }

  bar_open_item(output->bar, item);
}

void output_manager_control(output_manager_t* self, const control_t* control) {
  output_t* output = get_primary_output(self);
  if (output == NULL || !bar_control(output->bar, control)) {
    LOG_INFO("control: %s is not available", control_target_name(control->target));
  }
}

bar_t* output_get_bar(output_t* self) {
  return self != NULL ? self->bar : NULL;
}

struct wl_output* output_get_wl_output(output_t* self) {
  return self != NULL ? self->wl_output : NULL;
}

int output_get_width(output_t* self) {
  return self != NULL ? self->width : 0;
}

int output_get_render_width(output_t* self) {
  return self != NULL ? self->render_width : 0;
}

int output_get_scale(output_t* self) {
  if (self == NULL) {
    return 1;
  }
  return (output_effective_scale_120(self) + (WAYLAND_SCALE_UNIT / 2)) / WAYLAND_SCALE_UNIT;
}
