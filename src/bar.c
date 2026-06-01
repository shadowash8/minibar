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

#include "battery.h"
#include "image.h"
#include "text.h"

#define LOG_MODULE "bar"
#define LOG_ENABLE_DBG 0
#include "log.h"

struct bar_s {
  const config_t* cfg;  // Application configuration.
  int unscaled_height;  // Unscaled bar height (from configuration).
  int scale;            // The scale factor.
  int width;            // Scaled bar width.
  int height;           // Scaled bar height.
  battery_t* bat;       // Battery status interface.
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
    }
  }
}

static void bar_fill_background(bar_t* bar, image_t* img) {
  if (bar == NULL || img == NULL) {
    return;
  }

  // Draw a vertical gradient from color_bg1 to color_bg2.
  // TODO(m): Optimize this.
  uint32_t r1 = (bar->cfg->color_bg1 >> 24) & 0xffU;
  uint32_t g1 = (bar->cfg->color_bg1 >> 16) & 0xffU;
  uint32_t b1 = (bar->cfg->color_bg1 >> 8) & 0xffU;
  uint32_t a1 = (bar->cfg->color_bg1 >> 0) & 0xffU;
  uint32_t r2 = (bar->cfg->color_bg2 >> 24) & 0xffU;
  uint32_t g2 = (bar->cfg->color_bg2 >> 16) & 0xffU;
  uint32_t b2 = (bar->cfg->color_bg2 >> 8) & 0xffU;
  uint32_t a2 = (bar->cfg->color_bg2 >> 0) & 0xffU;
  uint32_t denom = img->height > 1 ? (uint32_t)(img->height - 1U) : 1U;
  for (int y = 0; y < img->height; ++y) {
    uint32_t w2 = (y * 256U) / denom;
    uint32_t w1 = 256U - w2;
    uint32_t r = (r1 * w1 + r2 * w2) >> 8;
    uint32_t g = (g1 * w1 + g2 * w2) >> 8;
    uint32_t b = (b1 * w1 + b2 * w2) >> 8;
    uint32_t a = (a1 * w1 + a2 * w2) >> 8;
    uint8_t* pixel = img->pixels + img->byte_stride * y;
    int x = 0;
    // TODO(m): SIMD this.
    for (; x <= (img->width - 4); x += 4) {
      pixel[0] = b;
      pixel[1] = g;
      pixel[2] = r;
      pixel[3] = a;
      pixel[4] = b;
      pixel[5] = g;
      pixel[6] = r;
      pixel[7] = a;
      pixel[8] = b;
      pixel[9] = g;
      pixel[10] = r;
      pixel[11] = a;
      pixel[12] = b;
      pixel[13] = g;
      pixel[14] = r;
      pixel[15] = a;
      pixel += 4 * 4;
    }
    for (; x < img->width; ++x) {
      pixel[0] = b;
      pixel[1] = g;
      pixel[2] = r;
      pixel[3] = a;
      pixel += 4;
    }
  }
}

static int bar_text_base_y_pos(bar_t* bar) {
  // This magic tries to position the text at the vertical center of the bar.
  return (bar->height * 4 + bar->font_size * 3) / 8;
}

static void bar_draw_clock(bar_t* bar, image_t* img) {
  if (bar == NULL || bar->txt == NULL || img == NULL) {
    return;
  }

  // Get the current time and format as a string.
  time_t now = time(NULL);
  struct tm tm = *localtime(&now);
  char date_str[128];
  if (strftime(date_str, sizeof(date_str), bar->cfg->date_fmt, &tm)) {
    // Draw the text at the center of the bar.
    int x_pos = bar->width / 2;
    int y_pos = bar_text_base_y_pos(bar);
    text_draw_string(
        bar->txt, img, date_str, x_pos, y_pos, bar->cfg->color_fg, TEXT_ANCHOR_CENTER, NULL, NULL);
  }
}

static void bar_draw_battery(bar_t* bar, image_t* img) {
  if (bar == NULL || bar->txt == NULL || img == NULL) {
    return;
  }

  battery_status_t status = battery_query(bar->bat);
  if (!status.present) {
    return;
  }

  // Generate a battery percentage string.
  // TODO(m): Draw the charging symbol as an image (procedurally?) rather than as a Unicode char.
  char bat_str[128];
  snprintf(bat_str, sizeof(bat_str), "%s%3d%%", (status.charging ? "⚡" : " "), status.percent);

  // Draw the text at the right end of the bar.
  int x_pos = bar->width - 10;
  int y_pos = bar_text_base_y_pos(bar);
  text_draw_string(
      bar->txt, img, bat_str, x_pos, y_pos, bar->cfg->color_fg, TEXT_ANCHOR_RIGHT, NULL, NULL);
}

static void bar_redraw(bar_t* bar, image_t* img) {
  if (bar == NULL || img == NULL) {
    return;
  }

  // Clear the background.
  bar_fill_background(bar, img);

  // Draw info / widgets.
  bar_draw_clock(bar, img);
  bar_draw_battery(bar, img);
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

  bar->bat = battery_create();

  return bar;

err:
  if (bar != NULL) {
    battery_destroy(bar->bat);
  }
  free(bar);
  return NULL;
}

void bar_destroy(bar_t* bar) {
  if (bar == NULL) {
    return;
  }

  text_destroy(bar->txt);
  battery_destroy(bar->bat);
  free(bar);
}

int bar_unscaled_height(bar_t* bar) {
  if (bar == NULL) {
    return 0;
  }

  return bar->unscaled_height;
}

bool bar_maybe_redraw(bar_t* bar, image_t* img, int scale) {
  if (bar == NULL || img == NULL) {
    return false;
  }

  bool need_redraw = false;

  // If the image has changed dimensions, we need to redraw.
  if (bar->width != img->width || bar->height != img->height || bar->scale != scale) {
    bar->width = img->width;
    bar->height = img->height;
    bar->scale = scale;
    bar_refresh_font(bar);
    need_redraw = true;
  }

  // Check if any of the state has changed.
  // TODO(m): Implement me!
  need_redraw = true;

  // Redraw if necessary.
  if (need_redraw) {
    bar_redraw(bar, img);
  }

  return need_redraw;
}
