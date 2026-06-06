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

#include "bar.h"

#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

#include "gfx/gfx.h"
#include "gfx/text_renderer.h"

#include "widgets/battery_widget.h"
#include "widgets/clock_widget.h"
#include "widgets/network_widget.h"
#include "widgets/power_widget.h"

#define LOG_MODULE "bar"
#define LOG_ENABLE_DBG 0
#include "log.h"

struct bar_s {
  const config_t* cfg;   // Application configuration.
  int unscaled_height;   // Unscaled bar height (from configuration).
  int scale;             // The scale factor.
  int width;             // Scaled bar width.
  int height;            // Scaled bar height.
  widget_t* clock;       // The clock widget.
  widget_t* power;       // The power widget.
  widget_t* battery;     // The battery widget.
  widget_t* network;     // The network widget.
  text_renderer_t* txt;  // FreeType text renderer.
  int font_size;         // Size of the font.
};

// Horizontal spacing between adjacent widgets, in percent of the bar height.
#define WIDGET_SPACING_PERC 25

//-------------------------------------------------------------------------------------------------
// Private functions.
//-------------------------------------------------------------------------------------------------

void bar_refresh_font(bar_t* self) {
  if (self == NULL) {
    return;
  }

  // Calculate a suitable font size.
  int font_size = ((self->height * 14) + 16) / 32;
  if (font_size < 6) {
    font_size = 6;
  }
  if (font_size != self->font_size) {
    self->font_size = font_size;
    text_renderer_destroy(self->txt);
    self->txt = text_renderer_create(self->cfg->theme_font, self->font_size);
    if (self->txt == NULL) {
      LOG_WARN("failed to create text renderer");
      return;
    }

    // Recreate the widgets (they need the correct text renderer instance).
    if (self->clock != NULL) {
      self->clock->destroy(self->clock);
    }
    self->clock = clock_widget_create(self->cfg, self->txt);

    if (self->power != NULL) {
      self->power->destroy(self->power);
    }
    self->power = power_widget_create(self->cfg, self->txt);

    if (self->battery != NULL) {
      self->battery->destroy(self->battery);
    }
    self->battery = battery_widget_create(self->cfg, self->txt);

    if (self->network != NULL) {
      self->network->destroy(self->network);
    }
    self->network = network_widget_create(self->cfg, self->txt);
  }
}

//-------------------------------------------------------------------------------------------------
// Public API.
//-------------------------------------------------------------------------------------------------

bar_t* bar_create(const config_t* cfg) {
  if (cfg == NULL) {
    LOG_ERR("no configuration specified");
    return NULL;
  }

  bar_t* self = (bar_t*)malloc(sizeof(*self));
  if (self == NULL) {
    goto err;
  }

  *self = (bar_t){
      .cfg = cfg,
      .unscaled_height = cfg->theme_height,
      .scale = -1,
      .width = -1,
      .height = -1,
      .font_size = -1,
  };

  return self;

err:
  free(self);
  return NULL;
}

void bar_destroy(bar_t* self) {
  if (self == NULL) {
    return;
  }

  if (self->clock != NULL) {
    self->clock->destroy(self->clock);
  }
  if (self->power != NULL) {
    self->power->destroy(self->power);
  }
  if (self->battery != NULL) {
    self->battery->destroy(self->battery);
  }
  if (self->network != NULL) {
    self->network->destroy(self->network);
  }

  text_renderer_destroy(self->txt);
  free(self);
}

int bar_unscaled_height(bar_t* self) {
  if (self == NULL) {
    return 0;
  }

  return self->unscaled_height;
}

bool bar_check_dirty(bar_t* self, int width, int height, int scale) {
  if (self == NULL) {
    return false;
  }

  bool need_redraw = false;

  // If dimensions have changed, refresh the font and force a redraw.
  if (self->width != width || self->height != height || self->scale != scale) {
    self->width = width;
    self->height = height;
    self->scale = scale;
    bar_refresh_font(self);
    need_redraw = true;
  }

  // Update widget state; check if any widget needs to be redrawn.
  if (self->clock != NULL) {
    need_redraw |= self->clock->update(self->clock);
  }
  if (self->power != NULL) {
    need_redraw |= self->power->update(self->power);
  }
  if (self->battery != NULL) {
    need_redraw |= self->battery->update(self->battery);
  }
  if (self->network != NULL) {
    need_redraw |= self->network->update(self->network);
  }

  return need_redraw;
}

void bar_draw(bar_t* self, image_t* img) {
  if (self == NULL || img == NULL) {
    return;
  }

  // Calculate the widget spacing in pixels.
  const int widget_spacing = (img->height * WIDGET_SPACING_PERC + 50) / 100;

  // Clear the background.
  gfx_fill_vertical_gradient(img, self->cfg->theme_color_bg1, self->cfg->theme_color_bg2);

  // Draw the clock widget (centered).
  if (self->clock != NULL) {
    int x_pos = self->width / 2;
    self->clock->draw(self->clock, img, x_pos);
  }

  // Draw the rightmost widgets (right to left).
  int x_pos = self->width - widget_spacing;
  if (self->power != NULL) {
    if (self->power->draw(self->power, img, x_pos)) {
      x_pos = self->power->x1 - widget_spacing;
    }
  }
  if (self->battery != NULL) {
    if (self->battery->draw(self->battery, img, x_pos)) {
      x_pos = self->battery->x1 - widget_spacing;
    }
  }
  if (self->network != NULL) {
    if (self->network->draw(self->network, img, x_pos)) {
      x_pos = self->network->x1 - widget_spacing;
    }
  }
}
