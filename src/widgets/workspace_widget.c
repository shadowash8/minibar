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

#include <widgets/workspace_widget.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>

#include <base/color.h>
#include <base/hash_utils.h>
#include <config/config.h>
#include <gfx/gfx.h>
#include <gfx/image.h>
#include <input/events.h>
#include <system/workspace.h>
#include <ui/widget.h>

#define LOG_MODULE "workspace_widget"
#define LOG_ENABLE_DBG 0
#include <base/log.h>

#define RECT_GAP_PERC 5  // Gap between workspace rectangles (% of the image height).

typedef struct {
  widget_t base;
  struct wl_output* output;
  uint32_t generation;  // The workspace generation that the snapshot was built from.
  size_t count;
  uint8_t states[WORKSPACE_MAX];  // State flags of the workspaces (see enum workspace_state_t).
  int rect_width;
  int rect_pitch;
  int rect_y0;
  int rect_y1;
} workspace_widget_t;

//-------------------------------------------------------------------------------------------------
// Helpers.
//-------------------------------------------------------------------------------------------------

// Return the index of the rectangle under the given widget-local position, or -1 if the position is
// in a gap, outside the rectangle row, or outside the widget.
static int workspace_rect_at_pos(const workspace_widget_t* self, int x, int y) {
  // The pitch is zero when no rectangles were drawn.
  if (self->rect_pitch <= 0 || x < 0 || y < self->rect_y0 || y >= self->rect_y1) {
    return -1;
  }

  const int column = x / self->rect_pitch;
  if ((size_t)column >= self->count || (x % self->rect_pitch) >= self->rect_width) {
    return -1;
  }
  return column;
}

//-------------------------------------------------------------------------------------------------
// Interface implementation.
//-------------------------------------------------------------------------------------------------

static void workspace_widget_destroy(widget_t* base) {
  workspace_widget_t* self = (workspace_widget_t*)base;
  if (self == NULL) {
    return;
  }

  free(self);

  LOG_INFO("workspace widget destroyed");
}

static void workspace_widget_update(widget_t* base, uint64_t now_ms) {
  (void)now_ms;
  workspace_widget_t* self = (workspace_widget_t*)base;
  if (self == NULL) {
    return;
  }

  const uint32_t generation = workspace_generation();
  if (generation == self->generation) {
    return;
  }

  self->count = workspace_get_states(self->output, self->states);
  self->generation = generation;
}

static uint64_t workspace_widget_visual_hash(widget_t* base) {
  workspace_widget_t* self = (workspace_widget_t*)base;
  uint64_t h = hash_combine_bool(0, self->base.cfg->workspace_enabled);
  h = hash_combine_int(h, (int64_t)self->count);
  for (size_t i = 0; i < self->count; ++i) {
    h = hash_combine_int(h, self->states[i]);
  }
  h = hash_combine_int(h, workspace_rect_at_pos(self, self->base.mouse_x, self->base.mouse_y));
  return h;
}

static bool workspace_widget_draw(widget_t* base, image_t* img, int x_pos) {
  workspace_widget_t* self = (workspace_widget_t*)base;
  if (self == NULL || img == NULL) {
    return false;
  }

  self->base.x1 = self->base.x2 = -1;
  self->base.has_menu = false;
  self->rect_width = 0;
  self->rect_pitch = 0;
  self->rect_y0 = self->rect_y1 = 0;

  if (!self->base.cfg->workspace_enabled || self->count == 0) {
    return false;
  }

  int rect_height = ((img->height * self->base.cfg->workspace_scale) + 50) / 100;
  if (rect_height < 2) {
    rect_height = 2;
  } else if (rect_height > img->height) {
    rect_height = img->height;
  }
  int rect_width = ((rect_height * 4) + 1) / 3;
  if (rect_width < 2) {
    rect_width = 2;
  }
  int gap = ((img->height * RECT_GAP_PERC) + 50) / 100;
  if (gap < 1) {
    gap = 1;
  }
  const int y_pos = (img->height - rect_height + 1) / 2;

  self->rect_width = rect_width;
  self->rect_pitch = rect_width + gap;
  self->rect_y0 = y_pos;
  self->rect_y1 = y_pos + rect_height;

  const int hovered = workspace_rect_at_pos(self, self->base.mouse_x, self->base.mouse_y);

  const color_t active_color =
      color_mean(self->base.cfg->bar_color_focus, self->base.cfg->bar_color_fg);

  int x = x_pos;
  for (size_t i = 0; i < self->count; ++i) {
    const bool is_hovered = (hovered >= 0 && (size_t)hovered == i);
    if ((self->states[i] & WORKSPACE_STATE_ACTIVE) != 0) {
      gfx_blend_rect(img, x, y_pos, rect_width, rect_height, active_color);
    } else if (is_hovered || (self->states[i] & WORKSPACE_STATE_URGENT) != 0) {
      gfx_blend_rect(img, x, y_pos, rect_width, rect_height, self->base.cfg->bar_color_focus);
    }
    gfx_draw_rect(img, x, y_pos, rect_width, rect_height, self->base.cfg->bar_color_fg);
    x += self->rect_pitch;
  }

  self->base.x1 = x_pos;
  self->base.x2 = x - gap - 1;

  return true;
}

static void workspace_widget_on_scroll(widget_t* base, int steps) {
  workspace_widget_t* self = (workspace_widget_t*)base;
  if (self == NULL) {
    return;
  }

  size_t active = 0;
  while (active < self->count && (self->states[active] & WORKSPACE_STATE_ACTIVE) == 0) {
    ++active;
  }

  // Step from the active workspace, or start at the first one if no workspace is active.
  size_t next = 0;
  if (active < self->count) {
    if (steps > 0 && (active + 1) < self->count) {
      next = active + 1;
    } else if (steps < 0 && active > 0) {
      next = active - 1;
    } else {
      return;
    }
  }

  workspace_activate(self->output, next);
}

static bool workspace_widget_on_click(widget_t* base, enum mouse_button_t button, int x, int y) {
  workspace_widget_t* self = (workspace_widget_t*)base;
  if (self == NULL || button != MOUSE_BTN_LEFT) {
    return false;
  }

  const int index = workspace_rect_at_pos(self, x, y);
  if (index < 0) {
    return false;
  }

  workspace_activate(self->output, (size_t)index);
  return true;
}

//-------------------------------------------------------------------------------------------------
// Public API.
//-------------------------------------------------------------------------------------------------

widget_t* workspace_widget_create(const config_t* cfg, enum widget_cluster_t cluster) {
  workspace_widget_t* self = (workspace_widget_t*)calloc(1, sizeof(*self));
  if (self == NULL) {
    return NULL;
  }

  self->base = (widget_t){
      .destroy = workspace_widget_destroy,
      .update = workspace_widget_update,
      .draw = workspace_widget_draw,
      .visual_hash = workspace_widget_visual_hash,
      .on_click = workspace_widget_on_click,
      .on_scroll = workspace_widget_on_scroll,
      .mouse_x = -1,
      .mouse_y = -1,
      .cfg = cfg,
      .cluster = cluster,
  };
  self->generation = UINT32_MAX;

  LOG_INFO("workspace widget created");

  return (widget_t*)self;
}

void workspace_widget_set_output(widget_t* widget, struct wl_output* output) {
  workspace_widget_t* self = (workspace_widget_t*)widget;
  if (self == NULL || self->output == output) {
    return;
  }

  self->output = output;
  self->generation = UINT32_MAX;

  // Drop the old snapshot; it belongs to another output.
  self->count = 0;
}
