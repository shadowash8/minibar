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

#include <osd/osd.h>

#include <alpha-modifier-v1.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <viewporter.h>
#include <wayland-client.h>
#include <wlr-layer-shell-unstable-v1.h>

#include <base/color.h>
#include <base/hash_utils.h>
#include <base/wake.h>
#include <config/config.h>
#include <gfx/gfx.h>
#include <gfx/icon_makers.h>
#include <gfx/image.h>
#include <gfx/mask.h>
#include <text/text_renderer.h>
#include <wayland/popup_frame.h>
#include <wayland/scale.h>
#include <wayland/shm.h>

#define LOG_MODULE "osd"
#define LOG_ENABLE_DBG 0
#include <base/log.h>

// Configuration.
#define OSD_DURATION_MS 1500  // How long the OSD is shown after a change.
#define OSD_WIDTH_EM 14       // Width, in units of the font size.
#define OSD_HEIGHT_EM 3       // Height, in units of the font size.
#define OSD_MARGIN_EM 2       // Distance from the bottom edge, in units of the font size.
#define OSD_FADE_OUT_MS 250   // Duration of the fade-out of the OSD.

struct osd_s {
  struct wl_compositor* compositor;
  struct zwlr_layer_shell_v1* layer_shell;
  struct wp_viewporter* viewporter;
  struct wl_shm* shm;
  const config_t* cfg;

  // What is shown.
  bool shown;
  uint64_t hide_at_ms;
  control_target_t target;
  int level;
  bool muted;

  struct wp_alpha_modifier_v1* alpha_modifier;
  struct wp_alpha_modifier_surface_v1* alpha_surface;
  bool fading;
  uint64_t fade_start_ms;

  // The surface (only while the OSD is shown).
  struct wl_output* output;
  text_renderer_t* txt;
  box_shadow_t* shadow;
  uint32_t theme_generation;
  int scale_120;
  struct wl_surface* surf;
  struct wp_viewport* viewport;
  struct zwlr_layer_surface_v1* layer;
  struct wl_callback* frame_callback;
  shm_pool_t* shm_pool;
  int pool_width;
  int pool_height;
  popup_frame_t frame;  // The content buffer size and the shadow around it.
  int logical_width;    // Requested logical surface width.
  int logical_height;   // Requested logical surface height.
  int margin;           // Requested margin from the bottom edge (buffer px).
  bool configured;
  int configured_width;      // Configured logical surface width.
  int configured_height;     // Configured logical surface height.
  uint64_t last_drawn_hash;  // Visual hash of the last drawn frame (0: never drawn).
};

//-------------------------------------------------------------------------------------------------
// Surface.
//-------------------------------------------------------------------------------------------------

static void osd_frame_done(void* data, struct wl_callback* cb, uint32_t time) {
  (void)time;
  osd_t* self = data;

  // The latest frame has been shown. The next update draws the OSD again if it has changed.
  wl_callback_destroy(cb);
  self->frame_callback = NULL;

  if (self->fading) {
    wake_at(0);
  }
}

static const struct wl_callback_listener osd_frame_listener = {
    .done = &osd_frame_done,
};

static void osd_layer_configure(void* data,
                                struct zwlr_layer_surface_v1* surface,
                                uint32_t serial,
                                uint32_t w,
                                uint32_t h) {
  osd_t* self = data;
  zwlr_layer_surface_v1_ack_configure(surface, serial);
  self->configured = true;
  self->configured_width = (int)w;
  self->configured_height = (int)h;
  popup_frame_set_logical_surface_size(&self->frame, (int)w, (int)h);

  // The acknowledgement is committed with the next buffer (see osd_render()).
  self->last_drawn_hash = 0;
}

static void osd_layer_closed(void* data, struct zwlr_layer_surface_v1* surface) {
  (void)surface;
  osd_t* self = data;
  self->configured = false;
}

static const struct zwlr_layer_surface_v1_listener osd_layer_listener = {
    .configure = &osd_layer_configure,
    .closed = &osd_layer_closed,
};

static void osd_destroy_surface(osd_t* self) {
  if (self->frame_callback != NULL) {
    wl_callback_destroy(self->frame_callback);
    self->frame_callback = NULL;
  }
  shm_pool_destroy(self->shm_pool);
  self->shm_pool = NULL;
  if (self->alpha_surface != NULL) {
    wp_alpha_modifier_surface_v1_destroy(self->alpha_surface);
    self->alpha_surface = NULL;
  }
  if (self->layer != NULL) {
    zwlr_layer_surface_v1_destroy(self->layer);
    self->layer = NULL;
  }
  if (self->viewport != NULL) {
    wp_viewport_destroy(self->viewport);
    self->viewport = NULL;
  }
  if (self->surf != NULL) {
    wl_surface_destroy(self->surf);
    self->surf = NULL;
  }
  self->configured = false;
  self->last_drawn_hash = 0;
}

static bool osd_create_surface(osd_t* self) {
  self->surf = wl_compositor_create_surface(self->compositor);
  if (self->surf == NULL) {
    return false;
  }
  self->viewport = wp_viewporter_get_viewport(self->viewporter, self->surf);
  if (self->viewport == NULL) {
    osd_destroy_surface(self);
    return false;
  }

  // The OSD never takes pointer input (an empty input region), so it can never be in the way.
  struct wl_region* region = wl_compositor_create_region(self->compositor);
  wl_surface_set_input_region(self->surf, region);
  wl_region_destroy(region);

  if (self->alpha_modifier != NULL) {
    self->alpha_surface = wp_alpha_modifier_v1_get_surface(self->alpha_modifier, self->surf);
    if (self->alpha_surface != NULL) {
      wp_alpha_modifier_surface_v1_set_multiplier(self->alpha_surface, UINT32_MAX);
    }
  }

  // The overlay layer shows the OSD over fullscreen windows too.
  self->layer = zwlr_layer_shell_v1_get_layer_surface(self->layer_shell,
                                                      self->surf,
                                                      self->output,
                                                      ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY,
                                                      "minibar-osd");
  if (self->layer == NULL) {
    osd_destroy_surface(self);
    return false;
  }
  zwlr_layer_surface_v1_set_anchor(self->layer, ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM);
  zwlr_layer_surface_v1_set_exclusive_zone(self->layer, -1);
  zwlr_layer_surface_v1_set_keyboard_interactivity(
      self->layer, ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_NONE);
  zwlr_layer_surface_v1_add_listener(self->layer, &osd_layer_listener, self);

  // The size and the position are set (and the surface is committed) by osd_place().
  popup_frame_init(&self->frame, self->shadow, GFX_CORNERS_ALL);
  popup_frame_set_scale(&self->frame, self->scale_120);
  self->frame.width = -1;
  self->frame.height = -1;
  self->margin = -1;
  return true;
}

// Request the size and the position of the surface (if they have changed). The surface includes the
// shadow, while the OSD content keeps the requested geometry.
static void osd_place(osd_t* self, int width, int height, int margin) {
  const int scale_120 = wayland_scale_normalize(self->scale_120);
  popup_frame_set_scale(&self->frame, scale_120);
  int logical_w = 0;
  int logical_h = 0;
  if (!popup_frame_set_content_size_aligned(&self->frame, width, height, &logical_w, &logical_h) &&
      self->margin == margin) {
    return;
  }
  self->margin = margin;
  self->logical_width = logical_w;
  self->logical_height = logical_h;
  zwlr_layer_surface_v1_set_size(self->layer, (uint32_t)logical_w, (uint32_t)logical_h);

  // Move the surface closer to the bar by the width of the shadow on that edge.
  const int surface_margin = wayland_scale_to_logical(margin - self->frame.bottom, scale_120);
  zwlr_layer_surface_v1_set_margin(self->layer, 0, 0, surface_margin, 0);
  wl_surface_commit(self->surf);
}

//-------------------------------------------------------------------------------------------------
// Drawing.
//-------------------------------------------------------------------------------------------------

// Make the icon for what is shown.
static mask_t* osd_make_icon(const osd_t* self, int size) {
  const icon_style_t style = self->muted ? ICON_STYLE_OFF : ICON_STYLE_ACTIVE;
  switch (self->target) {
    case CONTROL_TARGET_VOLUME: {
      int waves = 3;
      if (self->muted || self->level <= 0) {
        waves = 0;
      } else if (self->level <= 33) {
        waves = 1;
      } else if (self->level <= 66) {
        waves = 2;
      }
      return make_speaker_icon((size * 65) / 56, size, waves, style);
    }
    case CONTROL_TARGET_MIC:
      return make_microphone_icon(size, size, style);
    case CONTROL_TARGET_BRIGHTNESS: {
      int level = 2;
      if (self->level < 33) {
        level = 0;
      } else if (self->level < 67) {
        level = 1;
      }
      return make_brightness_icon(size, size, level);
    }
  }
  return NULL;
}

static uint64_t osd_visual_hash(const osd_t* self) {
  uint64_t h = hash_combine_int(0, self->target);
  h = hash_combine_int(h, self->level);
  h = hash_combine_bool(h, self->muted);
  h = hash_combine_int(h, self->configured_width);
  h = hash_combine_int(h, self->configured_height);
  h = hash_combine_int(h, self->theme_generation);
  return h | 1U;  // Never 0, which means "never drawn".
}

// Get the current alpha modifier multiplier for the OSD fade (UINT32_MAX is fully opaque).
static uint32_t osd_alpha_factor(osd_t* self, uint64_t now_ms) {
  if (!self->fading) {
    return UINT32_MAX;
  }
  const uint64_t elapsed = now_ms - self->fade_start_ms;
  const float level = (elapsed >= (uint64_t)OSD_FADE_OUT_MS)
                          ? 0.0F
                          : 1.0F - ((float)elapsed / (float)OSD_FADE_OUT_MS);
  return (uint32_t)(level * (float)UINT32_MAX);
}

static void osd_start_fade(osd_t* self) {
  self->fading = true;
  self->fade_start_ms = self->hide_at_ms;
}

// Draw the OSD if it has changed. Drawing is paced by frame callbacks, which are only requested
// when a new buffer is committed.
static void osd_render(osd_t* self) {
  if (!self->configured || self->frame_callback != NULL ||
      self->configured_width != self->logical_width ||
      self->configured_height != self->logical_height) {
    return;
  }
  const uint64_t hash = osd_visual_hash(self);
  if (hash == self->last_drawn_hash) {
    return;
  }

  const int width = self->frame.width;
  const int height = self->frame.height;
  const int buf_width = self->frame.surface_width;
  const int buf_height = self->frame.surface_height;
  if (self->shm_pool == NULL || self->pool_width != buf_width || self->pool_height != buf_height) {
    shm_pool_destroy(self->shm_pool);
    self->shm_pool = shm_pool_create(self->shm, buf_width, buf_height);
    self->pool_width = buf_width;
    self->pool_height = buf_height;
  }
  shm_buffer_t* buf = shm_pool_acquire(self->shm_pool, (uintptr_t)self);
  if (buf == NULL) {
    // No free buffer: try again on the next update (e.g. when the compositor releases a buffer).
    return;
  }

  const config_t* cfg = self->cfg;
  const color_t color_dim = color_mean(cfg->popup_color_fg, cfg->popup_color_bg_bottom);
  const color_t color_fg = self->muted ? color_dim : cfg->popup_color_fg;
  const color_t color_track = color_mean(color_dim, cfg->popup_color_bg_bottom);

  // Render the OSD into the content area.
  image_t view = popup_frame_content(&self->frame, buf->img);

  gfx_fill_vertical_gradient(&view, cfg->popup_color_bg_top, cfg->popup_color_bg_bottom);

  // Layout: the icon, the level bar and the level (in percent), on one row.
  const int font_size = text_renderer_font_size(self->txt);
  const int pad = font_size;
  const int gap = (font_size * 2) / 3;
  const int icon_size = (font_size * 3) / 2;

  // The icon.
  int x = pad;
  mask_t* icon = osd_make_icon(self, icon_size);
  if (icon != NULL) {
    gfx_draw_mask(&view, x, (height - icon->height) / 2, icon, cfg->popup_color_fg);
    x += icon->width + gap;
    mask_destroy(icon);
  }

  // The level, right aligned in room for the widest level.
  char level_str[16];
  (void)snprintf(level_str, sizeof(level_str), "%d%%", self->level);
  const int level_right = width - pad;
  const int level_w = text_renderer_measure_string(self->txt, "100%");
  text_renderer_draw_string(self->txt,
                            &view,
                            level_str,
                            level_right,
                            ((height * 4) + (font_size * 3)) / 8,
                            color_fg,
                            TEXT_ANCHOR_RIGHT,
                            NULL,
                            NULL);

  // The level bar.
  const int bar_w = level_right - level_w - gap - x;
  const int bar_h = font_size / 4 > 3 ? font_size / 4 : 3;
  const int bar_y = (height - bar_h) / 2;
  if (bar_w > 0) {
    const int fill_w = ((bar_w * self->level) + 50) / 100;
    gfx_blend_rect(&view, x, bar_y, bar_w, bar_h, color_track);
    gfx_blend_rect(&view, x, bar_y, fill_w, bar_h, color_fg);
  }

  popup_frame_finish(&self->frame, buf->img);

  self->frame_callback = wl_surface_frame(self->surf);
  wl_callback_add_listener(self->frame_callback, &osd_frame_listener, self);
  if (self->viewport != NULL && self->configured_width > 0 && self->configured_height > 0) {
    wp_viewport_set_destination(self->viewport, self->configured_width, self->configured_height);
  }
  wl_surface_attach(self->surf, buf->wl_buf, 0, 0);
  wl_surface_damage_buffer(self->surf, 0, 0, buf_width, buf_height);
  wl_surface_commit(self->surf);
  self->last_drawn_hash = hash;
}

//-------------------------------------------------------------------------------------------------
// Public API.
//-------------------------------------------------------------------------------------------------

osd_t* osd_create(struct wl_compositor* compositor,
                  struct zwlr_layer_shell_v1* layer_shell,
                  struct wp_viewporter* viewporter,
                  struct wl_shm* shm,
                  const config_t* cfg,
                  box_shadow_t* shadow) {
  if (compositor == NULL || layer_shell == NULL || viewporter == NULL || shm == NULL ||
      cfg == NULL) {
    return NULL;
  }
  osd_t* self = calloc(1, sizeof(osd_t));
  if (self == NULL) {
    return NULL;
  }
  self->compositor = compositor;
  self->layer_shell = layer_shell;
  self->viewporter = viewporter;
  self->shm = shm;
  self->cfg = cfg;
  self->shadow = shadow;
  self->scale_120 = WAYLAND_SCALE_UNIT;
  return self;
}

void osd_destroy(osd_t* self) {
  if (self == NULL) {
    return;
  }
  osd_destroy_surface(self);
  free(self);
}

void osd_set_alpha_modifier(osd_t* self, struct wp_alpha_modifier_v1* alpha_modifier) {
  if (self == NULL) {
    return;
  }
  self->alpha_modifier = alpha_modifier;
  if (self->surf != NULL && self->alpha_surface == NULL && alpha_modifier != NULL) {
    self->alpha_surface = wp_alpha_modifier_v1_get_surface(self->alpha_modifier, self->surf);
    if (self->alpha_surface != NULL) {
      wp_alpha_modifier_surface_v1_set_multiplier(self->alpha_surface, UINT32_MAX);
    }
  }
}

void osd_show(osd_t* self, control_target_t target, int level, bool muted, uint64_t now_ms) {
  if (self == NULL) {
    return;
  }
  if (self->fading) {
    self->fading = false;
    if (self->alpha_surface != NULL) {
      wp_alpha_modifier_surface_v1_set_multiplier(self->alpha_surface, UINT32_MAX);
    }
    if (self->surf != NULL) {
      wl_surface_commit(self->surf);
    }
  }
  self->shown = true;
  self->hide_at_ms = now_ms + OSD_DURATION_MS;
  self->target = target;
  if (level < 0) {
    level = 0;
  } else if (level > 100) {
    level = 100;
  }
  self->level = level;
  self->muted = muted;
}

void osd_update(osd_t* self,
                struct wl_output* output,
                text_renderer_t* txt,
                uint32_t theme_generation,
                int scale_120,
                uint64_t now_ms) {
  if (self == NULL) {
    return;
  }
  scale_120 = wayland_scale_normalize(scale_120);

  // Hide the OSD when its time is up (or when there is nowhere to show it). If the compositor
  // supports the alpha modifier, fade to fully transparent instead of destroying the surface.
  if (self->shown && (now_ms >= self->hide_at_ms || output == NULL || txt == NULL)) {
    if (self->alpha_surface != NULL && !self->fading) {
      osd_start_fade(self);
    }
    if (self->alpha_surface == NULL || output == NULL || txt == NULL) {
      self->fading = false;
      self->shown = false;
    }
  }
  if (!self->shown || output != self->output) {
    osd_destroy_surface(self);
    self->fading = false;
    self->output = output;
  }
  if (!self->shown) {
    return;
  }
  self->txt = txt;
  self->theme_generation = theme_generation;
  self->scale_120 = scale_120;

  if (self->surf == NULL && !osd_create_surface(self)) {
    self->shown = false;
    return;
  }
  const int font_size = text_renderer_font_size(txt);
  osd_place(self, font_size * OSD_WIDTH_EM, font_size * OSD_HEIGHT_EM, font_size * OSD_MARGIN_EM);
  osd_render(self);

  if (self->fading) {
    const uint32_t factor = osd_alpha_factor(self, now_ms);
    if (factor > 0) {
      if (self->frame_callback == NULL) {
        wp_alpha_modifier_surface_v1_set_multiplier(self->alpha_surface, factor);
        self->frame_callback = wl_surface_frame(self->surf);
        wl_callback_add_listener(self->frame_callback, &osd_frame_listener, self);
        wl_surface_commit(self->surf);
      }
      wake_at(self->fade_start_ms + (uint64_t)OSD_FADE_OUT_MS);
      return;
    }

    // The fade is done, so hide the OSD.
    self->fading = false;
    self->shown = false;
    return;
  }

  // Hide the OSD when its time is up.
  wake_at(self->hide_at_ms);
}
