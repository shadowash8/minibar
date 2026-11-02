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

#include <widgets/clock_widget.h>

#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include <config/config.h>
#include <gfx/image.h>
#include <text/text_renderer.h>
#include <ui/widget.h>

#define LOG_MODULE "clock_widget"
#define LOG_ENABLE_DBG 0
#include <base/log.h>

#define MAX_DATE_STR_LEN 128

typedef struct {
  widget_t base;
  char date_str[MAX_DATE_STR_LEN];
} clock_widget_t;

//-------------------------------------------------------------------------------------------------
// Interface implementation.
//-------------------------------------------------------------------------------------------------

static void clock_widget_destroy(widget_t* base) {
  clock_widget_t* self = (clock_widget_t*)base;
  if (self == NULL) {
    return;
  }

  free(self);

  LOG_INFO("clock widget destroyed");
}

static bool clock_widget_update(widget_t* base) {
  clock_widget_t* self = (clock_widget_t*)base;
  if (self == NULL) {
    return false;
  }

  // Get the current time and format as a string.
  time_t now = time(NULL);
  struct tm tm = *localtime(&now);
  char date_str[MAX_DATE_STR_LEN];
  if (strftime(date_str, sizeof(date_str), self->base.cfg->clock_date_fmt, &tm)) {
    // Check if the string has changed and update the instance state.
    if (strcmp(date_str, self->date_str) != 0) {
      memcpy(self->date_str, date_str, MAX_DATE_STR_LEN);
      return true;
    }
  }

  return false;
}

static bool clock_widget_draw(widget_t* base, image_t* img, int x_pos) {
  clock_widget_t* self = (clock_widget_t*)base;

  self->base.x1 = self->base.x2 = -1;
  self->base.clickable = false;

  if (self == NULL || img == NULL) {
    return false;
  }

  // Draw the text centered at the given position.
  int y_pos = widget_text_base_y_pos((widget_t*)self, img);
  text_renderer_draw_string(self->base.txt,
                            img,
                            self->date_str,
                            x_pos,
                            y_pos,
                            self->base.cfg->theme_color_fg,
                            TEXT_ANCHOR_CENTER,
                            &self->base.x1,
                            &self->base.x2);

  return true;
}

//-------------------------------------------------------------------------------------------------
// Public API.
//-------------------------------------------------------------------------------------------------

widget_t* clock_widget_create(const config_t* cfg,
                              text_renderer_t* txt,
                              enum widget_cluster_t cluster) {
  clock_widget_t* self = (clock_widget_t*)malloc(sizeof(clock_widget_t));
  if (self == NULL) {
    return NULL;
  }
  *self = (clock_widget_t){.base = (widget_t){
                               .destroy = clock_widget_destroy,
                               .update = clock_widget_update,
                               .draw = clock_widget_draw,
                               .cfg = cfg,
                               .txt = txt,
                               .cluster = cluster,
                           }};

  LOG_INFO("clock widget created");

  return (widget_t*)self;
}
