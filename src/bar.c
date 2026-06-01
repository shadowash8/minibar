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

#include "gfx.h"
#include "image.h"
#include "text.h"

#include "widgets/battery_widget.h"
#include "widgets/clock_widget.h"

#define LOG_MODULE "bar"
#define LOG_ENABLE_DBG 0
#include "log.h"

struct bar_s {
  const config_t* cfg;  // Application configuration.
  int unscaled_height;  // Unscaled bar height (from configuration).
  int scale;            // The scale factor.
  int width;            // Scaled bar width.
  int height;           // Scaled bar height.
  widget_t* clock;      // The clock widget.
  widget_t* battery;    // The battery widget.
  text_t* txt;          // FreeType text renderer.
  int font_size;        // Size of the font.
};

//-------------------------------------------------------------------------------------------------
// Private functions.
//-------------------------------------------------------------------------------------------------

void bar_refresh_font(bar_t* bar) {
  if (bar == NULL) {
    return;
  }

  // Calculate a suitable font size.
  int font_size = ((bar->height * 14) + 16) / 32;
  if (font_size < 6) {
    font_size = 6;
  }
  if (font_size != bar->font_size) {
    bar->font_size = font_size;
    text_destroy(bar->txt);
    bar->txt = text_create(bar->cfg->font, bar->font_size);
    if (bar->txt == NULL) {
      LOG_WARN("failed to create text renderer");
      return;
    }

    // Recreate the widgets (they need the correct text renderer instance).
    if (bar->clock != NULL) {
      bar->clock->destroy(bar->clock);
    }
    bar->clock = clock_widget_create(bar->cfg, bar->txt);

    if (bar->battery != NULL) {
      bar->battery->destroy(bar->battery);
    }
    bar->battery = battery_widget_create(bar->cfg, bar->txt);
  }
}

static void bar_redraw(bar_t* bar, image_t* img) {
  if (bar == NULL || img == NULL) {
    return;
  }

  // Clear the background.
  gfx_fill_vertical_gradient(img, bar->cfg->color_bg1, bar->cfg->color_bg2);

  // Draw widgets.
  int right = bar->width - WIDGET_SPACING;
  if (bar->clock != NULL) {
    bar->clock->draw(bar->clock, img, &right);
  }
  if (bar->battery != NULL) {
    bar->battery->draw(bar->battery, img, &right);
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

  bar_t* bar = malloc(sizeof(*bar));
  if (bar == NULL) {
    goto err;
  }

  *bar = (bar_t){
      .cfg = cfg,
      .unscaled_height = cfg->height,
      .scale = -1,
      .width = -1,
      .height = -1,
      .font_size = -1,
  };

  return bar;

err:
  free(bar);
  return NULL;
}

void bar_destroy(bar_t* bar) {
  if (bar == NULL) {
    return;
  }

  if (bar->clock != NULL) {
    bar->clock->destroy(bar->clock);
  }
  if (bar->battery != NULL) {
    bar->battery->destroy(bar->battery);
  }

  text_destroy(bar->txt);
  free(bar);
}

int bar_unscaled_height(bar_t* bar) {
  if (bar == NULL) {
    return 0;
  }

  return bar->unscaled_height;
}

bool bar_check_dirty(bar_t* bar, int width, int height, int scale) {
  if (bar == NULL) {
    return false;
  }

  bool need_redraw = false;

  // If dimensions have changed, refresh the font and force a redraw.
  if (bar->width != width || bar->height != height || bar->scale != scale) {
    bar->width = width;
    bar->height = height;
    bar->scale = scale;
    bar_refresh_font(bar);
    need_redraw = true;
  }

  // Update widget state; check if any widget needs to be redrawn.
  if (bar->clock != NULL) {
    need_redraw |= bar->clock->update(bar->clock);
  }
  if (bar->battery != NULL) {
    need_redraw |= bar->battery->update(bar->battery);
  }

  return need_redraw;
}

void bar_draw(bar_t* bar, image_t* img) {
  if (bar == NULL || img == NULL) {
    return;
  }

  bar_redraw(bar, img);
}
