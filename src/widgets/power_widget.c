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

#include "power_widget.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdlib.h>

#include "../gfx/gfx.h"
#include "../gfx/icon_makers.h"

#define LOG_MODULE "power_widget"
#define LOG_ENABLE_DBG 0
#include "../log.h"

typedef struct {
  widget_t base;
  icon_t* icon;
} power_widget_t;

//-------------------------------------------------------------------------------------------------
// Configuration.
//-------------------------------------------------------------------------------------------------

#define ICON_HEIGHT_PERC 56  // Height of icons (% of bar height).

//-------------------------------------------------------------------------------------------------
// Graphics rendering logic.
//-------------------------------------------------------------------------------------------------

static void power_widget_refresh_icons(power_widget_t* self, int img_height) {
  if (self == NULL) {
    return;
  }

  // Icon height, in pixels.
  int icon_height = (img_height * ICON_HEIGHT_PERC + 50) / 100;

  // Re-generate icons if necessary.
  if (self->icon != NULL && self->icon->height != icon_height) {
    icon_destroy(self->icon);
  }
  if (self->icon == NULL) {
    self->icon = make_power_icon(icon_height, icon_height);
  }
}

//-------------------------------------------------------------------------------------------------
// Interface implementation.
//-------------------------------------------------------------------------------------------------

static void power_widget_destroy(widget_t* base) {
  power_widget_t* self = (power_widget_t*)base;
  if (self == NULL) {
    return;
  }

  icon_destroy(self->icon);

  free(self);

  LOG_INFO("power widget destroyed");
}

static bool power_widget_update(widget_t* base) {
  // The power widget does not have any state and thus never needs to be updated.
  // Note: The widget will still be drawn every time the bar is redrawn.
  (void)base;
  return false;
}

static bool power_widget_draw(widget_t* base, image_t* img, int x_pos) {
  power_widget_t* self = (power_widget_t*)base;

  self->base.x1 = self->base.x2 = -1;
  self->base.clickable = false;

  if (self == NULL || img == NULL) {
    return false;
  }

  // Re-generate icons if necessary (typically done on first call).
  power_widget_refresh_icons(self, img->height);

  // Update the visual rightmost position of the widget.
  self->base.x2 = x_pos;

  // Draw the icon.
  if (self->icon != NULL) {
    x_pos -= self->icon->width;
    int y_pos = (img->height - self->icon->height) / 2;
    gfx_draw_icon(img, x_pos, y_pos, self->icon, self->base.cfg->theme_color_fg);
  }

  // Update the visual leftmost position of the widget.
  self->base.x1 = x_pos;

  // This widget is clickable.
  self->base.clickable = true;

  return true;
}

//-------------------------------------------------------------------------------------------------
// Public API.
//-------------------------------------------------------------------------------------------------

widget_t* power_widget_create(const config_t* cfg,
                              text_renderer_t* txt,
                              enum widget_cluster_t cluster) {
  power_widget_t* self = (power_widget_t*)malloc(sizeof(power_widget_t));
  if (self == NULL) {
    return NULL;
  }
  *self = (power_widget_t){
      .base =
          (widget_t){
              .destroy = power_widget_destroy,
              .update = power_widget_update,
              .draw = power_widget_draw,
              .cfg = cfg,
              .txt = txt,
              .cluster = cluster,
          },
  };

  LOG_INFO("power widget created");

  return (widget_t*)self;
}
