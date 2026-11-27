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

#include <widgets/brightness_widget.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include <base/hash_utils.h>
#include <base/time_utils.h>
#include <config/config.h>
#include <gfx/gfx.h>
#include <gfx/icon_makers.h>
#include <gfx/image.h>
#include <gfx/mask.h>
#include <system/brightness.h>
#include <text/text_renderer.h>
#include <ui/control.h>
#include <ui/menu_items.h>
#include <ui/widget.h>

#define LOG_MODULE "brightness_widget"
#define LOG_ENABLE_DBG 0
#include <base/log.h>

#define NUM_ICONS 3  // One icon per brightness level.

typedef struct {
  widget_t base;

  brightness_t* brightness;

  // The brightness that was reported last, to detect changes that were made elsewhere (which show
  // the OSD). Changes that are reported until quiet_until_ms after a change that was made here are
  // our own.
  int reported_percent;
  bool have_reported;
  uint64_t quiet_until_ms;

  mask_t* icons[NUM_ICONS];
  menu_items_t* menu_items;
} brightness_widget_t;

//-------------------------------------------------------------------------------------------------
// Configuration.
//-------------------------------------------------------------------------------------------------

#define ICON_HEIGHT_PERC 56   // Height of the icon (% of the image height).
#define ICON_SPACING_PERC 10  // Spacing between icon and text (% of the image height).
#define LOCAL_QUIET_MS 1500   // Time that brightness changes after a local change are ours (ms).

// Brightness percentage thresholds for the icon levels (see make_brightness_icon()).
#define BRIGHTNESS_LEVEL_LOW 33  // At or above this percentage the icon is half filled.
#define BRIGHTNESS_LEVEL_MID 67  // At or above this percentage the icon is fully filled.

// The range of the brightness slidder.
#define MIN_BRIGHTNESS_SLIDER_PERC 1    // Minimum brightness slider value (%).
#define MAX_BRIGHTNESS_SLIDER_PERC 100  // Maximum brightness slider value (%).

//-------------------------------------------------------------------------------------------------
// Helpers.
//-------------------------------------------------------------------------------------------------

static int brightness_widget_level(int percent) {
  if (percent < BRIGHTNESS_LEVEL_LOW) {
    return 0;
  }
  if (percent < BRIGHTNESS_LEVEL_MID) {
    return 1;
  }
  return 2;
}

static int brightness_widget_step(const brightness_widget_t* self) {
  const int step = self->base.cfg->brightness_step;
  return step < 1 ? 1 : step;
}

// The icons are made when they are first needed, and made again when the size of the bar changes.
static const mask_t* brightness_widget_get_icon(brightness_widget_t* self,
                                                int img_height,
                                                int level) {
  int size = ((img_height * ICON_HEIGHT_PERC) + 50) / 100;
  if (size < 2) {
    size = 2;
  }

  for (int i = 0; i < NUM_ICONS; ++i) {
    if (self->icons[i] != NULL && self->icons[i]->width != size) {
      mask_destroy(self->icons[i]);
      self->icons[i] = NULL;
    }
  }
  if (self->icons[level] == NULL) {
    self->icons[level] = make_brightness_icon(size, size, level);
  }
  return self->icons[level];
}

// Change the brightness from here (the changes that are reported meanwhile are our own).
static bool brightness_widget_set(brightness_widget_t* self, int percent) {
  self->quiet_until_ms = time_now_ms() + LOCAL_QUIET_MS;
  return brightness_set_percent(self->brightness, percent);
}

// Ask the bar to show the OSD.
static void brightness_widget_request_osd(brightness_widget_t* self, int percent) {
  self->base.osd_request = (widget_osd_request_t){
      .pending = true,
      .target = CONTROL_TARGET_BRIGHTNESS,
      .level = percent,
  };
}

//-------------------------------------------------------------------------------------------------
// Menu actions.
//-------------------------------------------------------------------------------------------------

static void brightness_widget_action_set_percent(widget_t* base, void* user_data, int percent) {
  (void)user_data;
  brightness_widget_t* self = (brightness_widget_t*)base;
  if (self == NULL) {
    return;
  }

  (void)brightness_widget_set(self, percent);
}

//-------------------------------------------------------------------------------------------------
// Interface implementation.
//-------------------------------------------------------------------------------------------------

static void brightness_widget_destroy(widget_t* base) {
  brightness_widget_t* self = (brightness_widget_t*)base;
  if (self == NULL) {
    return;
  }

  for (int i = 0; i < NUM_ICONS; ++i) {
    mask_destroy(self->icons[i]);
  }
  menu_items_destroy(self->menu_items);
  brightness_destroy(self->brightness);
  free(self);

  LOG_INFO("brightness widget destroyed");
}

static void brightness_widget_update(widget_t* base, uint64_t now_ms) {
  brightness_widget_t* self = (brightness_widget_t*)base;
  if (self == NULL) {
    return;
  }

  brightness_update(self->brightness, now_ms);

  // Show the OSD for changes that were made elsewhere (e.g. by another program or by the firmware),
  // but not for our own changes, nor when the brightness is first reported.
  const brightness_state_t* state = brightness_get_state(self->brightness);
  if (!state->available) {
    self->have_reported = false;
    return;
  }
  if (self->have_reported && state->percent != self->reported_percent &&
      now_ms >= self->quiet_until_ms) {
    brightness_widget_request_osd(self, state->percent);
  }
  self->reported_percent = state->percent;
  self->have_reported = true;
}

static uint64_t brightness_widget_visual_hash(widget_t* base) {
  brightness_widget_t* self = (brightness_widget_t*)base;
  const brightness_state_t* state = brightness_get_state(self->brightness);
  uint64_t h = hash_combine_bool(0, state->available);
  if (!state->available) {
    return h;
  }
  h = hash_combine_bool(h, state->controllable);
  h = hash_combine_int(h, brightness_widget_level(state->percent));
  if (self->base.cfg->brightness_show_percent) {
    h = hash_combine_int(h, state->percent);
  }
  return h;
}

static bool brightness_widget_draw(widget_t* base, image_t* img, int x_pos) {
  brightness_widget_t* self = (brightness_widget_t*)base;

  if (self == NULL || img == NULL) {
    return false;
  }

  self->base.x1 = self->base.x2 = -1;
  self->base.has_menu = false;

  // Don't draw the widget if there is no backlight.
  const brightness_state_t* state = brightness_get_state(self->brightness);
  if (!state->available) {
    return false;
  }

  const uint32_t color = self->base.cfg->bar_color_fg;

  // Update the visual rightmost position of the widget.
  self->base.x2 = x_pos;

  // Draw the brightness text right-aligned at the provided x position.
  if (self->base.cfg->brightness_show_percent) {
    char level_str[16];
    snprintf(level_str, sizeof(level_str), "%d%%", state->percent);
    int y_pos = widget_text_base_y_pos((widget_t*)self, img);
    int left;
    text_renderer_draw_string(
        self->base.txt, img, level_str, x_pos, y_pos, color, TEXT_ANCHOR_RIGHT, &left, NULL);

    x_pos = left - ((img->height * ICON_SPACING_PERC + 50) / 100);
  }

  // Draw the sun icon to the left of the text.
  const mask_t* icon =
      brightness_widget_get_icon(self, img->height, brightness_widget_level(state->percent));
  if (icon != NULL) {
    x_pos -= icon->width;
    int y_pos = (img->height - icon->height) / 2;
    gfx_draw_mask(img, x_pos, y_pos, icon, color);
  }

  // Update the visual leftmost position of the widget.
  self->base.x1 = x_pos;
  self->base.has_menu = state->controllable;

  return true;
}

static void brightness_widget_on_scroll(widget_t* base, int steps) {
  brightness_widget_t* self = (brightness_widget_t*)base;
  if (self == NULL) {
    return;
  }

  // A change is reflected in the state at once, so that several scroll events add up.
  const brightness_state_t* state = brightness_get_state(self->brightness);
  if (!state->available || !state->controllable) {
    return;
  }
  (void)brightness_widget_set(self, state->percent + (steps * brightness_widget_step(self)));
}

static const menu_items_t* brightness_widget_get_menu_items(widget_t* base) {
  brightness_widget_t* self = (brightness_widget_t*)base;
  if (self == NULL) {
    return NULL;
  }
  const brightness_state_t* state = brightness_get_state(self->brightness);
  if (!state->available || !state->controllable) {
    return NULL;
  }

  // (Re)build the menu items on each call so that the slider follows the current brightness.
  if (self->menu_items == NULL) {
    self->menu_items = menu_items_create(1);
    if (self->menu_items == NULL) {
      return NULL;
    }
  } else {
    menu_items_clear(self->menu_items);
  }

  menu_items_append_slider(self->menu_items,
                           brightness_widget_action_set_percent,
                           NULL,
                           state->percent,
                           MIN_BRIGHTNESS_SLIDER_PERC,
                           MAX_BRIGHTNESS_SLIDER_PERC,
                           brightness_widget_step(self));

  return self->menu_items;
}

//-------------------------------------------------------------------------------------------------
// Public API.
//-------------------------------------------------------------------------------------------------

widget_t* brightness_widget_create(const config_t* cfg,
                                   text_renderer_t* txt,
                                   enum widget_cluster_t cluster) {
  brightness_widget_t* self = (brightness_widget_t*)calloc(1, sizeof(brightness_widget_t));
  if (self == NULL) {
    return NULL;
  }
  self->base = (widget_t){
      .destroy = brightness_widget_destroy,
      .update = brightness_widget_update,
      .draw = brightness_widget_draw,
      .visual_hash = brightness_widget_visual_hash,
      .get_menu_items = brightness_widget_get_menu_items,
      .on_scroll = brightness_widget_on_scroll,
      .cfg = cfg,
      .txt = txt,
      .cluster = cluster,
  };

  self->brightness = brightness_create();
  if (self->brightness == NULL) {
    free(self);
    return NULL;
  }

  LOG_INFO("brightness widget created");

  return (widget_t*)self;
}

bool brightness_widget_control(widget_t* widget, const control_t* control) {
  brightness_widget_t* self = (brightness_widget_t*)widget;
  if (self == NULL || control == NULL || control->target != CONTROL_TARGET_BRIGHTNESS) {
    return false;
  }
  const brightness_state_t* state = brightness_get_state(self->brightness);
  if (!state->available || !state->controllable) {
    return false;
  }

  // brightness_set_percent() keeps the brightness within the allowed range (at least 1 %).
  const int step = brightness_widget_step(self);
  int percent = state->percent;
  switch (control->op) {
    case CONTROL_OP_UP:
      percent += step;
      break;
    case CONTROL_OP_DOWN:
      percent -= step;
      break;
    case CONTROL_OP_ADJUST:
      percent += control->value;
      break;
    case CONTROL_OP_SET:
      percent = control->value;
      break;
    case CONTROL_OP_TOGGLE_MUTE:
      return false;
  }
  if (!brightness_widget_set(self, percent)) {
    return false;
  }

  // Show the result (also when nothing changed, e.g. at the highest brightness).
  brightness_widget_request_osd(self, brightness_get_state(self->brightness)->percent);
  return true;
}
