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

#include <banner/banner.h>

#include <alpha-modifier-v1.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <viewporter.h>
#include <wayland-client.h>
#include <wlr-layer-shell-unstable-v1.h>

#include <base/color.h>
#include <base/hash_utils.h>
#include <base/wake.h>
#include <config/config.h>
#include <gfx/gfx.h>
#include <gfx/image.h>
#include <notify/notify_store.h>
#include <text/text_renderer.h>
#include <ui/notify_card.h>
#include <wayland/popup_frame.h>
#include <wayland/scale.h>
#include <wayland/shm.h>

#define LOG_MODULE "banner"
#define LOG_ENABLE_DBG 0
#include <base/log.h>

// Configuration.
#define MAX_BANNERS NOTIFY_STORE_MAX_POPUPS
#define BANNER_WIDTH_EM 24      // Banner width, in units of the font size.
#define BANNER_BODY_LINES 3     // Maximum number of body lines in a banner.
#define HOVER_GRACE_MS 1500     // Time that a banner stays after the pointer has left the banners.
#define BANNER_FADE_OUT_MS 250  // Duration of the fade-out of a banner.

typedef struct banners_s banners_t;

typedef struct {
  banners_t* owner;
  uint32_t id;           // Notification id.
  uint32_t revision;     // Notification revision (see notify_entry_t).
  uint64_t deadline_ms;  // When the popup ends (0: never).

  struct wl_surface* surf;
  struct wp_viewport* viewport;
  struct zwlr_layer_surface_v1* layer;
  struct wl_callback* frame_callback;
  shm_pool_t* shm_pool;
  int pool_width;
  int pool_height;

  popup_frame_t frame;  // The content buffer size and the shadow around it.
  int measured_width;   // Measured content width before viewport alignment.
  int measured_height;  // Measured content height before viewport alignment.
  int logical_width;    // Requested logical surface width.
  int logical_height;   // Requested logical surface height.
  int margin;           // Requested margin from the bar edge of the output (buffer px).
  bool configured;
  int configured_width;      // Configured logical surface width.
  int configured_height;     // Configured logical surface height.
  bool measured;             // true when the height is measured for the current revision.
  uint64_t last_drawn_hash;  // Visual hash of the last drawn frame (0: never drawn).
  struct wp_alpha_modifier_surface_v1* alpha_surface;
  bool fading;
  uint64_t fade_start_ms;
} banner_t;

struct banners_s {
  struct wl_compositor* compositor;
  struct zwlr_layer_shell_v1* layer_shell;
  struct wp_viewporter* viewporter;
  struct wl_shm* shm;
  const config_t* cfg;
  notify_store_t* store;

  struct wl_output* output;
  text_renderer_t* txt;
  box_shadow_t* shadow;
  uint32_t theme_generation;
  int scale_120;

  struct wp_alpha_modifier_v1* alpha_modifier;
  banner_t* banners[MAX_BANNERS];  // Newest first.
  int count;

  struct wl_surface* hover_surface;  // The banner surface under the pointer (NULL if none).
  int mouse_x;
  int mouse_y;
};

//-------------------------------------------------------------------------------------------------
// Helpers.
//-------------------------------------------------------------------------------------------------

static const notify_entry_t* find_popup(const notify_store_t* store, uint32_t id) {
  for (int k = 0; k < MAX_BANNERS; ++k) {
    const notify_entry_t* entry = notify_store_get_popup(store, k);
    if (entry == NULL) {
      break;
    }
    if (entry->id == id) {
      return entry;
    }
  }
  return NULL;
}

static notify_card_t make_card(const notify_entry_t* entry) {
  return (notify_card_t){
      .app_name = entry->app_name,
      .summary = entry->summary,
      .body = entry->body,
      .time = entry->time,
      .critical = entry->urgency == NOTIFY_URGENCY_CRITICAL,
  };
}

static bool is_bottom(const banners_t* self) {
  return self->cfg->bar_position == BAR_POSITION_BOTTOM;
}

static bool banner_is_hovered(const banner_t* banner) {
  return banner->surf != NULL && banner->surf == banner->owner->hover_surface;
}

// The state of the close button: 0 (hidden), 1 (shown) or 2 (hovered).
static int banner_close_button(const banner_t* banner) {
  if (!banner_is_hovered(banner)) {
    return 0;
  }
  const banners_t* self = banner->owner;
  return notify_card_hits_close(self->txt, banner->frame.width, self->mouse_x, self->mouse_y) ? 2
                                                                                              : 1;
}

// The popup duration of a notification, in milliseconds (0: the popup never ends).
static uint64_t popup_duration_ms(const banners_t* self, const notify_entry_t* entry) {
  if (entry->urgency == NOTIFY_URGENCY_CRITICAL) {
    return 0;
  }
  if (entry->timeout_ms >= 0) {
    return (uint64_t)entry->timeout_ms;
  }
  const int timeout_s = self->cfg->notifications_banner_timeout;
  return timeout_s > 0 ? (uint64_t)timeout_s * 1000U : 0;
}

//-------------------------------------------------------------------------------------------------
// Banner surfaces.
//-------------------------------------------------------------------------------------------------

static void banner_frame_done(void* data, struct wl_callback* cb, uint32_t time) {
  (void)time;
  banner_t* banner = data;

  // The latest frame has been shown. The next update draws the banner again if it has changed.
  wl_callback_destroy(cb);
  banner->frame_callback = NULL;

  if (banner->fading) {
    wake_at(0);
  }
}

static const struct wl_callback_listener banner_frame_listener = {
    .done = &banner_frame_done,
};

static void banner_layer_configure(void* data,
                                   struct zwlr_layer_surface_v1* surface,
                                   uint32_t serial,
                                   uint32_t w,
                                   uint32_t h) {
  banner_t* banner = data;
  zwlr_layer_surface_v1_ack_configure(surface, serial);
  banner->configured = true;
  banner->configured_width = (int)w;
  banner->configured_height = (int)h;
  popup_frame_set_logical_surface_size(&banner->frame, (int)w, (int)h);
  popup_frame_set_input_region(
      &banner->frame, banner->owner->compositor, banner->surf, !banner->fading);

  // The acknowledgement is committed with the next buffer (see banner_render()).
  banner->last_drawn_hash = 0;
}

static void banner_layer_closed(void* data, struct zwlr_layer_surface_v1* surface) {
  (void)surface;
  banner_t* banner = data;
  banner->configured = false;
}

static const struct zwlr_layer_surface_v1_listener banner_layer_listener = {
    .configure = &banner_layer_configure,
    .closed = &banner_layer_closed,
};

static void banner_destroy(banner_t* banner) {
  if (banner == NULL) {
    return;
  }
  if (banner->owner->hover_surface == banner->surf) {
    banner->owner->hover_surface = NULL;
  }
  if (banner->frame_callback != NULL) {
    wl_callback_destroy(banner->frame_callback);
  }
  if (banner->alpha_surface != NULL) {
    wp_alpha_modifier_surface_v1_destroy(banner->alpha_surface);
    banner->alpha_surface = NULL;
  }
  shm_pool_destroy(banner->shm_pool);
  if (banner->layer != NULL) {
    zwlr_layer_surface_v1_destroy(banner->layer);
  }
  if (banner->viewport != NULL) {
    wp_viewport_destroy(banner->viewport);
  }
  if (banner->surf != NULL) {
    wl_surface_destroy(banner->surf);
  }
  free(banner);
}

static banner_t* banner_create(banners_t* self, uint32_t id) {
  banner_t* banner = calloc(1, sizeof(banner_t));
  if (banner == NULL) {
    return NULL;
  }
  banner->owner = self;
  banner->id = id;

  banner->surf = wl_compositor_create_surface(self->compositor);
  if (banner->surf == NULL) {
    free(banner);
    return NULL;
  }
  banner->viewport = wp_viewporter_get_viewport(self->viewporter, banner->surf);
  if (banner->viewport == NULL) {
    banner_destroy(banner);
    return NULL;
  }
  if (self->alpha_modifier != NULL) {
    banner->alpha_surface = wp_alpha_modifier_v1_get_surface(self->alpha_modifier, banner->surf);
    if (banner->alpha_surface != NULL) {
      wp_alpha_modifier_surface_v1_set_multiplier(banner->alpha_surface, UINT32_MAX);
    }
  }
  banner->layer = zwlr_layer_shell_v1_get_layer_surface(self->layer_shell,
                                                        banner->surf,
                                                        self->output,
                                                        ZWLR_LAYER_SHELL_V1_LAYER_TOP,
                                                        "minibar-notification");
  if (banner->layer == NULL) {
    banner_destroy(banner);
    return NULL;
  }

  // The banners are stacked next to the bar, centered horizontally (the compositor keeps them
  // clear of the bar's exclusive zone). They never take keyboard focus.
  zwlr_layer_surface_v1_set_anchor(
      banner->layer,
      is_bottom(self) ? ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM : ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP);
  zwlr_layer_surface_v1_set_exclusive_zone(banner->layer, 0);
  zwlr_layer_surface_v1_set_keyboard_interactivity(
      banner->layer, ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_NONE);
  zwlr_layer_surface_v1_add_listener(banner->layer, &banner_layer_listener, banner);

  // The size and the position are set (and the surface is committed) by the layout.
  popup_frame_init(&banner->frame, self->shadow, GFX_CORNERS_ALL);
  popup_frame_set_scale(&banner->frame, self->scale_120);
  banner->frame.width = -1;
  banner->frame.height = -1;
  banner->margin = -1;
  return banner;
}

// Request the size and the position of a banner (if they have changed). The surface includes the
// shadow, while the banner content keeps the requested geometry.
static void banner_place(banner_t* banner, int width, int height, int margin) {
  const int scale_120 = wayland_scale_normalize(banner->owner->scale_120);
  popup_frame_set_scale(&banner->frame, scale_120);
  int logical_w = 0;
  int logical_h = 0;
  if (!popup_frame_set_content_size_aligned(
          &banner->frame, width, height, &logical_w, &logical_h) &&
      banner->margin == margin) {
    return;
  }
  banner->margin = margin;
  banner->logical_width = logical_w;
  banner->logical_height = logical_h;
  zwlr_layer_surface_v1_set_size(banner->layer, (uint32_t)logical_w, (uint32_t)logical_h);

  // Move the surface closer to the bar by the width of the shadow on that edge.
  const int bar_side_shadow = is_bottom(banner->owner) ? banner->frame.bottom : banner->frame.top;
  const int surface_margin = wayland_scale_to_logical(margin - bar_side_shadow, scale_120);
  if (is_bottom(banner->owner)) {
    zwlr_layer_surface_v1_set_margin(banner->layer, 0, 0, surface_margin, 0);
  } else {
    zwlr_layer_surface_v1_set_margin(banner->layer, surface_margin, 0, 0, 0);
  }
  wl_surface_commit(banner->surf);
}

static uint64_t banner_visual_hash(const banner_t* banner) {
  uint64_t h = hash_combine_int(0, banner->revision);
  h = hash_combine_int(h, banner->configured_width);
  h = hash_combine_int(h, banner->configured_height);
  h = hash_combine_int(h, banner->owner->theme_generation);
  h = hash_combine_int(h, banner_close_button(banner));
  return h | 1U;  // Never 0, which means "never drawn".
}

// Draw a banner if it has changed. Drawing is paced by frame callbacks, which are only requested
// when a new buffer is committed.
static void banner_render(banner_t* banner, const notify_entry_t* entry) {
  banners_t* self = banner->owner;
  if (!banner->configured || banner->frame_callback != NULL ||
      banner->configured_width != banner->logical_width ||
      banner->configured_height != banner->logical_height) {
    return;
  }
  const uint64_t hash = banner_visual_hash(banner);
  if (hash == banner->last_drawn_hash) {
    return;
  }

  const int width = banner->frame.width;
  const int buf_width = banner->frame.surface_width;
  const int buf_height = banner->frame.surface_height;
  if (banner->shm_pool == NULL || banner->pool_width != buf_width ||
      banner->pool_height != buf_height) {
    shm_pool_destroy(banner->shm_pool);
    banner->shm_pool = shm_pool_create(self->shm, buf_width, buf_height);
    banner->pool_width = buf_width;
    banner->pool_height = buf_height;
  }
  shm_buffer_t* buf = shm_pool_acquire(banner->shm_pool, (uintptr_t)banner);
  if (buf == NULL) {
    // No free buffer: try again on the next update (e.g. when the compositor releases a buffer).
    return;
  }

  const config_t* cfg = self->cfg;

  // Render the banner into the content area.
  image_t view = popup_frame_content(&banner->frame, buf->img);

  gfx_fill_vertical_gradient(&view, cfg->popup_color_bg_top, cfg->popup_color_bg_bottom);
  const notify_card_t card = make_card(entry);
  const notify_card_colors_t colors = {
      .fg = cfg->popup_color_fg,
      .dim = color_mean(cfg->popup_color_fg, cfg->popup_color_bg_bottom),
      .focus = cfg->popup_color_focus,
      .accent = cfg->notifications_color_critical,
  };
  notify_card_draw(self->txt,
                   &view,
                   &card,
                   0,
                   0,
                   width,
                   BANNER_BODY_LINES,
                   &colors,
                   banner_close_button(banner));
  popup_frame_finish(&banner->frame, buf->img);

  banner->frame_callback = wl_surface_frame(banner->surf);
  wl_callback_add_listener(banner->frame_callback, &banner_frame_listener, banner);
  if (banner->viewport != NULL && banner->configured_width > 0 && banner->configured_height > 0) {
    wp_viewport_set_destination(
        banner->viewport, banner->configured_width, banner->configured_height);
  }
  wl_surface_attach(banner->surf, buf->wl_buf, 0, 0);
  wl_surface_damage_buffer(banner->surf, 0, 0, buf_width, buf_height);
  wl_surface_commit(banner->surf);
  banner->last_drawn_hash = hash;
}

//-------------------------------------------------------------------------------------------------
// Public API.
//-------------------------------------------------------------------------------------------------

banners_t* banners_create(struct wl_compositor* compositor,
                          struct zwlr_layer_shell_v1* layer_shell,
                          struct wp_viewporter* viewporter,
                          struct wl_shm* shm,
                          const config_t* cfg,
                          box_shadow_t* shadow,
                          notify_store_t* store) {
  if (compositor == NULL || layer_shell == NULL || viewporter == NULL || shm == NULL ||
      cfg == NULL || store == NULL) {
    return NULL;
  }
  banners_t* self = calloc(1, sizeof(banners_t));
  if (self == NULL) {
    return NULL;
  }
  self->compositor = compositor;
  self->layer_shell = layer_shell;
  self->viewporter = viewporter;
  self->shm = shm;
  self->cfg = cfg;
  self->shadow = shadow;
  self->store = store;
  self->scale_120 = WAYLAND_SCALE_UNIT;
  return self;
}

void banners_set_alpha_modifier(banners_t* self, struct wp_alpha_modifier_v1* alpha_modifier) {
  if (self == NULL) {
    return;
  }
  self->alpha_modifier = alpha_modifier;
  for (int k = 0; k < self->count; ++k) {
    banner_t* banner = self->banners[k];
    if (banner == NULL) {
      continue;
    }
    if (banner->alpha_surface == NULL && alpha_modifier != NULL) {
      banner->alpha_surface = wp_alpha_modifier_v1_get_surface(alpha_modifier, banner->surf);
      if (banner->alpha_surface != NULL) {
        wp_alpha_modifier_surface_v1_set_multiplier(banner->alpha_surface, UINT32_MAX);
      }
    }
  }
}

static void banner_start_fade(banner_t* banner, uint64_t start_ms) {
  banner->fading = true;
  banner->fade_start_ms = start_ms;
}

static uint32_t banner_alpha_factor(banner_t* banner, uint64_t now_ms) {
  if (!banner->fading) {
    return UINT32_MAX;
  }
  const uint64_t elapsed = now_ms - banner->fade_start_ms;
  const float level = (elapsed >= (uint64_t)BANNER_FADE_OUT_MS)
                          ? 0.0F
                          : 1.0F - ((float)elapsed / (float)BANNER_FADE_OUT_MS);
  return (uint32_t)(level * (float)UINT32_MAX);
}

void banners_destroy(banners_t* self) {
  if (self == NULL) {
    return;
  }
  for (int k = 0; k < self->count; ++k) {
    banner_destroy(self->banners[k]);
  }
  free(self);
}

void banners_update(banners_t* self,
                    struct wl_output* output,
                    int output_width,
                    text_renderer_t* txt,
                    uint32_t theme_generation,
                    int scale_120,
                    uint64_t now_ms) {
  if (self == NULL) {
    return;
  }
  scale_120 = wayland_scale_normalize(scale_120);

  // The banners are recreated on a new output, and laid out again with a new theme.
  if (output != self->output) {
    for (int k = 0; k < self->count; ++k) {
      banner_destroy(self->banners[k]);
    }
    self->count = 0;
    self->output = output;
  }
  if (txt != self->txt || theme_generation != self->theme_generation ||
      scale_120 != self->scale_120) {
    self->txt = txt;
    self->theme_generation = theme_generation;
    self->scale_120 = scale_120;
    for (int k = 0; k < self->count; ++k) {
      self->banners[k]->measured = false;
      self->banners[k]->last_drawn_hash = 0;
    }
  }

  // While the pointer is over a banner, no popup ends.
  if (self->hover_surface != NULL) {
    for (int k = 0; k < self->count; ++k) {
      banner_t* banner = self->banners[k];
      if (banner->fading) {
        continue;
      }
      if (banner->deadline_ms != 0 && banner->deadline_ms < now_ms + HOVER_GRACE_MS) {
        banner->deadline_ms = now_ms + HOVER_GRACE_MS;
      }
    }
  }

  // Start fades for the popups whose time is up, or end them if there is no alpha modifier
  // available.
  for (int k = 0; k < self->count; ++k) {
    banner_t* banner = self->banners[k];
    if (banner == NULL) {
      continue;
    }
    if (banner->deadline_ms == 0 || now_ms < banner->deadline_ms) {
      continue;
    }
    if (banner->alpha_surface == NULL) {
      notify_store_end_popup(self->store, banner->id);
      banner->deadline_ms = 0;
      continue;
    }
    if (!banner->fading) {
      banner_start_fade(banner, banner->deadline_ms);
      if (self->hover_surface == banner->surf) {
        self->hover_surface = NULL;
      }
      popup_frame_set_input_region(&banner->frame, self->compositor, banner->surf, false);
    }
  }

  // End the popups that did not fade (or whose fade is done).
  for (int k = 0; k < self->count; ++k) {
    banner_t* banner = self->banners[k];
    if (banner == NULL) {
      continue;
    }
    if (banner->deadline_ms == 0 || banner->fading) {
      continue;
    }
    if (now_ms >= banner->deadline_ms) {
      notify_store_end_popup(self->store, banner->id);
      banner->deadline_ms = 0;
    }
  }

  // Follow the popups in the store: reuse the banners of popups that are still shown, and create
  // banners for new popups.
  banner_t* banners[MAX_BANNERS] = {0};
  int count = 0;
  if (output != NULL && txt != NULL) {
    for (int k = 0; k < MAX_BANNERS; ++k) {
      const notify_entry_t* entry = notify_store_get_popup(self->store, k);
      if (entry == NULL) {
        break;
      }
      banner_t* banner = NULL;
      for (int j = 0; j < self->count; ++j) {
        if (self->banners[j] != NULL && self->banners[j]->id == entry->id) {
          banner = self->banners[j];
          self->banners[j] = NULL;
          break;
        }
      }
      if (banner == NULL) {
        banner = banner_create(self, entry->id);
        if (banner == NULL) {
          continue;
        }
      }
      if (banner->revision != entry->revision) {
        // A new or replaced notification: (re)start its popup.
        if (banner->fading) {
          banner->fading = false;
          if (banner->alpha_surface != NULL) {
            wp_alpha_modifier_surface_v1_set_multiplier(banner->alpha_surface, UINT32_MAX);
          }
          popup_frame_set_input_region(&banner->frame, self->compositor, banner->surf, true);
        }
        banner->revision = entry->revision;
        banner->measured = false;
        const uint64_t duration = popup_duration_ms(self, entry);
        banner->deadline_ms = duration > 0 ? now_ms + duration : 0;
      }
      banners[count++] = banner;
    }
  }
  for (int j = 0; j < self->count; ++j) {
    banner_destroy(self->banners[j]);
  }
  for (int k = 0; k < count; ++k) {
    self->banners[k] = banners[k];
  }
  self->count = count;
  if (count == 0) {
    return;
  }

  // Lay out the banners: stacked next to the bar, newest first, with a gap between them.
  const int output_buf_width = wayland_scale_to_buffer(output_width, self->scale_120);
  const int font_size = text_renderer_font_size(txt);
  const int gap = font_size / 2;
  int width = font_size * BANNER_WIDTH_EM;
  if (output_buf_width > 0 && width > output_buf_width - (2 * gap)) {
    width = output_buf_width - (2 * gap);
  }
  int margin = gap;
  uint64_t next_deadline = 0;
  for (int k = 0; k < count; ++k) {
    banner_t* banner = self->banners[k];
    const notify_entry_t* entry = find_popup(self->store, banner->id);
    if (entry == NULL) {
      continue;
    }
    const notify_card_t card = make_card(entry);
    int height = banner->measured_height;
    if (!banner->measured || width != banner->measured_width) {
      height = notify_card_measure(txt, &card, width, BANNER_BODY_LINES);
      banner->measured_width = width;
      banner->measured_height = height;
      banner->measured = true;
    }
    banner_place(banner, width, height, margin);
    margin += height + gap;

    banner_render(banner, entry);

    if (banner->fading) {
      const uint32_t factor = banner_alpha_factor(banner, now_ms);
      if (factor > 0) {
        if (banner->frame_callback == NULL) {
          wp_alpha_modifier_surface_v1_set_multiplier(banner->alpha_surface, factor);
          banner->frame_callback = wl_surface_frame(banner->surf);
          wl_callback_add_listener(banner->frame_callback, &banner_frame_listener, banner);
          wl_surface_commit(banner->surf);
        }
        const uint64_t fade_end_ms = banner->fade_start_ms + (uint64_t)BANNER_FADE_OUT_MS;
        if (next_deadline == 0 || fade_end_ms < next_deadline) {
          next_deadline = fade_end_ms;
        }
      } else {
        // The fade is done, so end the popup.
        notify_store_end_popup(self->store, banner->id);
        banner->deadline_ms = 0;
        banner->fading = false;
      }
    }

    if (!banner->fading && banner->deadline_ms != 0 &&
        (next_deadline == 0 || banner->deadline_ms < next_deadline)) {
      next_deadline = banner->deadline_ms;
    }
  }

  // Wake up when the next popup ends.
  if (next_deadline != 0) {
    wake_at(next_deadline);
  }
}

static banner_t* banner_from_surface(const banners_t* self, const struct wl_surface* surface) {
  for (int k = 0; self != NULL && surface != NULL && k < self->count; ++k) {
    if (self->banners[k]->surf == surface) {
      return self->banners[k];
    }
  }
  return NULL;
}

// Set the pointer position from surface coordinates of a banner.
static void banners_set_mouse(banners_t* self, const banner_t* banner, int x, int y) {
  popup_frame_to_content(&banner->frame, &x, &y);
  self->mouse_x = x;
  self->mouse_y = y;
}

bool banners_owns_surface(const banners_t* self, const struct wl_surface* surface) {
  return banner_from_surface(self, surface) != NULL;
}

bool banners_has_pointer(const banners_t* self) {
  return self != NULL && self->hover_surface != NULL;
}

void banners_pointer_enter(banners_t* self, struct wl_surface* surface, double x, double y) {
  const banner_t* banner = banner_from_surface(self, surface);
  if (banner != NULL) {
    self->hover_surface = surface;
    const int bx = wayland_scale_double_to_buffer(x, self->scale_120);
    const int by = wayland_scale_double_to_buffer(y, self->scale_120);
    banners_set_mouse(self, banner, bx, by);
  }
}

void banners_pointer_leave(banners_t* self) {
  if (self != NULL) {
    self->hover_surface = NULL;
  }
}

void banners_pointer_move(banners_t* self, double x, double y) {
  const banner_t* banner = (self != NULL) ? banner_from_surface(self, self->hover_surface) : NULL;
  if (banner != NULL) {
    const int bx = wayland_scale_double_to_buffer(x, self->scale_120);
    const int by = wayland_scale_double_to_buffer(y, self->scale_120);
    banners_set_mouse(self, banner, bx, by);
  }
}

void banners_pointer_click(banners_t* self, enum mouse_button_t button, bool press) {
  if (self == NULL || !press || self->hover_surface == NULL) {
    return;
  }
  const banner_t* banner = NULL;
  for (int k = 0; k < self->count; ++k) {
    if (self->banners[k]->surf == self->hover_surface) {
      banner = self->banners[k];
    }
  }
  if (banner == NULL) {
    return;
  }

  // The banner disappears on the next update, since the notification is no longer a popup.
  const uint32_t id = banner->id;
  if (button == MOUSE_BTN_RIGHT ||
      (button == MOUSE_BTN_LEFT &&
       notify_card_hits_close(self->txt, banner->frame.width, self->mouse_x, self->mouse_y))) {
    (void)notify_store_remove(self->store, id, NOTIFY_CLOSE_DISMISSED);
  } else if (button == MOUSE_BTN_LEFT) {
    // A resident notification stays in the list, but its popup ends.
    notify_store_activate(self->store, id);
    notify_store_end_popup(self->store, id);
  }
}
