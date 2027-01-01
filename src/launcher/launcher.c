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

#include <launcher/launcher.h>

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <viewporter.h>
#include <wlr-layer-shell-unstable-v1.h>

#include <base/color.h>
#include <base/i18n.h>
#include <base/string_utils.h>
#include <config/config.h>
#include <desktop/desktop_database.h>
#include <desktop/desktop_entry.h>
#include <desktop/file_index.h>
#include <desktop/launch_history.h>
#include <gfx/gfx.h>
#include <icons/icon_cache.h>
#include <input/events.h>
#include <system/sys_utils.h>
#include <text/text_bidi.h>
#include <text/text_renderer.h>
#include <ui/slide.h>
#include <ui/text_edit.h>
#include <ui/text_field.h>
#include <wayland/popup_frame.h>
#include <wayland/scale.h>
#include <wayland/shm.h>

#define LOG_MODULE "launcher"
#define LOG_ENABLE_DBG 0
#include <base/log.h>

#define LAUNCHER_WIDTH_PERC 45
#define LAUNCHER_MIN_WIDTH 320
#define LAUNCHER_MAX_WIDTH 900
#define LAUNCHER_SLIDE_MS 100  // Duration of the slide into place when opening.

// Capacity for the recently used apps (the upper limit of "launcher.recent_apps").
#define LAUNCHER_MAX_RECENT_APPS 32

typedef struct {
  int font_size;
  int row_height;
  int item_height;
  int pad_x;
  int pad_y;
  int field_x;
  int field_y;
  int field_w;
  int field_h;
  int list_y;
  int visible_rows;
  int text_pad;
  int icon_size;
  int icon_x;
  int text_x;
  int recent_cell;   // Size of a (square) cell in the recent apps row.
  int recent_count;  // Number of visible recent app icons (0 if the row is hidden).
  int recent_x;      // X coordinate of the first recent app cell.
  int sep_y;         // Y coordinate of the separator above the recent apps row.
  int recent_y;      // Y coordinate of the recent apps row.
  int name_y;        // Y coordinate of the row showing the name of the selected app.
  int height;        // Total launcher height.
} launcher_layout_t;

struct launcher_s {
  struct wl_compositor* compositor;
  struct zwlr_layer_shell_v1* layer_shell;
  struct wl_output* output;
  struct wl_shm* shm;

  popup_frame_t frame;  // The content size and the shadow around it.

  text_renderer_t* txt;
  const config_t* cfg;
  enum launcher_mode_t mode;
  desktop_database_t* db;
  file_index_t* files;
  icon_cache_t* icons;

  struct wl_surface* surf;
  struct wp_viewport* viewport;
  struct zwlr_layer_surface_v1* layer;
  int scale_120;
  int logical_width;
  int logical_height;
  bool configured;
  bool at_bottom;  // True if the launcher is anchored to the bottom edge.
  int margin;      // Distance from the anchored edge (when fully opened).
  slide_t slide;   // Slide into place, from the anchored edge.

  struct wl_callback* frame_callback;

  shm_pool_t* shm_pool;
  int pool_width;
  int pool_height;

  text_edit_t edit;
  desktop_entry_t** results;
  int* file_results;
  bool file_browsing;
  int result_capacity;
  int result_count;
  int selected_index;
  int first_visible;

  int mouse_x;
  int mouse_y;
  int text_scroll;
  bool got_input_event;

  char* history_path;
  desktop_entry_t* recent[LAUNCHER_MAX_RECENT_APPS];
  int recent_count;
  int recent_selected;  // Selected recent app, or -1 if the search results have focus.
};

//-------------------------------------------------------------------------------------------------
// Layout and selection helpers.
//-------------------------------------------------------------------------------------------------

static int clamp_int(int value, int min_value, int max_value) {
  if (value < min_value) {
    return min_value;
  }
  if (value > max_value) {
    return max_value;
  }
  return value;
}

static launcher_layout_t compute_layout(int font_size,
                                        int width,
                                        const config_t* cfg,
                                        int recent_count) {
  int row_height = (font_size * 3) / 2;
  if (row_height < 1) {
    row_height = 1;
  }
  int pad_x = (row_height * 2) / 3;
  if (pad_x < 1) {
    pad_x = 1;
  }
  const int pad_y = row_height / 3;

  // Edit field geometry.
  const int field_x = pad_x;
  const int field_y = pad_x;
  const int field_h = text_field_height(font_size);
  int field_w = width - (2 * pad_x);
  if (field_w < 1) {
    field_w = 1;
  }

  int text_pad = row_height / 3;
  if (text_pad < 1) {
    text_pad = 1;
  }

  // The icon size is relative to the default icon size (3/4 of the row height). Larger icons grow
  // the result rows, keeping the default spacing around the icon.
  const int default_icon_size = row_height * 3 / 4;
  int icon_size = ((default_icon_size * cfg->launcher_icon_scale) + 50) / 100;
  if (icon_size < 1) {
    icon_size = 1;
  }
  int item_height = row_height;
  if (icon_size > default_icon_size) {
    item_height += icon_size - default_icon_size;
  }
  int icon_gap = row_height / 3;
  if (icon_gap < 1) {
    icon_gap = 1;
  }

  // Below the results is a row that shows the name of the selected app. Space is always reserved
  // for it, so that the launcher does not change size when the selection changes. The recent apps
  // row (if any) goes below that, separated by a horizontal line.
  const int list_y = field_y + field_h + pad_y;
  const int list_bottom = list_y + (cfg->launcher_visible_rows * item_height);
  const int recent_cell = icon_size + (2 * text_pad);
  const int max_recent = (width - (2 * pad_x)) / recent_cell;
  const int visible_recent = recent_count < max_recent ? recent_count : max_recent;
  const int name_y = list_bottom;
  const int sep_y = name_y + row_height + (pad_y / 2);
  const int recent_y = sep_y + 1 + pad_y;
  const int height = visible_recent > 0 ? recent_y + recent_cell + pad_y : sep_y;

  return (launcher_layout_t){
      .font_size = font_size,
      .row_height = row_height,
      .item_height = item_height,
      .pad_x = pad_x,
      .pad_y = pad_y,
      .field_x = field_x,
      .field_y = field_y,
      .field_w = field_w,
      .field_h = field_h,
      .list_y = list_y,
      .visible_rows = cfg->launcher_visible_rows,
      .text_pad = text_pad,
      .icon_size = icon_size,
      .icon_x = pad_x + text_pad,
      .text_x = pad_x + text_pad + icon_size + icon_gap,
      .recent_cell = recent_cell,
      .recent_count = visible_recent > 0 ? visible_recent : 0,
      .recent_x = (width - (visible_recent * recent_cell)) / 2,
      .sep_y = sep_y,
      .recent_y = recent_y,
      .name_y = name_y,
      .height = height,
  };
}

static launcher_layout_t launcher_compute_layout(const launcher_t* self) {
  return compute_layout(
      text_renderer_font_size(self->txt), self->frame.width, self->cfg, self->recent_count);
}

static void launcher_mark_dirty(launcher_t* self) {
  self->got_input_event = true;
}

static bool is_empty_query(const char* query) {
  for (; *query != 0; ++query) {
    if (!is_whitespace(*query)) {
      return false;
    }
  }
  return true;
}

static int launcher_visible_rows(const launcher_t* self) {
  return self->result_count < self->cfg->launcher_visible_rows ? self->result_count
                                                               : self->cfg->launcher_visible_rows;
}

static void launcher_update_scroll(launcher_t* self) {
  if (self->result_count <= 0 || self->selected_index < 0) {
    self->first_visible = 0;
    return;
  }

  const int visible_rows = launcher_visible_rows(self);

  if (self->selected_index < self->first_visible) {
    self->first_visible = self->selected_index;
  }
  if (self->selected_index >= self->first_visible + visible_rows) {
    self->first_visible = self->selected_index - visible_rows + 1;
  }

  const int max_first = self->result_count - visible_rows;
  self->first_visible = clamp_int(self->first_visible, 0, max_first);
}

static void launcher_select(launcher_t* self, int index) {
  if (self->result_count <= 0) {
    return;
  }
  const int new_index = clamp_int(index, 0, self->result_count - 1);
  if (new_index != self->selected_index) {
    self->selected_index = new_index;
    launcher_update_scroll(self);
    launcher_mark_dirty(self);
  }
}

static int launcher_row_at_pos(const launcher_t* self, int x, int y) {
  (void)x;

  const launcher_layout_t layout = launcher_compute_layout(self);
  if (self->result_count <= 0 || y < layout.list_y) {
    return -1;
  }

  const int row = (y - layout.list_y) / layout.item_height;
  if (row < 0 || row >= layout.visible_rows) {
    return -1;
  }

  const int row_bottom = layout.list_y + ((row + 1) * layout.item_height);
  if (row_bottom > self->frame.height) {
    return -1;
  }

  const int index = self->first_visible + row;
  return index < self->result_count ? index : -1;
}

static int launcher_recent_at_pos(const launcher_t* self, int x, int y) {
  const launcher_layout_t layout = launcher_compute_layout(self);
  if (layout.recent_count <= 0 || y < layout.recent_y ||
      y >= layout.recent_y + layout.recent_cell || x < layout.recent_x) {
    return -1;
  }
  const int index = (x - layout.recent_x) / layout.recent_cell;
  return index < layout.recent_count ? index : -1;
}

static int launcher_visible_recent_count(const launcher_t* self) {
  return launcher_compute_layout(self).recent_count;
}

static void launcher_select_recent(launcher_t* self, int index) {
  if (index != self->recent_selected) {
    self->recent_selected = index;
    launcher_mark_dirty(self);
  }
}

static int file_index_at_row(const launcher_t* self, int row_index) {
  return self->file_browsing ? row_index : self->file_results[row_index];
}

static void launcher_refresh_results(launcher_t* self) {
  const char* query = text_edit_text(&self->edit);
  if (self->mode == LAUNCHER_MODE_FILES) {
    if (self->files == NULL) {
      self->result_count = 0;
      self->file_browsing = false;
    } else if (is_empty_query(query)) {
      self->file_browsing = true;
      self->result_count = file_index_count(self->files);
    } else {
      self->file_browsing = false;
      const int max_results = self->cfg->launcher_max_results < self->result_capacity
                                  ? self->cfg->launcher_max_results
                                  : self->result_capacity;
      self->result_count = file_index_query(self->files, query, self->file_results, max_results);
    }
  } else if (self->db == NULL) {
    self->result_count = 0;
  } else if (is_empty_query(query)) {
    self->result_count = desktop_database_list_apps(self->db, self->results, self->result_capacity);
  } else {
    const int max_results = self->cfg->launcher_max_results < self->result_capacity
                                ? self->cfg->launcher_max_results
                                : self->result_capacity;
    self->result_count = desktop_database_query_apps(self->db, query, self->results, max_results);
  }
  self->selected_index = self->result_count > 0 ? 0 : -1;
  self->first_visible = 0;
  self->text_scroll = 0;
  launcher_mark_dirty(self);
}

static void launcher_on_files_updated(void* user_data) {
  launcher_t* self = (launcher_t*)user_data;
  if (self != NULL) {
    launcher_refresh_results(self);
  }
}

static bool launcher_launch_entry(launcher_t* self, const desktop_entry_t* entry) {
  char* exec = desktop_entry_build_exec(entry);
  if (exec == NULL) {
    return false;
  }

  const bool launched = exec[0] != 0;
  if (launched) {
    sys_launch_program_deferred(exec, entry->path, true);
    launch_history_record(self->history_path, entry->id);
  }
  free(exec);

  return launched;
}

static bool launcher_launch_result(launcher_t* self, int index) {
  if (index < 0 || index >= self->result_count) {
    return false;
  }
  if (self->mode == LAUNCHER_MODE_FILES) {
    char* path = file_index_full_path(self->files, file_index_at_row(self, index));
    if (path == NULL) {
      return false;
    }
    sys_open_file_deferred(path);
    free(path);
    return true;
  }
  return launcher_launch_entry(self, self->results[index]);
}

static bool launcher_launch_recent(launcher_t* self, int index) {
  if (index < 0 || index >= launcher_visible_recent_count(self)) {
    return false;
  }
  return launcher_launch_entry(self, self->recent[index]);
}

static bool launcher_activate_selected(launcher_t* self) {
  if (self->result_count <= 0) {
    return false;
  }
  const int index = (self->selected_index >= 0) ? self->selected_index : 0;
  return launcher_launch_result(self, index);
}

static bool is_word_separator(const char c) {
  // Note: The end of a string is never a separator.
  return c != 0 && (is_whitespace(c) || c == '-' || c == '_');
}

// Check if a command line command is similar to the corresponding application name. E.g. "File
// Roller" is similar to "file-roller" and "fileroller".
static bool is_command_similar_to_name(const char* a, const char* b) {
  while (*a != 0 && *b != 0) {
    while (is_word_separator(*a)) {
      ++a;
    }
    while (is_word_separator(*b)) {
      ++b;
    }
    if (*a == 0 || *b == 0) {
      // Do not step past the end of a string that ends with word separators.
      break;
    }
    if (to_lower(*a) != to_lower(*b)) {
      return false;
    }
    ++a;
    ++b;
  }
  return (*a == 0) && (*b == 0);
}

// Formats the name of an app together with what identifies it among apps with the same name: the
// command that it runs and how it is packaged, e.g. "Terminal (ptyxis)" or "Firefox (firefox,
// Snap)".
static void launcher_format_label(const desktop_entry_t* entry, char* buffer, size_t size) {
  char name_buffer[128];
  const char* name = desktop_entry_display_name(entry, name_buffer, sizeof(name_buffer));

  // Get the command name. Ignore the command if it is similar to the name.
  char command[128];
  const bool has_command = desktop_entry_command_name(entry, command, sizeof(command)) &&
                           !is_command_similar_to_name(command, name);

  // These are product names, and are not translated.
  const char* source = NULL;
  if (entry->source == DESKTOP_ENTRY_SOURCE_FLATPAK) {
    source = "Flatpak";
  } else if (entry->source == DESKTOP_ENTRY_SOURCE_SNAP) {
    source = "Snap";
  }

  if (has_command && source != NULL) {
    snprintf(buffer, size, "%s - %s (%s)", name, command, source);
  } else if (has_command) {
    snprintf(buffer, size, "%s - %s", name, command);
  } else if (source != NULL) {
    snprintf(buffer, size, "%s (%s)", name, source);
  } else {
    snprintf(buffer, size, "%s", name);
  }
}

static const char* file_icon_for_path(const char* rel_path) {
  static const struct {
    const char* ext;
    const char* icon;
  } ext_icons[] = {
      {"pdf", "application-pdf"},
      {"png", "image-x-generic"},
      {"jpg", "image-x-generic"},
      {"jpeg", "image-x-generic"},
      {"webp", "image-x-generic"},
      {"gif", "image-x-generic"},
      {"bmp", "image-x-generic"},
      {"svg", "image-x-generic"},
      {"avif", "image-x-generic"},
      {"heic", "image-x-generic"},
      {"mp3", "audio-x-generic"},
      {"flac", "audio-x-generic"},
      {"ogg", "audio-x-generic"},
      {"opus", "audio-x-generic"},
      {"wav", "audio-x-generic"},
      {"m4a", "audio-x-generic"},
      {"aac", "audio-x-generic"},
      {"mp4", "video-x-generic"},
      {"mkv", "video-x-generic"},
      {"webm", "video-x-generic"},
      {"avi", "video-x-generic"},
      {"mov", "video-x-generic"},
      {"zip", "package-x-generic"},
      {"tar", "package-x-generic"},
      {"gz", "package-x-generic"},
      {"xz", "package-x-generic"},
      {"bz2", "package-x-generic"},
      {"zst", "package-x-generic"},
      {"7z", "package-x-generic"},
      {"rar", "package-x-generic"},
      {"doc", "x-office-document"},
      {"docx", "x-office-document"},
      {"odt", "x-office-document"},
      {"rtf", "x-office-document"},
      {"xls", "x-office-spreadsheet"},
      {"xlsx", "x-office-spreadsheet"},
      {"ods", "x-office-spreadsheet"},
      {"csv", "x-office-spreadsheet"},
      {"ppt", "x-office-presentation"},
      {"pptx", "x-office-presentation"},
      {"odp", "x-office-presentation"},
      {"html", "text-html"},
      {"htm", "text-html"},
  };

  if (rel_path == NULL) {
    return "text-x-generic";
  }

  const char* slash = strrchr(rel_path, '/');
  const char* base = (slash != NULL) ? (slash + 1) : rel_path;
  const char* dot = strrchr(base, '.');
  if (dot == NULL || dot == base || dot[1] == '\0') {
    return "text-x-generic";
  }
  const char* ext = dot + 1;
  for (size_t i = 0; i < sizeof(ext_icons) / sizeof(ext_icons[0]); ++i) {
    if (str_equal_ignore_case(ext, ext_icons[i].ext)) {
      return ext_icons[i].icon;
    }
  }
  return "text-x-generic";
}

static const image_t* resolve_file_icon(icon_cache_t* icons, const char* rel_path) {
  if (icons == NULL) {
    return NULL;
  }
  const image_t* icon = icon_cache_try_get(icons, file_icon_for_path(rel_path));
  if (icon == NULL) {
    icon = icon_cache_try_get(icons, "text-x-generic");
  }
  if (icon == NULL) {
    icon = icon_cache_try_get(icons, "application-x-generic");
  }
  if (icon == NULL) {
    icon = icon_cache_get(icons, NULL);
  }
  return icon;
}

static void format_elided_path(text_renderer_t* txt,
                               const char* prefix,
                               const char* path,
                               int max_width,
                               char* out,
                               size_t out_size) {
  if (out == NULL || out_size == 0) {
    return;
  }
  if (path == NULL || max_width <= 0) {
    out[0] = '\0';
    return;
  }

  snprintf(out, out_size, "%s%s", prefix, path);
  if (text_renderer_measure_string(txt, out) <= max_width) {
    return;
  }

  // Keep as many trailing path components as fit, replacing earlier ones with ".../".
  for (const char* p = strchr(path, '/'); p != NULL; p = strchr(p + 1, '/')) {
    if (p[1] == '\0') {
      break;
    }
    snprintf(out, out_size, "%s.../%s", prefix, p + 1);
    if (text_renderer_measure_string(txt, out) <= max_width) {
      return;
    }
  }

  // Even the basename alone is too wide: truncate from the right on UTF-8 boundaries.
  const char* slash = strrchr(path, '/');
  if (slash != NULL && slash[1] != '\0') {
    snprintf(out, out_size, "%s.../%s", prefix, slash + 1);
  } else {
    snprintf(out, out_size, "%s%s", prefix, path);
  }

  size_t len = strlen(out);
  while (len > 0) {
    while (len > 0 && ((unsigned char)out[len - 1] & 0xC0U) == 0x80U) {
      --len;
    }
    if (len > 0) {
      --len;
    }
    if (len + 4 <= out_size) {
      memcpy(out + len, "...", 4);
      if (text_renderer_measure_string(txt, out) <= max_width) {
        return;
      }
    }
  }
  snprintf(out, out_size, "...");
}

//-------------------------------------------------------------------------------------------------
// Frame callback.
//-------------------------------------------------------------------------------------------------

static void launcher_render(launcher_t* self);

// Set the distance from the anchored edge, minus a slide offset. The margins position the surface,
// so they include the shadow around the launcher content.
static void launcher_apply_margin(launcher_t* self, int offset) {
  const int bar_side_shadow = self->at_bottom ? self->frame.bottom : self->frame.top;
  const int margin =
      wayland_scale_to_logical(self->margin - bar_side_shadow - offset, self->scale_120);
  if (self->at_bottom) {
    zwlr_layer_surface_v1_set_margin(self->layer, 0, 0, margin, 0);
  } else {
    zwlr_layer_surface_v1_set_margin(self->layer, margin, 0, 0, 0);
  }
}

static void launcher_frame_callback(void* data, struct wl_callback* cb, uint32_t time) {
  (void)time;

  launcher_t* self = (launcher_t*)data;

  wl_callback_destroy(cb);
  self->frame_callback = NULL;

  launcher_render(self);
}

static const struct wl_callback_listener launcher_frame_listener = {
    .done = &launcher_frame_callback,
};

//-------------------------------------------------------------------------------------------------
// Layer-surface callbacks.
//-------------------------------------------------------------------------------------------------

static void launcher_layer_surface_configure(void* data,
                                             struct zwlr_layer_surface_v1* surface,
                                             uint32_t serial,
                                             uint32_t w,
                                             uint32_t h) {
  launcher_t* self = (launcher_t*)data;
  zwlr_layer_surface_v1_ack_configure(surface, serial);

  // Only the launcher content takes pointer input, not the shadow.
  self->logical_width = (int)w;
  self->logical_height = (int)h;
  popup_frame_set_logical_surface_size(&self->frame, (int)w, (int)h);
  popup_frame_set_input_region(&self->frame, self->compositor, self->surf, true);

  self->configured = true;
  slide_start(&self->slide);

  launcher_render(self);
}

static void launcher_layer_surface_closed(void* data, struct zwlr_layer_surface_v1* surface) {
  (void)surface;
  launcher_t* self = (launcher_t*)data;
  self->configured = false;
}

static const struct zwlr_layer_surface_v1_listener launcher_layer_surface_listener = {
    .configure = &launcher_layer_surface_configure,
    .closed = &launcher_layer_surface_closed,
};

//-------------------------------------------------------------------------------------------------
// Rendering.
//-------------------------------------------------------------------------------------------------

static void launcher_draw_recent(launcher_t* self, image_t* img, const launcher_layout_t* layout) {
  if (layout->recent_count <= 0) {
    return;
  }

  // Separator line, spanning the full width.
  gfx_blend_rect(img,
                 0,
                 layout->sep_y,
                 self->frame.width,
                 1,
                 color_mean(self->cfg->popup_color_fg, self->cfg->popup_color_bg_bottom));

  for (int i = 0; i < layout->recent_count; ++i) {
    const int cell_x = layout->recent_x + (i * layout->recent_cell);
    if (i == self->recent_selected) {
      gfx_blend_rect(img,
                     cell_x,
                     layout->recent_y,
                     layout->recent_cell,
                     layout->recent_cell,
                     self->cfg->popup_color_focus);
    }

    const image_t* icon =
        self->icons != NULL ? icon_cache_get(self->icons, self->recent[i]->icon) : NULL;
    if (icon != NULL) {
      const int icon_x = cell_x + ((layout->recent_cell - icon->width) / 2);
      const int icon_y = layout->recent_y + ((layout->recent_cell - icon->height) / 2);
      gfx_draw_image(img, icon_x, icon_y, icon);
    }
  }
}

static void launcher_draw(launcher_t* self, image_t* img) {
  gfx_fill_vertical_gradient(img, self->cfg->popup_color_bg_top, self->cfg->popup_color_bg_bottom);

  const launcher_layout_t layout = launcher_compute_layout(self);
  const int font_size = layout.font_size;

  launcher_draw_recent(self, img, &layout);

  // Search text (or a placeholder if empty).
  const char* query = text_edit_text(&self->edit);
  const bool empty = query[0] == 0;
  const char* placeholder =
      self->mode == LAUNCHER_MODE_FILES ? _("Search files...") : _("Search...");
  const char* displayed = empty ? placeholder : query;
  const text_field_style_t field_style = {
      .x = layout.field_x,
      .y = layout.field_y,
      .width = layout.field_w,
      .height = layout.field_h,
      .pad = text_field_pad(font_size),
      .color = self->cfg->popup_color_fg,
      .border_color = self->cfg->popup_color_focus,
      .bg_color = color_mean(self->cfg->popup_color_bg_top, self->cfg->popup_color_bg_bottom),
      .dir = primary_text_dir(displayed),
      .show_caret = !empty,
  };
  text_field_draw(self->txt,
                  img,
                  &field_style,
                  displayed,
                  empty ? 0 : text_edit_cursor(&self->edit),
                  &self->text_scroll);

  // Name/path of the selected item in a dimmed color below the list.
  const color_t dim_color = color_mean(self->cfg->popup_color_fg, self->cfg->popup_color_bg_bottom);
  const int detail_y = layout.name_y + (((layout.row_height * 4) + (font_size * 3)) / 8);
  if (self->mode == LAUNCHER_MODE_FILES) {
    if (self->selected_index >= 0 && self->selected_index < self->result_count) {
      const char* rel =
          file_index_rel_path(self->files, file_index_at_row(self, self->selected_index));
      if (rel != NULL) {
        char label[512];
        format_elided_path(self->txt, "~/", rel, layout.field_w, label, sizeof(label));
        text_renderer_draw_string(self->txt,
                                  img,
                                  label,
                                  self->frame.width / 2,
                                  detail_y,
                                  dim_color,
                                  TEXT_ANCHOR_CENTER,
                                  NULL,
                                  NULL);
      }
    }
  } else {
    const desktop_entry_t* selected = NULL;
    if (self->recent_selected >= 0 && self->recent_selected < layout.recent_count) {
      selected = self->recent[self->recent_selected];
    } else if (self->selected_index >= 0 && self->selected_index < self->result_count) {
      selected = self->results[self->selected_index];
    }
    if (selected != NULL) {
      char label[512];
      launcher_format_label(selected, label, sizeof(label));
      text_renderer_draw_string(self->txt,
                                img,
                                label,
                                self->frame.width / 2,
                                detail_y,
                                dim_color,
                                TEXT_ANCHOR_CENTER,
                                NULL,
                                NULL);
    }
  }

  // Results, or a status message ("Searching..." / "No matches").
  const char* status_msg = NULL;
  if (self->result_count == 0) {
    if (self->mode == LAUNCHER_MODE_FILES && file_index_is_scanning(self->files) &&
        !file_index_has_snapshot(self->files)) {
      status_msg = _("Searching...");
    } else if (!is_empty_query(query)) {
      status_msg = _("No matches");
    }
  }
  if (status_msg != NULL) {
    const int list_height = layout.visible_rows * layout.item_height;
    const int baseline = layout.list_y + ((list_height * 4 + font_size * 3) / 8);
    text_renderer_draw_string(self->txt,
                              img,
                              status_msg,
                              self->frame.width / 2,
                              baseline,
                              self->cfg->popup_color_fg,
                              TEXT_ANCHOR_CENTER,
                              NULL,
                              NULL);
    return;
  }

  const int max_row_text_w = (layout.field_x + layout.field_w - layout.text_pad) - layout.text_x;
  const int visible_rows = self->result_count - self->first_visible < layout.visible_rows
                               ? self->result_count - self->first_visible
                               : layout.visible_rows;
  for (int row = 0; row < visible_rows; ++row) {
    const int index = self->first_visible + row;
    const int row_y = layout.list_y + (row * layout.item_height);
    if (row_y >= self->frame.height) {
      break;
    }

    if (index == self->selected_index && self->recent_selected < 0) {
      gfx_blend_rect(img,
                     layout.field_x,
                     row_y,
                     layout.field_w,
                     layout.item_height,
                     self->cfg->popup_color_focus);
    }

    const image_t* icon = NULL;
    const char* row_text = NULL;
    char text_buffer[512];
    if (self->mode == LAUNCHER_MODE_FILES) {
      const char* rel = file_index_rel_path(self->files, file_index_at_row(self, index));
      icon = resolve_file_icon(self->icons, rel);
      format_elided_path(self->txt, "", rel, max_row_text_w, text_buffer, sizeof(text_buffer));
      row_text = text_buffer;
    } else {
      icon = self->icons != NULL ? icon_cache_get(self->icons, self->results[index]->icon) : NULL;
      row_text = desktop_entry_display_name(self->results[index], text_buffer, sizeof(text_buffer));
    }

    if (icon != NULL) {
      const int icon_y = row_y + ((layout.item_height - icon->height) / 2);
      const int icon_x = layout.icon_x + ((layout.icon_size - icon->width) / 2);
      gfx_draw_image(img, icon_x, icon_y, icon);
    }

    const int row_baseline = (layout.item_height * 4 + font_size * 3) / 8;
    text_renderer_draw_string(self->txt,
                              img,
                              row_text,
                              layout.text_x,
                              row_y + row_baseline,
                              self->cfg->popup_color_fg,
                              TEXT_ANCHOR_LEFT,
                              NULL,
                              NULL);
  }
}

static void launcher_render(launcher_t* self) {
  if (self == NULL || !self->configured) {
    return;
  }

  if (self->frame_callback != NULL) {
    return;
  }

  self->frame_callback = wl_surface_frame(self->surf);
  wl_callback_add_listener(self->frame_callback, &launcher_frame_listener, self);

  if ((self->shm_pool == NULL) || self->got_input_event) {
    const int buf_width = self->frame.surface_width;
    const int buf_height = self->frame.surface_height;

    if (self->shm_pool == NULL || self->pool_width != buf_width ||
        self->pool_height != buf_height) {
      shm_pool_destroy(self->shm_pool);
      self->shm_pool = shm_pool_create(self->shm, buf_width, buf_height);
      self->pool_width = buf_width;
      self->pool_height = buf_height;
    }

    shm_buffer_t* buf = shm_pool_acquire(self->shm_pool, (uintptr_t)self);
    if (buf != NULL) {
      // Only consume the input event once the frame has actually been drawn, so that it is
      // retried on the next frame if no buffer was available.
      self->got_input_event = false;
      if (self->viewport != NULL && self->logical_width > 0 && self->logical_height > 0) {
        wp_viewport_set_destination(self->viewport, self->logical_width, self->logical_height);
      }
      wl_surface_attach(self->surf, buf->wl_buf, 0, 0);

      // Render the launcher into the content area, then round its corners and draw the shadow.
      image_t view = popup_frame_content(&self->frame, buf->img);
      launcher_draw(self, &view);
      popup_frame_finish(&self->frame, buf->img);
      wl_surface_damage_buffer(self->surf, 0, 0, buf_width, buf_height);
    } else {
      // No buffer available; retry on the next frame.
      self->got_input_event = true;
    }
  }

  int offset = 0;
  if (slide_update(&self->slide, &offset)) {
    launcher_apply_margin(self, offset);
  }

  wl_surface_commit(self->surf);
}

//-------------------------------------------------------------------------------------------------
// Public API.
//-------------------------------------------------------------------------------------------------

static launcher_t* launcher_create_internal(struct wl_compositor* compositor,
                                            struct zwlr_layer_shell_v1* layer_shell,
                                            struct wp_viewporter* viewporter,
                                            struct wl_output* output,
                                            struct wl_shm* shm,
                                            int output_width,
                                            int output_height,
                                            int bar_height,
                                            int scale_120,
                                            text_renderer_t* txt,
                                            box_shadow_t* shadow,
                                            const config_t* cfg,
                                            icon_theme_t* theme,
                                            enum launcher_mode_t mode,
                                            desktop_database_t* db,
                                            file_index_t* files,
                                            const char* initial_query) {
  if (compositor == NULL || layer_shell == NULL || viewporter == NULL || shm == NULL ||
      txt == NULL || cfg == NULL) {
    return NULL;
  }
  if ((mode == LAUNCHER_MODE_APPS && db == NULL) ||
      (mode == LAUNCHER_MODE_FILES && files == NULL)) {
    return NULL;
  }

  scale_120 = wayland_scale_normalize(scale_120);
  const int buf_output_width = wayland_scale_to_buffer(output_width, scale_120);
  const int buf_output_height = wayland_scale_to_buffer(output_height, scale_120);
  const int buf_bar_height = wayland_scale_to_buffer(bar_height, scale_120);
  const int min_width = wayland_scale_to_buffer(LAUNCHER_MIN_WIDTH, scale_120);
  const int max_width = wayland_scale_to_buffer(LAUNCHER_MAX_WIDTH, scale_120);

  // Collect the most frequently/recently launched apps that are still installed (app mode only).
  desktop_entry_t* recent[LAUNCHER_MAX_RECENT_APPS];
  int recent_count = 0;
  char* history_path = NULL;
  if (mode == LAUNCHER_MODE_APPS) {
    history_path = launch_history_default_path();
    const int max_recent = cfg->launcher_recent_apps < LAUNCHER_MAX_RECENT_APPS
                               ? cfg->launcher_recent_apps
                               : LAUNCHER_MAX_RECENT_APPS;
    if (max_recent > 0) {
      launch_history_t* history = launch_history_load(history_path);
      const int history_count = launch_history_count(history);
      for (int i = 0; i < history_count && recent_count < max_recent; ++i) {
        desktop_entry_t* entry = desktop_database_find(db, launch_history_id(history, i));
        if (entry != NULL) {
          recent[recent_count++] = entry;
        }
      }
      launch_history_destroy(history);
    }
  }

  // In app mode, widen the launcher to fit the configured number of recent apps (up to max width).
  const int font_size = text_renderer_font_size(txt);
  int width = (buf_output_width * LAUNCHER_WIDTH_PERC + 50) / 100;
  width = clamp_int(width, min_width, max_width);
  if (mode == LAUNCHER_MODE_APPS) {
    const launcher_layout_t base_layout = compute_layout(font_size, width, cfg, 0);
    const int recent_width =
        (2 * base_layout.pad_x) + (cfg->launcher_recent_apps * base_layout.recent_cell);
    if (recent_width > width) {
      width = recent_width < max_width ? recent_width : max_width;
    }
  }
  if (buf_output_width > 0 && width > buf_output_width) {
    width = buf_output_width;
  }
  if (width < 1) {
    width = 1;
  }

  const launcher_layout_t layout = compute_layout(font_size, width, cfg, recent_count);
  int height = layout.height;
  if (buf_output_height > buf_bar_height) {
    const int max_height = buf_output_height - buf_bar_height;
    if (height > max_height) {
      height = max_height;
    }
  }
  if (height < 1) {
    height = 1;
  }

  launcher_t* self = (launcher_t*)calloc(1, sizeof(*self));
  if (self == NULL) {
    free(history_path);
    return NULL;
  }

  *self = (launcher_t){
      .compositor = compositor,
      .layer_shell = layer_shell,
      .output = output,
      .shm = shm,
      .txt = txt,
      .cfg = cfg,
      .mode = mode,
      .db = db,
      .files = files,
      .scale_120 = scale_120,
      .selected_index = -1,
      .history_path = history_path,
      .recent_count = recent_count,
      .recent_selected = -1,
  };
  popup_frame_init(&self->frame, shadow, GFX_CORNERS_ALL);
  popup_frame_set_scale(&self->frame, scale_120);
  int logical_w = 0;
  int logical_h = 0;
  (void)popup_frame_set_content_size_aligned(&self->frame, width, height, &logical_w, &logical_h);
  self->logical_width = logical_w;
  self->logical_height = logical_h;
  for (int i = 0; i < recent_count; ++i) {
    self->recent[i] = recent[i];
  }

  if (mode == LAUNCHER_MODE_FILES) {
    const int result_capacity = cfg->launcher_max_results;
    self->file_results = (int*)malloc(sizeof(int) * (size_t)result_capacity);
    if (self->file_results == NULL) {
      launcher_destroy(self);
      return NULL;
    }
    self->result_capacity = result_capacity;
  } else {
    // Allocate the results array (large enough for either the full app list or max_results).
    const int app_count = desktop_database_app_count(db);
    const int result_capacity =
        app_count > cfg->launcher_max_results ? app_count : cfg->launcher_max_results;
    self->results = (desktop_entry_t**)malloc(sizeof(desktop_entry_t*) * (size_t)result_capacity);
    if (self->results == NULL) {
      launcher_destroy(self);
      return NULL;
    }
    self->result_capacity = result_capacity;
  }

  text_edit_init(&self->edit);
  self->icons = icon_cache_create_with_theme(layout.icon_size, theme);
  if (initial_query != NULL) {
    text_edit_insert(&self->edit, initial_query);
  }
  if (mode == LAUNCHER_MODE_FILES) {
    file_index_set_callback(files, launcher_on_files_updated, self);
    file_index_ensure_fresh(files);
  }
  launcher_refresh_results(self);

  struct wl_surface* surf = wl_compositor_create_surface(compositor);
  if (surf == NULL) {
    launcher_destroy(self);
    return NULL;
  }
  self->surf = surf;

  self->viewport = wp_viewporter_get_viewport(viewporter, surf);
  if (self->viewport == NULL) {
    launcher_destroy(self);
    return NULL;
  }

  struct zwlr_layer_surface_v1* layer = zwlr_layer_shell_v1_get_layer_surface(
      layer_shell, surf, output, ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY, "minibar-launcher");
  if (layer == NULL) {
    launcher_destroy(self);
    return NULL;
  }

  self->layer = layer;

  // Open the launcher at the same edge as the bar, at a distance from the bar. It slides into
  // place from the bar.
  self->at_bottom = cfg->bar_position == BAR_POSITION_BOTTOM;
  self->margin = buf_bar_height > 0 ? buf_bar_height : 0;
  slide_init(&self->slide, 2 * font_size, LAUNCHER_SLIDE_MS);
  zwlr_layer_surface_v1_set_anchor(
      layer,
      self->at_bottom ? ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM : ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP);
  launcher_apply_margin(self, slide_offset(&self->slide));
  zwlr_layer_surface_v1_set_size(layer, (uint32_t)logical_w, (uint32_t)logical_h);
  zwlr_layer_surface_v1_set_exclusive_zone(layer, 0);
  zwlr_layer_surface_v1_set_keyboard_interactivity(
      layer, ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_EXCLUSIVE);

  zwlr_layer_surface_v1_add_listener(layer, &launcher_layer_surface_listener, self);
  wl_surface_commit(surf);

  return self;
}

launcher_t* launcher_create(struct wl_compositor* compositor,
                            struct zwlr_layer_shell_v1* layer_shell,
                            struct wp_viewporter* viewporter,
                            struct wl_output* output,
                            struct wl_shm* shm,
                            int output_width,
                            int output_height,
                            int bar_height,
                            int scale_120,
                            text_renderer_t* txt,
                            box_shadow_t* shadow,
                            const config_t* cfg,
                            icon_theme_t* theme,
                            desktop_database_t* db,
                            const char* initial_query) {
  return launcher_create_internal(compositor,
                                  layer_shell,
                                  viewporter,
                                  output,
                                  shm,
                                  output_width,
                                  output_height,
                                  bar_height,
                                  scale_120,
                                  txt,
                                  shadow,
                                  cfg,
                                  theme,
                                  LAUNCHER_MODE_APPS,
                                  db,
                                  NULL,
                                  initial_query);
}

launcher_t* launcher_create_files(struct wl_compositor* compositor,
                                  struct zwlr_layer_shell_v1* layer_shell,
                                  struct wp_viewporter* viewporter,
                                  struct wl_output* output,
                                  struct wl_shm* shm,
                                  int output_width,
                                  int output_height,
                                  int bar_height,
                                  int scale_120,
                                  text_renderer_t* txt,
                                  box_shadow_t* shadow,
                                  const config_t* cfg,
                                  icon_theme_t* theme,
                                  file_index_t* files) {
  return launcher_create_internal(compositor,
                                  layer_shell,
                                  viewporter,
                                  output,
                                  shm,
                                  output_width,
                                  output_height,
                                  bar_height,
                                  scale_120,
                                  txt,
                                  shadow,
                                  cfg,
                                  theme,
                                  LAUNCHER_MODE_FILES,
                                  NULL,
                                  files,
                                  NULL);
}

enum launcher_mode_t launcher_mode(const launcher_t* self) {
  return self != NULL ? self->mode : LAUNCHER_MODE_APPS;
}

void launcher_destroy(launcher_t* self) {
  if (self == NULL) {
    return;
  }

  if (self->files != NULL) {
    file_index_set_callback(self->files, NULL, NULL);
  }

  if (self->frame_callback != NULL) {
    wl_callback_destroy(self->frame_callback);
    self->frame_callback = NULL;
  }

  if (self->shm_pool != NULL) {
    shm_pool_destroy(self->shm_pool);
    self->shm_pool = NULL;
  }

  icon_cache_destroy(self->icons);
  self->icons = NULL;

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

  if (self->results != NULL) {
    free((void*)self->results);
    self->results = NULL;
  }
  if (self->file_results != NULL) {
    free((void*)self->file_results);
    self->file_results = NULL;
  }

  free(self->history_path);
  free(self);
}

struct wl_surface* launcher_get_surface(launcher_t* self) {
  return self != NULL ? self->surf : NULL;
}

void launcher_pointer_enter(launcher_t* self, double x, double y) {
  launcher_pointer_move(self, x, y);
}

void launcher_pointer_leave(launcher_t* self) {
  (void)self;
}

void launcher_pointer_move(launcher_t* self, double x, double y) {
  if (self == NULL) {
    return;
  }

  int bx = wayland_scale_double_to_buffer(x, self->scale_120);
  int by = wayland_scale_double_to_buffer(y, self->scale_120);
  popup_frame_to_content(&self->frame, &bx, &by);
  self->mouse_x = bx;
  self->mouse_y = by;

  const int index = launcher_row_at_pos(self, bx, by);
  if (index >= 0) {
    launcher_select_recent(self, -1);
    if (index != self->selected_index) {
      self->selected_index = index;
      launcher_mark_dirty(self);
    }
    return;
  }

  const int recent_index = launcher_recent_at_pos(self, bx, by);
  if (recent_index >= 0) {
    launcher_select_recent(self, recent_index);
  }
}

bool launcher_pointer_click(launcher_t* self, enum mouse_button_t button, bool press) {
  if (self == NULL || !press || button != MOUSE_BTN_LEFT) {
    return false;
  }

  const int recent_index = launcher_recent_at_pos(self, self->mouse_x, self->mouse_y);
  if (recent_index >= 0) {
    launcher_select_recent(self, recent_index);
    return launcher_launch_recent(self, recent_index);
  }

  const int index = launcher_row_at_pos(self, self->mouse_x, self->mouse_y);
  if (index < 0) {
    return false;
  }

  self->selected_index = index;
  launcher_select_recent(self, -1);
  launcher_mark_dirty(self);
  return launcher_launch_result(self, index);
}

void launcher_pointer_scroll(launcher_t* self, int steps) {
  if (self == NULL || steps == 0 || self->result_count <= 0) {
    return;
  }

  const int visible_rows = launcher_visible_rows(self);
  const int max_first = self->result_count - visible_rows;
  const int new_first = clamp_int(self->first_visible - steps, 0, max_first);
  if (new_first == self->first_visible) {
    return;
  }

  self->first_visible = new_first;
  const int hover = launcher_row_at_pos(self, self->mouse_x, self->mouse_y);
  if (hover >= 0) {
    launcher_select_recent(self, -1);
    self->selected_index = hover;
  } else if (self->selected_index >= 0) {
    self->selected_index = clamp_int(
        self->selected_index, self->first_visible, self->first_visible + visible_rows - 1);
  }
  launcher_mark_dirty(self);
}

bool launcher_key(launcher_t* self, const key_event_t* event) {
  if (self == NULL || event == NULL) {
    return false;
  }

  // Up/Down navigate the search results and Left/Right navigate the recent apps row. Switching
  // between the two starts over from the first item. Without a recent apps row, Left/Right move
  // the text cursor instead.
  const bool has_recent = launcher_visible_recent_count(self) > 0;
  const bool in_recent = self->recent_selected >= 0;
  switch (event->key) {
    case KEY_CODE_UP:
    case KEY_CODE_DOWN:
      if (in_recent) {
        launcher_select_recent(self, -1);
        self->selected_index = self->result_count > 0 ? 0 : -1;
        launcher_update_scroll(self);
      } else if (self->result_count > 0) {
        const int step = event->key == KEY_CODE_UP ? -1 : 1;
        launcher_select(self, self->selected_index < 0 ? 0 : self->selected_index + step);
      }
      return false;
    case KEY_CODE_LEFT:
    case KEY_CODE_RIGHT:
      if (in_recent) {
        const int step = event->key == KEY_CODE_LEFT ? -1 : 1;
        launcher_select_recent(
            self,
            clamp_int(self->recent_selected + step, 0, launcher_visible_recent_count(self) - 1));
      } else if (has_recent) {
        launcher_select_recent(self, 0);
      } else if (event->key == KEY_CODE_LEFT ? text_edit_left(&self->edit)
                                             : text_edit_right(&self->edit)) {
        launcher_mark_dirty(self);
      }
      return false;
    case KEY_CODE_ENTER:
      return in_recent ? launcher_launch_recent(self, self->recent_selected)
                       : launcher_activate_selected(self);
    case KEY_CODE_ESCAPE:
      return true;
    case KEY_CODE_NONE:
      // Typing gives focus back to the search results.
      if (event->text[0] != 0) {
        launcher_select_recent(self, -1);
      }
      break;
    default:
      // Any other (editing) key gives focus back to the search results.
      launcher_select_recent(self, -1);
      break;
  }

  switch (event->key) {
    case KEY_CODE_HOME:
      if (text_edit_home(&self->edit)) {
        launcher_mark_dirty(self);
      }
      return false;
    case KEY_CODE_END:
      if (text_edit_end(&self->edit)) {
        launcher_mark_dirty(self);
      }
      return false;
    case KEY_CODE_BACKSPACE:
      if (text_edit_backspace(&self->edit)) {
        launcher_refresh_results(self);
      }
      return false;
    case KEY_CODE_DELETE:
      if (text_edit_delete(&self->edit)) {
        launcher_refresh_results(self);
      }
      return false;
    default:
      break;
  }

  if (event->text[0] != 0 && !event->ctrl && !event->alt && !event->super) {
    if (text_edit_insert(&self->edit, event->text)) {
      launcher_refresh_results(self);
    }
  }

  return false;
}
