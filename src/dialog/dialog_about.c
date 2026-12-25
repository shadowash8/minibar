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

#include "dialog_internal.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <version.h>

#include <base/color.h>
#include <base/i18n.h>
#include <config/config.h>
#include <gfx/gfx.h>
#include <gfx/icon_makers.h>
#include <gfx/image.h>
#include <gfx/mask.h>
#include <system/sys_info.h>
#include <text/text_bidi.h>
#include <text/text_renderer.h>

//-------------------------------------------------------------------------------------------------
// Private.
//-------------------------------------------------------------------------------------------------

// About dialog metrics (in percent of the font size).
#define INFO_ROW_HEIGHT_PERC 160        // Height of a text row.
#define INFO_VALUE_MAX_WIDTH_PERC 3200  // Maximum width of a value.
#define INFO_ICON_ROWS 4                // Height (and width) of the icon, in text rows.
#define INFO_HEADER_ROWS 2              // The title and the version.
#define INFO_MAX_ROWS 7                 // Maximum number of information rows.
#define INFO_VALUE_SIZE 128             // Size of an information value (bytes).

static const char ABOUT_TITLE[] = "minibar";

// UTF-8 encoded horizontal ellipsis (U+2026), used for marking truncated text.
static const char ELLIPSIS[] = "\xe2\x80\xa6";

// A row of system information in the about dialog.
typedef struct {
  const char* label;
  char value[INFO_VALUE_SIZE];
} info_row_t;

typedef struct {
  dialog_t base;
  mask_t* icon;
  info_row_t* info_rows;
  int info_row_count;
  int info_label_w;
  bool use_rtl_layout;
} about_dialog_t;

static int info_row_height(int font_size) {
  return ((font_size * INFO_ROW_HEIGHT_PERC) + 50) / 100;
}

static int info_icon_size(int font_size) {
  return INFO_ICON_ROWS * info_row_height(font_size);
}

// Shorten a string (in place) until it is at most max_w pixels wide, marking the cut with an
// ellipsis. The string buffer must have room for the ellipsis.
static void info_fit_string(text_renderer_t* txt, char* str, int max_w) {
  size_t len = strlen(str);
  while (len > 0 && text_renderer_measure_string(txt, str) > max_w) {
    // Drop the last codepoint (skip UTF-8 continuation bytes).
    do {
      --len;
    } while (len > 0 && ((unsigned char)str[len] & 0xc0U) == 0x80U);
    memcpy(&str[len], ELLIPSIS, sizeof(ELLIPSIS));
  }
}

// Append a row to the about dialog, unless the value is missing. Returns the width of the value.
static int info_add_row(about_dialog_t* self,
                        text_renderer_t* txt,
                        const char* label,
                        const char* value) {
  if (value == NULL || value[0] == 0 || self->info_row_count >= INFO_MAX_ROWS) {
    return 0;
  }
  const int font_size = text_renderer_font_size(txt);
  info_row_t* row = &self->info_rows[self->info_row_count++];
  row->label = label;
  snprintf(row->value, sizeof(row->value) - sizeof(ELLIPSIS), "%s", value);
  info_fit_string(txt, row->value, (font_size * INFO_VALUE_MAX_WIDTH_PERC) / 100);

  const int label_w = text_renderer_measure_string(txt, label);
  if (label_w > self->info_label_w) {
    self->info_label_w = label_w;
  }
  return text_renderer_measure_string(txt, row->value);
}

typedef struct {
  uint64_t scale;
  const char* unit;
} size_unit_t;

static void human_size(const uint64_t x,
                       const size_unit_t* levels,
                       const size_t num_levels,
                       char* buf,
                       const size_t buf_size) {
  if (num_levels == 0U) {
    // Should never happen.
    return;
  }

  size_unit_t size_unit = levels[num_levels - 1];
  for (size_t k = 0U; (k + 1U) < num_levels; ++k) {
    // The displayed value is rounded to at most one decimal. Also promote to a larger unit when the
    // value would round up to it from the next smaller unit (half of a 0.1 display step), rather
    // than showing e.g. "1000 MB" or "1024 GiB".
    const uint64_t round_up = levels[k + 1].scale / 20U;
    if ((x + round_up) >= levels[k].scale) {
      size_unit = levels[k];
      break;
    }
  }

  const double display_value = (double)x / (double)size_unit.scale;
  const bool is_whole = ((int)((display_value * 10.0) + 0.5) % 10) == 0;
  snprintf(buf, buf_size, is_whole ? "%.0f %s" : "%.1f %s", display_value, size_unit.unit);
}

static void human_size_bin(const uint64_t x, char* buf, const size_t buf_size) {
  static const size_unit_t levels[] = {
      {UINT64_C(1) << 40, "TiB"},
      {UINT64_C(1) << 30, "GiB"},
      {UINT64_C(1) << 20, "MiB"},
  };
  human_size(x, levels, sizeof(levels) / sizeof(levels[0]), buf, buf_size);
}

static void human_size_dec(const uint64_t x, char* buf, const size_t buf_size) {
  static const size_unit_t levels[] = {
      {UINT64_C(1000000000000), "TB"},
      {UINT64_C(1000000000), "GB"},
      {UINT64_C(1000000), "MB"},
  };
  human_size(x, levels, sizeof(levels) / sizeof(levels[0]), buf, buf_size);
}

// Fill the about dialog with information about the system. Returns the width of the widest value.
static int info_add_system_rows(about_dialog_t* self, text_renderer_t* txt, const sys_info_t* sys) {
  // Processor: model, number of logical processors and architecture.
  char cpu_count[32] = "";
  if (sys->cpu_count > 1) {
    snprintf(cpu_count, sizeof(cpu_count), " \xc3\x97 %d", sys->cpu_count);
  }
  char cpu[INFO_VALUE_SIZE] = "";
  if (sys->cpu_model != NULL && sys->arch != NULL) {
    snprintf(cpu, sizeof(cpu), "%s%s  (%s)", sys->cpu_model, cpu_count, sys->arch);
  } else if (sys->cpu_model != NULL || sys->arch != NULL) {
    const char* name = sys->cpu_model != NULL ? sys->cpu_model : sys->arch;
    snprintf(cpu, sizeof(cpu), "%s%s", name, cpu_count);
  }

  // Memory is given in binary units and disk capacity in decimal units, as is customary.
  char ram[64] = "";
  if (sys->ram_bytes > 0U) {
    char ram_total[32] = "";
    human_size_bin(sys->ram_bytes, ram_total, sizeof(ram_total));
    if (sys->ram_used_bytes > 0U) {
      char ram_used[32] = "";
      human_size_bin(sys->ram_used_bytes, ram_used, sizeof(ram_used));
      snprintf(ram, sizeof(ram), "%s  (%s %s)", ram_total, ram_used, _("used"));
    } else {
      snprintf(ram, sizeof(ram), "%s", ram_total);
    }
  }
  char disk[32] = "";
  if (sys->disk_bytes > 0) {
    human_size_dec(sys->disk_bytes, disk, sizeof(disk));
  }

  // GPU, optionally with VRAM size.
  char gpu[INFO_VALUE_SIZE] = "";
  if (sys->gpu != NULL && sys->gpu_vram_bytes > 0U) {
    char vram[32] = "";
    human_size_bin(sys->gpu_vram_bytes, vram, sizeof(vram));
    snprintf(gpu, sizeof(gpu), "%s  (%s)", sys->gpu, vram);
  } else if (sys->gpu != NULL) {
    snprintf(gpu, sizeof(gpu), "%s", sys->gpu);
  }

  const struct {
    const char* label;
    const char* value;
  } rows[INFO_MAX_ROWS] = {
      {_("Computer"), sys->hostname},
      {_("Operating system"), sys->os_name},
      {_("Kernel"), sys->kernel},
      {_("Processor"), cpu},
      {_("Memory"), ram},
      {_("Disk"), disk},
      {_("Graphics"), gpu},
  };

  // Determine max value text width and main text direction.
  int value_w = 0;
  int num_rtl = 0;
  for (int i = 0; i < INFO_MAX_ROWS; ++i) {
    const int row_value_w = info_add_row(self, txt, rows[i].label, rows[i].value);
    if (row_value_w > value_w) {
      value_w = row_value_w;
    }
    if (primary_text_dir(rows[i].label) == TEXT_DIR_RTL) {
      ++num_rtl;
    }
  }

  // Primarily RTL or LTR labels?
  self->use_rtl_layout = ((num_rtl * 2) >= INFO_MAX_ROWS);

  return value_w;
}

static void about_draw_content(dialog_t* self, image_t* img, const dialog_layout_t* layout) {
  const about_dialog_t* dialog = (const about_dialog_t*)self;
  const color_t fg = self->cfg->popup_color_fg;
  const color_t dimmed = color_mean(fg, self->cfg->popup_color_bg_top);
  const int row_h = info_row_height(layout->font_size);
  const int baseline = dialog_baseline(layout, row_h);

  const bool rtl = dialog->use_rtl_layout;
  const int icon_gap = (dialog->icon != NULL) ? dialog->icon->width + layout->pad_x : 0;

  // In an RTL layout the icon is placed at the right and the text column is to its left. Otherwise
  // the icon is at the left and the text column is to its right.
  int icon_x = layout->pad_x;
  int text_left = layout->pad_x + icon_gap;
  int text_right = self->frame.width - layout->pad_x;
  if (rtl) {
    text_left = layout->pad_x;
    if (dialog->icon != NULL) {
      icon_x = self->frame.width - layout->pad_x - dialog->icon->width;
      text_right = icon_x - layout->pad_x;
    }
  }
  const enum text_anchor_t anchor = rtl ? TEXT_ANCHOR_RIGHT : TEXT_ANCHOR_LEFT;
  const int header_x = rtl ? text_right : text_left;

  int y = layout->pad_y + (row_h / 2);
  if (dialog->icon != NULL) {
    gfx_draw_mask(img, icon_x, y, dialog->icon, fg);
  }

  // Header.
  text_renderer_draw_string(
      self->txt, img, ABOUT_TITLE, header_x, y + baseline, fg, anchor, NULL, NULL);
  y += row_h;
  text_renderer_draw_string(
      self->txt, img, MINIBAR_VERSION, header_x, y + baseline, dimmed, anchor, NULL, NULL);
  y += row_h + (row_h / 2);

  // Information table. In an RTL layout the labels are right-aligned at the right edge of the text
  // column, with the right-aligned values to their left.
  const int label_x = rtl ? text_right : text_left;
  const int value_x = rtl ? text_right - dialog->info_label_w - layout->font_size
                          : text_left + dialog->info_label_w + layout->font_size;
  for (int i = 0; i < dialog->info_row_count; ++i) {
    const info_row_t* row = &dialog->info_rows[i];
    text_renderer_draw_string(
        self->txt, img, row->label, label_x, y + baseline, dimmed, anchor, NULL, NULL);
    text_renderer_draw_string(
        self->txt, img, row->value, value_x, y + baseline, fg, anchor, NULL, NULL);
    y += row_h;
  }
}

static void about_respond(dialog_t* self, enum dialog_response_t response) {
  (void)self;
  (void)response;
}

static void about_destroy(dialog_t* self) {
  about_dialog_t* dialog = (about_dialog_t*)self;
  mask_destroy(dialog->icon);
  free(dialog->info_rows);
}

static const dialog_ops_t about_ops = {
    .modal = false,
    .draw_content = about_draw_content,
    .respond = about_respond,
    .destroy = about_destroy,
};

//-------------------------------------------------------------------------------------------------
// Public API.
//-------------------------------------------------------------------------------------------------

dialog_t* dialog_create_about(struct wl_compositor* compositor,
                              struct zwlr_layer_shell_v1* layer_shell,
                              struct wp_viewporter* viewporter,
                              struct wl_output* output,
                              struct wl_shm* shm,
                              int center_x,
                              int center_y,
                              int scale_120,
                              text_renderer_t* txt,
                              box_shadow_t* shadow,
                              const config_t* cfg) {
  if (compositor == NULL || layer_shell == NULL || viewporter == NULL || txt == NULL ||
      cfg == NULL) {
    return NULL;
  }

  about_dialog_t* self = calloc(1, sizeof(*self));
  if (self == NULL) {
    return NULL;
  }

  const int font_size = text_renderer_font_size(txt);
  const int row_h = info_row_height(font_size);
  const int icon_size = info_icon_size(font_size);
  self->icon = make_m_icon(icon_size, icon_size);
  self->info_rows = (info_row_t*)calloc(INFO_MAX_ROWS, sizeof(info_row_t));

  bool ok = false;
  sys_info_t* sys = sys_info_query();
  if (self->info_rows != NULL && sys != NULL) {
    // The text column must fit the title, the version and the table.
    const int value_w = info_add_system_rows(self, txt, sys);
    int text_w = self->info_label_w + font_size + value_w;
    const int title_w = text_renderer_measure_string(txt, ABOUT_TITLE);
    if (title_w > text_w) {
      text_w = title_w;
    }
    const int version_w = text_renderer_measure_string(txt, MINIBAR_VERSION);
    if (version_w > text_w) {
      text_w = version_w;
    }
    const int icon_w = self->icon != NULL ? icon_size + dialog_line_height(txt) : 0;

    // The header is followed by half a row of spacing. The content has half a row of spacing above
    // it and a full row below it.
    int text_h = ((INFO_HEADER_ROWS + self->info_row_count) * row_h) + (row_h / 2);
    if (self->icon != NULL && icon_size > text_h) {
      text_h = icon_size;
    }

    const dialog_content_t content = {
        .content_w = icon_w + text_w,
        .content_h = text_h + row_h + (row_h / 2),
        .btn2_text = _("Close"),
        .btn2_response = DIALOG_RESPONSE_OK,
    };
    ok = dialog_init(&self->base,
                     &about_ops,
                     &content,
                     compositor,
                     layer_shell,
                     viewporter,
                     output,
                     shm,
                     center_x,
                     center_y,
                     scale_120,
                     txt,
                     shadow,
                     cfg);
  }
  sys_info_destroy(sys);

  if (!ok) {
    mask_destroy(self->icon);
    free(self->info_rows);
    free(self);
    return NULL;
  }
  return &self->base;
}
