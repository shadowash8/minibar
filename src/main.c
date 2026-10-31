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

#include <assert.h>
#include <errno.h>
#include <getopt.h>
#include <poll.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <linux/input.h>
#include <sys/signalfd.h>
#include <wayland-client.h>
#include <wayland-cursor.h>

#include <tllist.h>
#include <wlr-layer-shell-unstable-v1.h>
#include <wlr-output-management-unstable-v1.h>

#include "bar/bar.h"
#include "base/i18n.h"
#include "base/time_utils.h"
#include "config/config.h"
#include "input/events.h"
#include "input/key_repeat.h"
#include "input/keyboard.h"
#include "system/ipc.h"
#include "text/text_renderer.h"
#include "version.h"
#include "wayland/shm.h"

#define LOG_MODULE "minibar"
#define LOG_ENABLE_DBG 0
#include "base/log.h"

// Configuration.
#define MIN_RENDER_INTERVAL_MS 200  // Time in ms between render attempts.

// Top-level globals.
static config_t* s_cfg;
static struct wl_display* s_display;
static struct wl_registry* s_registry;
static struct wl_compositor* s_compositor;
static struct wl_shm* s_shm;
static struct zwlr_layer_shell_v1* s_layer_shell;
static struct zwlr_output_manager_v1* s_output_manager;
static struct wl_seat* s_seat;
static struct wl_pointer* s_pointer;
static struct wl_keyboard* s_keyboard;
static keyboard_t* s_input;
static key_repeat_t* s_key_repeat;
static struct wl_cursor_theme* s_cursor_theme;
static struct wl_cursor* s_default_cursor;
static struct wl_surface* s_cursor_surface;

static bool s_have_argb8888 = false;

static int s_last_mouse_x = 0;
static int s_last_mouse_y = 0;

typedef struct {
  struct wl_output* wl_output;
  uint32_t wl_name;

  char* make;
  char* model;

  int scale;
  int width;
  int height;

  int render_width;
  int render_height;

  struct wl_surface* surf;
  struct zwlr_layer_surface_v1* layer;
  bool configured;

  struct wl_callback* frame_callback;

  char* wlr_name;                    // from wl_output.name (v4)
  struct zwlr_output_head_v1* head;  // linked zwlr_output_head_v1
  bool is_primary;                   // primary display flag

  uint64_t last_render_ms;

  bar_t* bar;
  shm_pool_t* shm_pool;
  int pool_width;
  int pool_height;
} output_t;

static tll(output_t) s_outputs;

output_t* s_focused_output;

// Surface currently holding keyboard focus (i.e. a menu/dialog/launcher surface with keyboard
// grab). Only compared, never dereferenced: it may be stale if the surface was destroyed.
static struct wl_surface* s_keyboard_surface;

// Surface that had keyboard focus when the currently repeating key was pressed.
static struct wl_surface* s_repeat_surface;

static output_t* get_primary_output(void) {
  tll_foreach(s_outputs, it) {
    if (it->item.is_primary) {
      return &it->item;
    }
  }
  return (tll_length(s_outputs) > 0) ? &tll_front(s_outputs) : NULL;
}

static bool is_primary_output(const output_t* output) {
  return (output != NULL) && (output == get_primary_output());
}

static void render(output_t* output);

static void frame_callback(void* data, struct wl_callback* cb, uint32_t time) {
  (void)time;

  output_t* output = (output_t*)data;

  wl_callback_destroy(cb);
  output->frame_callback = NULL;

  render(output);
}

static const struct wl_callback_listener frame_listener = {
    .done = &frame_callback,
};

static void render(output_t* output) {
  if (output->frame_callback != NULL) {
    // There's already another pending frame callback scheduled, so don't do anything (don't start
    // another chain of callbacks). This can happen since layer_surface_configure() is triggered
    // multiple times during startup.
    return;
  }

  // Request another frame callback.
  output->frame_callback = wl_surface_frame(output->surf);
  wl_callback_add_listener(output->frame_callback, &frame_listener, output);

  // Throttle calls to bar_check_dirty() using clock_gettime(CLOCK_MONOTONIC) and a threshold of how
  // long we should at least wait before calling it.
  // Special case: We don't throttle the refresh rate if we have mouse focus.
  // TODO(m): We should skip throttling as long as focus/animations are ongoing.
  const uint64_t now = time_now_ms();
  const bool do_redraw = ((now - output->last_render_ms) >= MIN_RENDER_INTERVAL_MS) ||
                         (output == s_focused_output) || bar_is_animating(output->bar);
  if (do_redraw) {
    output->last_render_ms = now;
  }

  // Check whether any widget state has changed (or dimensions differ) before acquiring a buffer.
  // Skip the entire render if nothing needs updating.
  const int scale = output->scale;
  const int buf_width = output->render_width * scale;
  const int buf_height = output->render_height * scale;
  if (do_redraw && output->bar != NULL &&
      bar_check_dirty(output->bar, buf_width, buf_height, scale)) {
    if (output->shm_pool == NULL || output->pool_width != buf_width ||
        output->pool_height != buf_height) {
      shm_pool_destroy(output->shm_pool);
      output->shm_pool = shm_pool_create(s_shm, buf_width, buf_height);
      output->pool_width = buf_width;
      output->pool_height = buf_height;
    }

    shm_buffer_t* buf = shm_pool_acquire(output->shm_pool, (uintptr_t)output);
    if (buf != NULL) {
      wl_surface_set_buffer_scale(output->surf, scale);
      wl_surface_attach(output->surf, buf->wl_buf, 0, 0);

      if (output->bar != NULL) {
        bar_draw(output->bar, buf->img);
      }

      wl_surface_damage_buffer(output->surf, 0, 0, buf_width, buf_height);
    }
  }

  // We need to commit the surface in order to get new frame callbacks.
  wl_surface_commit(output->surf);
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

  if (output->bar != NULL) {
    int logical_output_height = (output->height + output->scale / 2) / output->scale;
    bar_set_output(output->bar, output->wl_output, (int)w, logical_output_height);
  }

  render(output);
}

static void output_layer_destroy(output_t* output) {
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
  if (output->surf != NULL) {
    wl_surface_destroy(output->surf);
    output->surf = NULL;
  }
  if (output->bar != NULL) {
    bar_destroy(output->bar);
    output->bar = NULL;
  }

  output->configured = false;
}

static void layer_surface_closed(void* data, struct zwlr_layer_surface_v1* surface) {
  (void)surface;
  output_t* output = data;

  // Don’t trust ‘output’ to be valid, in case compositor destroyed
  // if before calling closed()
  tll_foreach(s_outputs, it) {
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

static void output_destroy(output_t* output) {
  if (s_focused_output == output) {
    s_focused_output = NULL;
  }

  output_layer_destroy(output);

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
  const int scale = output->scale;

  LOG_INFO("output: %s %s (%dx%d, scale=%d)", output->make, output->model, width, height, scale);
}

static void output_scale(void* data, struct wl_output* wl_output, int32_t factor) {
  (void)wl_output;
  output_t* output = data;
  output->scale = factor;
}

static void output_name(void* data, struct wl_output* wl_output, const char* name) {
  (void)wl_output;
  output_t* output = data;
  free(output->wlr_name);
  output->wlr_name = name != NULL ? strdup(name) : NULL;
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

static void shm_format(void* data, struct wl_shm* wl_shm, uint32_t format) {
  (void)data;
  (void)wl_shm;
  if (format == WL_SHM_FORMAT_ARGB8888) {
    s_have_argb8888 = true;
  }
}

static const struct wl_shm_listener shm_listener = {
    .format = &shm_format,
};

static void add_surface_to_output(output_t* output) {
  if (s_compositor == NULL || s_layer_shell == NULL) {
    return;
  }

  if (output->surf != NULL) {
    return;
  }

  if (!is_primary_output(output)) {
    return;
  }

  if (output->bar == NULL) {
    output->bar = bar_create(s_cfg, s_compositor, s_layer_shell, s_shm);
    if (output->bar == NULL) {
      LOG_WARN("failed to create the bar");
      return;
    }
  }

  struct wl_surface* surf = wl_compositor_create_surface(s_compositor);

  // Surface is fully opaque (i.e. non-transparent)
  struct wl_region* opaque_region = wl_compositor_create_region(s_compositor);
  wl_surface_set_opaque_region(surf, opaque_region);
  wl_region_destroy(opaque_region);

  struct zwlr_layer_surface_v1* layer = zwlr_layer_shell_v1_get_layer_surface(
      s_layer_shell, surf, output->wl_output, ZWLR_LAYER_SHELL_V1_LAYER_TOP, "minibar");

  const int bar_height = bar_unscaled_height(output->bar);
  zwlr_layer_surface_v1_set_anchor(layer,
                                   ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP |
                                       ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT |
                                       ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT);
  zwlr_layer_surface_v1_set_size(layer, 0, (uint32_t)bar_height);
  zwlr_layer_surface_v1_set_exclusive_zone(layer, bar_height);

  output->surf = surf;
  output->layer = layer;

  zwlr_layer_surface_v1_add_listener(layer, &layer_surface_listener, output);
  wl_surface_commit(surf);
}

static void head_handle_name(void* data, struct zwlr_output_head_v1* head, const char* name) {
  (void)data;
  tll_foreach(s_outputs, it) {
    if (it->item.wlr_name != NULL && strcmp(it->item.wlr_name, name) == 0) {
      it->item.head = head;
      return;
    }
  }
}

static void head_handle_finished(void* data, struct zwlr_output_head_v1* head) {
  (void)data;
  tll_foreach(s_outputs, it) {
    if (it->item.head == head) {
      it->item.head = NULL;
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
  (void)data;
  (void)head;
  (void)scale;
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
  (void)data;
  (void)manager;
  zwlr_output_head_v1_add_listener(head, &head_listener, NULL);
}

static void manager_handle_done(void* data,
                                struct zwlr_output_manager_v1* manager,
                                uint32_t serial) {
  (void)data;
  (void)manager;
  (void)serial;
}

static void manager_handle_finished(void* data, struct zwlr_output_manager_v1* manager) {
  (void)data;
  (void)manager;
  s_output_manager = NULL;
}

static const struct zwlr_output_manager_v1_listener output_manager_listener = {
    .head = &manager_handle_head,
    .done = &manager_handle_done,
    .finished = &manager_handle_finished,
};

static output_t* output_for_surface(struct wl_surface* surface) {
  tll_foreach(s_outputs, it) {
    if (it->item.surf == surface) {
      return &it->item;
    }
  }
  return NULL;
}

// Map a Wayland surface (bar, menu, dialog or launcher) back to the bar that owns it.
static bar_t* bar_for_surface(struct wl_surface* surface) {
  output_t* output = output_for_surface(surface);
  if (output != NULL) {
    return output->bar;
  }

  tll_foreach(s_outputs, it) {
    bar_t* bar = it->item.bar;
    if (bar == NULL) {
      continue;
    }
    if ((bar_has_menu(bar) && surface == bar_menu_surface(bar)) ||
        (bar_has_dialog(bar) && surface == bar_dialog_surface(bar)) ||
        (bar_has_launcher(bar) && surface == bar_launcher_surface(bar))) {
      return bar;
    }
  }
  return NULL;
}

// Get the bar owning the keyboard-focused surface, or NULL if that surface is gone.
static bar_t* keyboard_bar(void) {
  return s_keyboard_surface != NULL ? bar_for_surface(s_keyboard_surface) : NULL;
}

static bar_t* get_active_bar(void) {
  // Get the bar that is currently focused or has a focused menu/dialog/launcher.
  bar_t* bar = s_focused_output != NULL ? s_focused_output->bar : NULL;
  if (bar == NULL) {
    tll_foreach(s_outputs, it) {
      if (it->item.bar != NULL &&
          (bar_menu_is_focused(it->item.bar) || bar_dialog_is_focused(it->item.bar) ||
           bar_launcher_is_focused(it->item.bar))) {
        bar = it->item.bar;
        break;
      }
    }
  }
  return bar;
}

static void pointer_handle_enter(void* data,
                                 struct wl_pointer* pointer,
                                 uint32_t serial,
                                 struct wl_surface* surface,
                                 wl_fixed_t sx,
                                 wl_fixed_t sy) {
  (void)data;

  LOG_DBG("pointer enter: %.1f, %.1f", wl_fixed_to_double(sx), wl_fixed_to_double(sy));

  // Set the cursor to the default one (otherwise we inherit whatever cursor was active when the
  // pointer entered our surface).
  if (s_default_cursor != NULL) {
    struct wl_cursor_image* img = s_default_cursor->images[0];
    wl_surface_attach(s_cursor_surface, wl_cursor_image_get_buffer(img), 0, 0);
    wl_surface_damage_buffer(s_cursor_surface, 0, 0, (int32_t)img->width, (int32_t)img->height);
    wl_surface_commit(s_cursor_surface);
    wl_pointer_set_cursor(
        pointer, serial, s_cursor_surface, (int32_t)img->hotspot_x, (int32_t)img->hotspot_y);
  }

  // Entered a bar surface.
  output_t* output = output_for_surface(surface);
  if (output != NULL) {
    s_focused_output = output;
    s_last_mouse_x = (int)(wl_fixed_to_double(sx) + 0.5);
    s_last_mouse_y = (int)(wl_fixed_to_double(sy) + 0.5);
    bar_pointer_enter(s_focused_output->bar);
    bar_pointer_move(s_focused_output->bar, s_last_mouse_x, s_last_mouse_y);
    return;
  }

  // Entered the menu surface.
  tll_foreach(s_outputs, it) {
    if (it->item.bar != NULL && bar_has_menu(it->item.bar) &&
        surface == bar_menu_surface(it->item.bar)) {
      bar_menu_set_focused(it->item.bar, true);
      bar_menu_pointer_enter(
          it->item.bar, (int)(wl_fixed_to_double(sx) + 0.5), (int)(wl_fixed_to_double(sy) + 0.5));
      return;
    }
  }

  // Entered the dialog surface.
  tll_foreach(s_outputs, it) {
    if (it->item.bar != NULL && bar_has_dialog(it->item.bar) &&
        surface == bar_dialog_surface(it->item.bar)) {
      bar_dialog_set_focused(it->item.bar, true);
      bar_dialog_pointer_enter(
          it->item.bar, (int)(wl_fixed_to_double(sx) + 0.5), (int)(wl_fixed_to_double(sy) + 0.5));
      return;
    }
  }

  // Entered the launcher surface.
  tll_foreach(s_outputs, it) {
    if (it->item.bar != NULL && bar_has_launcher(it->item.bar) &&
        surface == bar_launcher_surface(it->item.bar)) {
      bar_launcher_set_focused(it->item.bar, true);
      bar_launcher_pointer_enter(
          it->item.bar, (int)(wl_fixed_to_double(sx) + 0.5), (int)(wl_fixed_to_double(sy) + 0.5));
      return;
    }
  }
}

static void pointer_handle_leave(void* data,
                                 struct wl_pointer* pointer,
                                 uint32_t serial,
                                 struct wl_surface* surface) {
  (void)data;
  (void)pointer;
  (void)serial;
  (void)surface;

  LOG_DBG("pointer leave");

  // Check if leaving a bar surface.
  if (s_focused_output != NULL) {
    bar_pointer_leave(s_focused_output->bar);
    s_focused_output = NULL;
  }

  // Leaving the menu surface closes the menu.
  tll_foreach(s_outputs, it) {
    if (it->item.bar != NULL && bar_has_menu(it->item.bar) && bar_menu_is_focused(it->item.bar)) {
      bar_close_menu(it->item.bar);
      break;
    }
  }

  // Leaving the dialog surface — tell the dialog that it lost focus.
  tll_foreach(s_outputs, it) {
    if (it->item.bar != NULL && bar_has_dialog(it->item.bar) &&
        bar_dialog_is_focused(it->item.bar)) {
      bar_dialog_pointer_leave(it->item.bar);
      break;
    }
  }

  // Leaving the launcher surface only clears focus; it does not close the launcher.
  tll_foreach(s_outputs, it) {
    if (it->item.bar != NULL && bar_has_launcher(it->item.bar) &&
        bar_launcher_is_focused(it->item.bar)) {
      bar_launcher_pointer_leave(it->item.bar);
      break;
    }
  }
}

static void pointer_handle_motion(void* data,
                                  struct wl_pointer* pointer,
                                  uint32_t time,
                                  wl_fixed_t sx,
                                  wl_fixed_t sy) {
  (void)data;
  (void)pointer;
  (void)time;

  LOG_DBG("pointer motion: %.1f, %.1f", wl_fixed_to_double(sx), wl_fixed_to_double(sy));

  s_last_mouse_x = (int)(wl_fixed_to_double(sx) + 0.5);
  s_last_mouse_y = (int)(wl_fixed_to_double(sy) + 0.5);

  bar_t* bar = get_active_bar();
  if (bar == NULL) {
    return;
  }

  if (bar_launcher_is_focused(bar)) {
    bar_launcher_pointer_move(bar, s_last_mouse_x, s_last_mouse_y);
  } else if (bar_menu_is_focused(bar)) {
    bar_menu_pointer_move(bar, s_last_mouse_x, s_last_mouse_y);
  } else if (bar_dialog_is_focused(bar)) {
    bar_dialog_pointer_move(bar, s_last_mouse_x, s_last_mouse_y);
  } else {
    bar_pointer_move(bar, s_last_mouse_x, s_last_mouse_y);
  }
}

static void pointer_handle_button(void* data,
                                  struct wl_pointer* pointer,
                                  uint32_t serial,
                                  uint32_t time,
                                  uint32_t button,
                                  uint32_t state) {
  (void)data;
  (void)pointer;
  (void)serial;
  (void)time;

  LOG_DBG("pointer button: %d -> %d", button, state);

  enum mouse_button_t button_id = MOUSE_BTN_LEFT;
  if (button == BTN_LEFT) {
    button_id = MOUSE_BTN_LEFT;
  } else if (button == BTN_RIGHT) {
    button_id = MOUSE_BTN_RIGHT;
  } else if (button == BTN_MIDDLE) {
    button_id = MOUSE_BTN_MIDDLE;
  } else {
    button_id = MOUSE_BTN_OTHER;
  }
  const bool press = (state == WL_POINTER_BUTTON_STATE_PRESSED);

  bar_t* bar = get_active_bar();
  if (bar == NULL) {
    return;
  }

  const bool had_launcher = bar_has_launcher(bar);

  if (bar_has_launcher(bar) && bar_launcher_is_focused(bar)) {
    // The launcher was clicked. Launch the clicked result and close on press.
    if (press) {
      if (bar_launcher_pointer_click(bar, button_id, press)) {
        bar_close_launcher(bar);
      }
    }
  } else if (bar_has_menu(bar) && bar_menu_is_focused(bar)) {
    // The menu was clicked. Dispatch the action and close on press.
    bar_menu_pointer_click(bar, button_id, press);
    if (press) {
      bar_close_menu(bar);
    }
  } else if (bar_has_dialog(bar) && bar_dialog_is_focused(bar)) {
    // The dialog was clicked. Dispatch the response and close on press
    // (only when a button was clicked, not when clicking the background).
    if (press) {
      if (bar_dialog_pointer_click(bar)) {
        bar_close_dialog(bar);
      }
    }
  } else {
    // Clicking the bar (anywhere) closes the menu, dialog and launcher.
    widget_t* closed_widget = NULL;
    if (press && bar_has_menu(bar)) {
      closed_widget = bar_widget_for_active_menu(bar);
      bar_close_menu(bar);
    }
    if (press && bar_has_dialog(bar)) {
      bar_close_dialog(bar);
    }
    if (press && bar_has_launcher(bar)) {
      bar_close_launcher(bar);
    }

    // Let the bar know that it was clicked.
    bar_pointer_click(bar, button_id, press);

    // Check if any clickable widget wants to handle this click directly.
    if (press && !bar_has_menu(bar) && !bar_has_dialog(bar)) {
      widget_t* clicked = bar_widget_at_pos(bar, s_last_mouse_x);
      if (clicked != NULL && clicked != closed_widget) {
        if (clicked->on_click != NULL) {
          clicked->on_click(clicked);
        } else if (clicked->get_menu_items != NULL) {
          bar_open_menu(bar, clicked, s_focused_output->wl_output, s_focused_output->render_width);
        }
      }
    }
  }

  if (had_launcher && !bar_has_launcher(bar)) {
    keyboard_reset_compose(s_input);
  }
}

static void pointer_handle_axis(void* data,
                                struct wl_pointer* pointer,
                                uint32_t time,
                                uint32_t axis,
                                wl_fixed_t value) {
  (void)data;
  (void)pointer;
  (void)time;
  (void)axis;
  (void)value;
}

static void pointer_handle_frame(void* data, struct wl_pointer* pointer) {
  (void)data;
  (void)pointer;
}

static void pointer_handle_axis_source(void* data,
                                       struct wl_pointer* pointer,
                                       uint32_t axis_source) {
  (void)data;
  (void)pointer;
  (void)axis_source;
}

static void pointer_handle_axis_stop(void* data,
                                     struct wl_pointer* pointer,
                                     uint32_t time,
                                     uint32_t axis) {
  (void)data;
  (void)pointer;
  (void)time;
  (void)axis;
}

static void pointer_handle_axis_discrete(void* data,
                                         struct wl_pointer* pointer,
                                         uint32_t axis,
                                         int32_t discrete) {
  (void)data;
  (void)pointer;
  (void)axis;
  (void)discrete;
}

static void pointer_handle_axis_value120(void* data,
                                         struct wl_pointer* pointer,
                                         uint32_t axis,
                                         int32_t value120) {
  (void)data;
  (void)pointer;
  (void)axis;
  (void)value120;
}

/* axis_relative_direction may be an uint32_t direction argument in some versions */
static void pointer_handle_axis_relative_direction(void* data,
                                                   struct wl_pointer* pointer,
                                                   uint32_t axis,
                                                   uint32_t direction) {
  (void)data;
  (void)pointer;
  (void)axis;
  (void)direction;
}

static const struct wl_pointer_listener pointer_listener = {
    .enter = &pointer_handle_enter,
    .leave = &pointer_handle_leave,
    .motion = &pointer_handle_motion,
    .button = &pointer_handle_button,
    .axis = &pointer_handle_axis,
    .axis_discrete = &pointer_handle_axis_discrete,
    .axis_relative_direction = &pointer_handle_axis_relative_direction,
    .axis_source = &pointer_handle_axis_source,
    .axis_stop = &pointer_handle_axis_stop,
    .axis_value120 = &pointer_handle_axis_value120,
    .frame = &pointer_handle_frame,
};

static void keyboard_handle_keymap(void* data,
                                   struct wl_keyboard* keyboard,
                                   uint32_t format,
                                   int32_t fd,
                                   uint32_t size) {
  (void)data;
  (void)keyboard;

  if (format != WL_KEYBOARD_KEYMAP_FORMAT_XKB_V1) {
    if (fd >= 0) {
      close(fd);
    }
    return;
  }

  key_repeat_stop(s_key_repeat);
  keyboard_install_keymap(s_input, fd, size);
}

static void keyboard_handle_enter(void* data,
                                  struct wl_keyboard* keyboard,
                                  uint32_t serial,
                                  struct wl_surface* surface,
                                  struct wl_array* keys) {
  (void)data;
  (void)keyboard;
  (void)serial;
  (void)keys;

  key_repeat_stop(s_key_repeat);
  keyboard_reset_compose(s_input);
  s_keyboard_surface = surface;
  LOG_DBG("keyboard enter");
}

static void keyboard_handle_leave(void* data,
                                  struct wl_keyboard* keyboard,
                                  uint32_t serial,
                                  struct wl_surface* surface) {
  (void)data;
  (void)keyboard;
  (void)serial;

  key_repeat_stop(s_key_repeat);
  keyboard_reset_compose(s_input);

  // Only clear if the surface losing focus is still the focused one. When a dialog opens, the
  // focus may already have moved on (leave for the closed menu can arrive after the dialog's
  // enter), and we must not clear the newly acquired focus. The surface is NULL if we have already
  // destroyed it.
  if (surface != NULL && surface == s_keyboard_surface) {
    s_keyboard_surface = NULL;
  }
  LOG_DBG("keyboard leave");
}

// Dispatch a key event to the bar. If the event closed the launcher, cancel any pending compose
// sequence so it cannot leak into the next launcher session.
static void dispatch_key_event(bar_t* bar, const key_event_t* event) {
  const bool had_launcher = bar_has_launcher(bar);
  bar_key(bar, event);
  if (had_launcher && !bar_has_launcher(bar)) {
    keyboard_reset_compose(s_input);
  }
}

static void keyboard_handle_key(void* data,
                                struct wl_keyboard* keyboard,
                                uint32_t serial,
                                uint32_t time,
                                uint32_t key,
                                uint32_t state) {
  (void)data;
  (void)keyboard;
  (void)serial;
  (void)time;

  if (state != WL_KEYBOARD_KEY_STATE_PRESSED) {
    key_repeat_release(s_key_repeat, key);
    return;
  }

  // A new repeatable key press replaces any currently repeating key. Non-repeating keys (e.g.
  // modifiers) leave the current repeat running.
  const bool repeats = keyboard_key_repeats(s_input, key);
  if (repeats) {
    key_repeat_stop(s_key_repeat);
  }

  key_event_t event;
  const enum key_result_t result = keyboard_translate_key(s_input, key, &event);
  if (result == KEY_RESULT_NONE) {
    LOG_DBG("unhandled key: %u", key);
    return;
  }
  if (result == KEY_RESULT_CONSUMED) {
    return;
  }

  bar_t* focus_bar = keyboard_bar();
  bar_t* bar = focus_bar != NULL ? focus_bar : get_active_bar();
  if (bar == NULL) {
    return;
  }

  // Only repeat keys that are sent to a focused minibar surface, and never repeat Enter or Escape
  // (to avoid unintended repeated activation/close actions).
  if (repeats && focus_bar != NULL && event.key != KEY_CODE_ENTER && event.key != KEY_CODE_ESCAPE) {
    s_repeat_surface = s_keyboard_surface;
    key_repeat_start(s_key_repeat, key);
  }

  dispatch_key_event(bar, &event);
}

static void handle_key_repeat(void) {
  uint32_t key = 0;
  if (!key_repeat_dispatch(s_key_repeat, &key)) {
    return;
  }

  // Cancel the repeat if the keyboard focus moved, or if the surface that received the initial key
  // press has been destroyed.
  bar_t* bar = s_repeat_surface == s_keyboard_surface ? keyboard_bar() : NULL;
  if (bar == NULL) {
    key_repeat_stop(s_key_repeat);
    return;
  }

  // Translate the key again, so that the current modifiers and layout are respected.
  key_event_t event;
  const enum key_result_t result = keyboard_translate_key(s_input, key, &event);
  if (result != KEY_RESULT_EVENT || event.key == KEY_CODE_ENTER || event.key == KEY_CODE_ESCAPE) {
    key_repeat_stop(s_key_repeat);
    return;
  }

  dispatch_key_event(bar, &event);
}

static void keyboard_handle_modifiers(void* data,
                                      struct wl_keyboard* keyboard,
                                      uint32_t serial,
                                      uint32_t mods_depressed,
                                      uint32_t mods_latched,
                                      uint32_t mods_locked,
                                      uint32_t group) {
  (void)data;
  (void)keyboard;
  (void)serial;

  keyboard_update_modifiers(s_input, mods_depressed, mods_latched, mods_locked, group);
}

static void keyboard_handle_repeat_info(void* data,
                                        struct wl_keyboard* keyboard,
                                        int32_t rate,
                                        int32_t delay) {
  (void)data;
  (void)keyboard;

  key_repeat_set_info(s_key_repeat, rate, delay);
}

static const struct wl_keyboard_listener keyboard_listener = {
    .keymap = &keyboard_handle_keymap,
    .enter = &keyboard_handle_enter,
    .leave = &keyboard_handle_leave,
    .key = &keyboard_handle_key,
    .modifiers = &keyboard_handle_modifiers,
    .repeat_info = &keyboard_handle_repeat_info,
};

static void seat_handle_capabilities(void* data, struct wl_seat* seat, uint32_t caps) {
  if (caps & WL_SEAT_CAPABILITY_POINTER) {
    s_pointer = wl_seat_get_pointer(seat);
    wl_pointer_add_listener(s_pointer, &pointer_listener, data);
  } else {
    if (s_pointer) {
      wl_pointer_destroy(s_pointer);
      s_pointer = NULL;
    }
  }

  if (caps & WL_SEAT_CAPABILITY_KEYBOARD) {
    s_keyboard = wl_seat_get_keyboard(seat);
    wl_keyboard_add_listener(s_keyboard, &keyboard_listener, data);
  } else {
    if (s_keyboard) {
      key_repeat_stop(s_key_repeat);
      wl_keyboard_destroy(s_keyboard);
      s_keyboard = NULL;
    }
  }
}

static void seat_handle_name(void* data, struct wl_seat* seat, const char* name) {
  (void)data;
  (void)seat;
  LOG_INFO("seat name: %s", name);
}

static const struct wl_seat_listener seat_listener = {
    .capabilities = &seat_handle_capabilities,
    .name = &seat_handle_name,
};

static bool verify_iface_version(const char* iface, uint32_t version, uint32_t wanted) {
  if (version >= wanted) {
    return true;
  }

  LOG_ERR(
      "%s: need interface version %u, but compositor only implements %u", iface, wanted, version);
  return false;
}

static void handle_global(void* data,
                          struct wl_registry* registry,
                          uint32_t name,
                          const char* interface,
                          uint32_t version) {
  (void)data;
  if (strcmp(interface, wl_compositor_interface.name) == 0) {
    const uint32_t required = 4;
    if (!verify_iface_version(interface, version, required)) {
      return;
    }

    s_compositor = wl_registry_bind(registry, name, &wl_compositor_interface, required);
  }

  else if (strcmp(interface, wl_shm_interface.name) == 0) {
    const uint32_t required = 1;
    if (!verify_iface_version(interface, version, required)) {
      return;
    }

    s_shm = wl_registry_bind(registry, name, &wl_shm_interface, required);
    wl_shm_add_listener(s_shm, &shm_listener, NULL);
  }

  else if (strcmp(interface, wl_output_interface.name) == 0) {
    const uint32_t required = 4;

    if (!verify_iface_version(interface, version, 3)) {
      return;
    }

    struct wl_output* wl_output = wl_registry_bind(registry, name, &wl_output_interface, required);
    tll_push_back(s_outputs,
                  ((output_t){
                      .wl_output = wl_output,
                      .wl_name = name,
                  }));

    output_t* output = &tll_back(s_outputs);
    wl_output_add_listener(wl_output, &output_listener, output);
    add_surface_to_output(output);
  }

  else if (strcmp(interface, zwlr_layer_shell_v1_interface.name) == 0) {
    const uint32_t required = 2;
    if (!verify_iface_version(interface, version, required)) {
      return;
    }

    s_layer_shell = wl_registry_bind(registry, name, &zwlr_layer_shell_v1_interface, required);
  }

  else if (strcmp(interface, zwlr_output_manager_v1_interface.name) == 0) {
    const uint32_t required = 2;
    if (!verify_iface_version(interface, version, required)) {
      return;
    }

    s_output_manager =
        wl_registry_bind(registry, name, &zwlr_output_manager_v1_interface, required);
    zwlr_output_manager_v1_add_listener(s_output_manager, &output_manager_listener, NULL);
  }

  else if (strcmp(interface, wl_seat_interface.name) == 0) {
    const uint32_t required = 5;
    if (!verify_iface_version(interface, version, required)) {
      return;
    }

    s_seat = wl_registry_bind(registry, name, &wl_seat_interface, required);
    wl_seat_add_listener(s_seat, &seat_listener, NULL);
  }
}

static void handle_global_remove(void* data, struct wl_registry* registry, uint32_t name) {
  (void)data;
  (void)registry;
  bool removed = false;
  tll_foreach(s_outputs, it) {
    if (it->item.wl_name == name) {
      LOG_DBG("destroyed: %s %s", it->item.make, it->item.model);
      output_destroy(&it->item);
      tll_remove(s_outputs, it);
      removed = true;
      break;
    }
  }
  if (removed && tll_length(s_outputs) > 0) {
    add_surface_to_output(get_primary_output());
  }
}

static const struct wl_registry_listener registry_listener = {
    .global = &handle_global,
    .global_remove = &handle_global_remove,
};

// Reconfigure a single output's bar after a configuration change, resizing the layer surface if the
// bar height changed.
static void reconfigure_output(output_t* output) {
  if (output == NULL || output->bar == NULL) {
    return;
  }

  const bool height_changed = bar_reconfigure(output->bar);

  if (height_changed && output->layer != NULL) {
    const int bar_height = bar_unscaled_height(output->bar);
    zwlr_layer_surface_v1_set_size(output->layer, 0, (uint32_t)bar_height);
    zwlr_layer_surface_v1_set_exclusive_zone(output->layer, bar_height);
    if (output->surf != NULL) {
      wl_surface_commit(output->surf);
    }
  }
}

static void reconfigure_all_outputs(void) {
  // Reconfiguring closes any open launcher, so discard any pending compose sequence.
  keyboard_reset_compose(s_input);

  tll_foreach(s_outputs, it) {
    reconfigure_output(&it->item);
  }
}

// Open and focus the launch widget's menu on the primary output. Used to service the
// "focus-launch" IPC command, e.g. from a compositor key binding.
static void handle_focus_launch(void) {
  output_t* output = get_primary_output();
  if (output == NULL || output->bar == NULL) {
    LOG_WARN("focus-launch: no bar available");
    return;
  }

  widget_t* widget = bar_launch_widget(output->bar);
  if (widget == NULL) {
    LOG_WARN("focus-launch: launch widget not available");
    return;
  }

  bar_open_menu(output->bar, widget, output->wl_output, output->render_width);
  keyboard_reset_compose(s_input);
}

int main(int argc, char* const* argv) {
  // Parse command line options (long options only).
  bool opt_focus_launch = false;
  enum { OPT_FOCUS_LAUNCH = 256 };
  static const struct option long_options[] = {
      {"focus-launch", no_argument, NULL, OPT_FOCUS_LAUNCH},
      {NULL, 0, NULL, 0},
  };

  int opt;
  while ((opt = getopt_long(argc, argv, "", long_options, NULL)) != -1) {
    switch (opt) {
      case OPT_FOCUS_LAUNCH:
        opt_focus_launch = true;
        break;
      default:
        return EXIT_FAILURE;
    }
  }

  setlocale(LC_ALL, "");

  const char* env_localedir = getenv("MINIBAR_LOCALEDIR");
  bindtextdomain(PACKAGE, env_localedir ? env_localedir : LOCALEDIR);
  textdomain(PACKAGE);

  log_init(LOG_COLORIZE_AUTO, false, LOG_FACILITY_DAEMON, LOG_CLASS_WARNING);

  // Auto-reap child processes (fork+exec for widget clicks).
  signal(SIGCHLD, SIG_IGN);

  LOG_INFO("%s", MINIBAR_VERSION);

  if (optind < argc) {
    LOG_ERR("unexpected argument: %s", argv[optind]);
    return EXIT_FAILURE;
  }

  // Client mode: forward the command to the running instance and return immediately.
  if (opt_focus_launch) {
    if (ipc_send_command("focus-launch") != 0) {
      LOG_DBG("no running instance to focus");
    }
    return EXIT_SUCCESS;
  }

  int exit_code = EXIT_FAILURE;
  int sig_fd = -1;
  int ipc_fd = -1;

  sigset_t mask;
  sigemptyset(&mask);
  sigaddset(&mask, SIGINT);
  sigaddset(&mask, SIGQUIT);
  sigaddset(&mask, SIGTERM);

  sigprocmask(SIG_BLOCK, &mask, NULL);

  sig_fd = signalfd(-1, &mask, 0);
  if (sig_fd < 0) {
    LOG_ERRNO("failed to create signal FD");
    goto out;
  }

  // Enforce a single instance per user and graphical session.
  bool already_running = false;
  ipc_fd = ipc_listen(&already_running);
  if (already_running) {
    LOG_INFO("another instance is already running; exiting");
    exit_code = EXIT_SUCCESS;
    goto out;
  }

  s_cfg = config_load();
  if (s_cfg == NULL) {
    LOG_ERR("failed to load the application configuraiton");
    goto out;
  }

  s_input = keyboard_create();
  if (s_input == NULL) {
    LOG_ERR("failed to create the input translator");
    goto out;
  }

  s_key_repeat = key_repeat_create();
  if (s_key_repeat == NULL) {
    LOG_ERR("failed to create the key repeat timer");
    goto out;
  }

  s_display = wl_display_connect(NULL);
  if (s_display == NULL) {
    LOG_ERR("failed to connect to wayland; no compositor running?");
    goto out;
  }

  s_registry = wl_display_get_registry(s_display);
  if (s_registry == NULL) {
    LOG_ERR("failed to get wayland registry");
    goto out;
  }

  wl_registry_add_listener(s_registry, &registry_listener, NULL);
  wl_display_roundtrip(s_display);

  if (s_compositor == NULL) {
    LOG_ERR("no compositor");
    goto out;
  }
  if (s_shm == NULL) {
    LOG_ERR("no shared memory buffers interface");
    goto out;
  }
  if (s_layer_shell == NULL) {
    LOG_ERR("no layer shell interface");
    goto out;
  }

  s_cursor_theme = wl_cursor_theme_load(NULL, 24, s_shm);
  if (s_cursor_theme != NULL) {
    s_default_cursor = wl_cursor_theme_get_cursor(s_cursor_theme, "left_ptr");
    if (s_default_cursor != NULL) {
      s_cursor_surface = wl_compositor_create_surface(s_compositor);
    }
  }

  if (tll_length(s_outputs) > 0) {
    add_surface_to_output(get_primary_output());
  }

  wl_display_roundtrip(s_display);

  if (!s_have_argb8888) {
    LOG_ERR("shm: ARGB image format not available");
    goto out;
  }

  while (true) {
    wl_display_flush(s_display);

    struct pollfd fds[] = {
        {.fd = wl_display_get_fd(s_display), .events = POLLIN},
        {.fd = sig_fd, .events = POLLIN},
        {.fd = ipc_fd, .events = POLLIN},
        {.fd = s_cfg->watch.fd, .events = POLLIN},
        {.fd = key_repeat_get_fd(s_key_repeat), .events = POLLIN},
    };
    int ret = poll(fds, sizeof(fds) / sizeof(fds[0]), -1);

    if (ret < 0) {
      if (errno == EINTR) {
        continue;
      }

      LOG_ERRNO("failed to poll");
      break;
    }

    if (fds[0].revents & POLLHUP) {
      LOG_WARN("disconnected by compositor");
      break;
    }

    if (fds[0].revents & POLLIN) {
      if (wl_display_dispatch(s_display) < 0) {
        LOG_ERRNO("failed to dispatch Wayland events");
        break;
      }
    }

    if (fds[1].revents & POLLHUP) {
      abort();
    }

    if (fds[1].revents & POLLIN) {
      struct signalfd_siginfo info;
      ssize_t count = read(sig_fd, &info, sizeof(info));
      if (count < 0) {
        if (errno == EINTR) {
          continue;
        }

        LOG_ERRNO("failed to read from signal FD");
        break;
      }

      assert(count == sizeof(info));
      assert(info.ssi_signo == SIGINT || info.ssi_signo == SIGQUIT);

      LOG_INFO("goodbye");
      exit_code = EXIT_SUCCESS;
      break;
    }

    if (ipc_fd >= 0 && (fds[2].revents & POLLIN)) {
      // Drain any pending connections.
      char cmd[256];
      while (ipc_accept_command(ipc_fd, cmd, sizeof(cmd)) == 1) {
        if (strcmp(cmd, "focus-launch") == 0) {
          handle_focus_launch();
        } else if (cmd[0] != '\0') {
          LOG_WARN("ignoring unknown session command: %s", cmd);
        }
      }
    }

    if (fds[3].revents & POLLIN) {
      if (config_watch_triggered(s_cfg)) {
        LOG_INFO("user configuration modified: %s", s_cfg->watch.filename);

        // Reload the config and reconfigure the bar(s).
        config_reload(s_cfg);
        reconfigure_all_outputs();
      }
    }

    if (fds[4].revents & POLLIN) {
      handle_key_repeat();
    }
  }

out:
  ipc_shutdown(ipc_fd);

  if (sig_fd >= 0) {
    close(sig_fd);
  }

  tll_foreach(s_outputs, it) output_destroy(&it->item);
  tll_free(s_outputs);

  if (s_cursor_surface != NULL) {
    wl_surface_destroy(s_cursor_surface);
  }
  if (s_cursor_theme != NULL) {
    wl_cursor_theme_destroy(s_cursor_theme);
  }
  if (s_pointer != NULL) {
    wl_pointer_destroy(s_pointer);
  }
  if (s_keyboard != NULL) {
    wl_keyboard_destroy(s_keyboard);
  }
  key_repeat_destroy(s_key_repeat);
  s_key_repeat = NULL;
  keyboard_destroy(s_input);
  s_input = NULL;
  if (s_seat != NULL) {
    wl_seat_destroy(s_seat);
  }
  if (s_layer_shell != NULL) {
    zwlr_layer_shell_v1_destroy(s_layer_shell);
  }
  if (s_output_manager != NULL) {
    zwlr_output_manager_v1_destroy(s_output_manager);
  }
  if (s_shm != NULL) {
    wl_shm_destroy(s_shm);
  }
  if (s_compositor != NULL) {
    wl_compositor_destroy(s_compositor);
  }
  if (s_registry != NULL) {
    wl_registry_destroy(s_registry);
  }
  if (s_display != NULL) {
    wl_display_disconnect(s_display);
  }
  if (s_cfg != NULL) {
    config_destroy(s_cfg);
  }
  text_renderer_deinit();
  log_deinit();
  return exit_code;
}
