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

#include <langinfo.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include <base/color.h>
#include <base/hash_utils.h>
#include <base/i18n.h>
#include <base/wake.h>
#include <config/config.h>
#include <gfx/gfx.h>
#include <gfx/image.h>
#include <system/sys_utils.h>
#include <system/wall_clock.h>
#include <text/text_renderer.h>
#include <ui/menu_items.h>
#include <ui/widget.h>

#define LOG_MODULE "clock_widget"
#define LOG_ENABLE_DBG 0
#include <base/log.h>

#define MAX_DATE_STR_LEN 128

// Calendar grid: a week number column and seven day columns, and a title row, a weekday header row
// and six week rows (enough for any month).
#define CAL_COLUMNS 8
#define CAL_ROWS 8
#define CAL_WEEKS 6

#define MAX_MENU_ITEMS 2

typedef struct {
  widget_t base;
  char date_str[MAX_DATE_STR_LEN];
  struct tm today;            // The current date (refreshed by update()).
  uint64_t next_update_ms;    // When the shown time changes next (monotonic time).
  uint32_t clock_generation;  // The wall clock generation that the shown time is from.
  char* tool;                 // Calendar tool command (NULL if none).
  menu_items_t* menu_items;   // Menu items below the calendar.

  // Calendar state.
  int month_offset;   // The displayed month, relative to the current month.
  int first_weekday;  // First day of the week (0 = Sunday).

  // Calendar layout (set by measure() and draw()).
  int cell_w;  // Width of a grid cell.
  int row_h;   // Height of a grid row.
  int grid_x;  // Left edge of the grid, relative to the content area.
} clock_widget_t;

//-------------------------------------------------------------------------------------------------
// Calendar helpers.
//-------------------------------------------------------------------------------------------------

static char* resolve_tool(const config_t* cfg) {
  // Common calendar applications, in priority order.
  static const char* const candidates[] = {
      "gnome-calendar",
      "merkuro-calendar",
      "korganizer",
      "evolution -c calendar",
      NULL,
  };
  return sys_find_tool(cfg->clock_tool, candidates);
}

static void clock_widget_action_open_calendar(widget_t* base, void* user_data) {
  (void)user_data;
  clock_widget_t* self = (clock_widget_t*)base;
  if (self == NULL || self->tool == NULL) {
    return;
  }

  sys_launch_program(self->tool, NULL, false);
}

// Get the date of a day of a month. Out of range months and days are normalized (e.g. day 0 is the
// last day of the previous month), and the day of the week and of the year are set.
static struct tm get_date(int year, int month, int day) {
  // Use noon, to stay clear of daylight saving time transitions.
  struct tm tm = {
      .tm_year = year - 1900, .tm_mon = month - 1, .tm_mday = day, .tm_hour = 12, .tm_isdst = -1};
  (void)mktime(&tm);
  return tm;
}

// Get the first day of the week according to the LC_TIME locale (0 = Sunday).
static int get_locale_first_weekday(void) {
#ifdef __GLIBC__
  // _NL_TIME_FIRST_WEEKDAY is the first day of the week, where 1 is the day of the week of the
  // date given by _NL_TIME_WEEK_1STDAY (encoded as the integer YYYYMMDD).
  union {
    const char* string;
    unsigned int word;
  } week_1stday;
  week_1stday.string = nl_langinfo(_NL_TIME_WEEK_1STDAY);
  const int first_weekday = (int)nl_langinfo(_NL_TIME_FIRST_WEEKDAY)[0];
  const int ymd = (int)week_1stday.word;
  if (first_weekday >= 1 && first_weekday <= 7 && ymd > 10000101) {
    const struct tm tm = get_date(ymd / 10000, (ymd / 100) % 100, ymd % 100);
    return (tm.tm_wday + first_weekday - 1) % 7;
  }
#endif
  // Default to Monday (ISO 8601).
  return 1;
}

// Format the title of a month (e.g. "November 2026").
static void format_month_title(char* buf, size_t size, const struct tm* tm) {
#ifdef __GLIBC__
  // %OB is the stand-alone month name (e.g. nominative instead of genitive case).
  const char* fmt = "%OB %Y";
#else
  const char* fmt = "%B %Y";
#endif
  if (strftime(buf, size, fmt, tm) == 0) {
    buf[0] = 0;
  }
}

// Format the abbreviated name of a weekday (0 = Sunday).
static void format_weekday(char* buf, size_t size, int weekday) {
  struct tm tm = {.tm_wday = weekday};
  if (strftime(buf, size, "%a", &tm) == 0) {
    buf[0] = 0;
  }
}

// Draw a string centered in a grid cell.
static void draw_cell_text(text_renderer_t* txt,
                           image_t* img,
                           const char* str,
                           int x,
                           int y,
                           int w,
                           int h,
                           color_t color) {
  const int base_y = y + (((h * 4) + (text_renderer_font_size(txt) * 3)) / 8);
  text_renderer_draw_string(
      txt, img, str, x + (w / 2), base_y, color, TEXT_ANCHOR_CENTER, NULL, NULL);
}

//-------------------------------------------------------------------------------------------------
// Menu content (calendar) implementation.
//-------------------------------------------------------------------------------------------------

static void calendar_reset(widget_t* base) {
  clock_widget_t* self = (clock_widget_t*)base;
  self->month_offset = 0;
  self->first_weekday = get_locale_first_weekday();
}

static void calendar_measure(widget_t* base, text_renderer_t* txt, int* width, int* height) {
  clock_widget_t* self = (clock_widget_t*)base;
  const int font_size = text_renderer_font_size(txt);

  // The cells must fit two digits and the weekday names.
  int max_text_w = text_renderer_measure_string(txt, "88");
  for (int wd = 0; wd < 7; ++wd) {
    char name[64];
    format_weekday(name, sizeof(name), wd);
    const int w = text_renderer_measure_string(txt, name);
    max_text_w = (w > max_text_w) ? w : max_text_w;
  }
  self->cell_w = max_text_w + ((font_size * 2) / 3);
  self->row_h = (font_size * 3) / 2;

  // The title (between the navigation arrows) must fit all month names.
  int grid_w = CAL_COLUMNS * self->cell_w;
  for (int month = 1; month <= 12; ++month) {
    char title[128];
    const struct tm tm = {.tm_year = 100, .tm_mon = month - 1, .tm_mday = 1};
    format_month_title(title, sizeof(title), &tm);
    const int w = text_renderer_measure_string(txt, title) + (2 * self->cell_w);
    grid_w = (w > grid_w) ? w : grid_w;
  }

  *width = grid_w;
  *height = CAL_ROWS * self->row_h;
}

// Get the navigation arrow in the title row that the pointer is over: 0 (previous month),
// 1 (next month) or -1 (none).
static int calendar_hovered_arrow(const clock_widget_t* self, int mouse_x, int mouse_y) {
  if (mouse_y < 0 || mouse_y >= self->row_h || self->cell_w <= 0) {
    return -1;
  }
  const int mx = mouse_x - self->grid_x;
  const int col = (mx >= 0) ? (mx / self->cell_w) : -1;
  if (col == 0) {
    return 0;
  }
  if (col == CAL_COLUMNS - 1) {
    return 1;
  }
  return -1;
}

static uint64_t calendar_visual_hash(widget_t* base, int mouse_x, int mouse_y) {
  clock_widget_t* self = (clock_widget_t*)base;
  uint64_t h = hash_combine_int(0, self->month_offset);
  h = hash_combine_int(h, self->today.tm_year);
  h = hash_combine_int(h, self->today.tm_yday);
  h = hash_combine_int(h, calendar_hovered_arrow(self, mouse_x, mouse_y));
  return h;
}

static void calendar_draw(widget_t* base,
                          image_t* img,
                          text_renderer_t* txt,
                          int x,
                          int y,
                          int width,
                          int mouse_x,
                          int mouse_y) {
  clock_widget_t* self = (clock_widget_t*)base;
  const config_t* cfg = self->base.cfg;
  const int cell_w = self->cell_w;
  const int row_h = self->row_h;

  // Colors.
  const color_t color_fg = cfg->popup_color_fg;
  const color_t color_dim = color_mean(cfg->popup_color_fg, cfg->popup_color_bg_bottom);
  const color_t color_label = color_mean(color_fg, color_dim);

  // Center the grid in the content area.
  self->grid_x = (width - (CAL_COLUMNS * cell_w)) / 2;
  const int x0 = x + self->grid_x;

  // Determine the displayed month.
  const struct tm today = self->today;
  const struct tm first = get_date(today.tm_year + 1900, today.tm_mon + 1 + self->month_offset, 1);
  const int year = first.tm_year + 1900;
  const int month = first.tm_mon + 1;

  // Title row: navigation arrows and the month title.
  const int hovered_arrow = calendar_hovered_arrow(self, mouse_x, mouse_y);
  if (hovered_arrow >= 0) {
    const int col = (hovered_arrow == 0) ? 0 : (CAL_COLUMNS - 1);
    gfx_blend_rect(img, x0 + (col * cell_w), y, cell_w, row_h, cfg->popup_color_focus);
  }
  draw_cell_text(txt, img, "‹", x0, y, cell_w, row_h, color_fg);
  draw_cell_text(txt, img, "›", x0 + ((CAL_COLUMNS - 1) * cell_w), y, cell_w, row_h, color_fg);
  char title[128];
  format_month_title(title, sizeof(title), &first);
  draw_cell_text(txt, img, title, x, y, width, row_h, color_fg);

  // Weekday header row.
  int row_y = y + row_h;
  for (int col = 0; col < 7; ++col) {
    char name[64];
    format_weekday(name, sizeof(name), (self->first_weekday + col) % 7);
    draw_cell_text(txt, img, name, x0 + ((col + 1) * cell_w), row_y, cell_w, row_h, color_label);
  }

  // Week rows, starting with the week that contains the first day of the month.
  int day = 1 - (((first.tm_wday - self->first_weekday) + 7) % 7);
  const int monday_col = ((1 - self->first_weekday) + 7) % 7;
  for (int week = 0; week < CAL_WEEKS; ++week) {
    row_y += row_h;

    // ISO 8601 week number (the week of the Monday in this row).
    char str[16];
    const struct tm monday = get_date(year, month, day + monday_col);
    if (strftime(str, sizeof(str), "%V", &monday) == 0) {
      str[0] = 0;
    }
    const char* week_str = (str[0] == '0') ? &str[1] : str;  // Drop the zero padding.
    draw_cell_text(txt, img, week_str, x0, row_y, cell_w, row_h, color_label);

    for (int col = 1; col < CAL_COLUMNS; ++col, ++day) {
      const struct tm date = get_date(year, month, day);
      const int cell_x = x0 + (col * cell_w);
      if (date.tm_year == today.tm_year && date.tm_yday == today.tm_yday) {
        gfx_blend_rect(img, cell_x, row_y, cell_w, row_h, cfg->popup_color_focus);
      }
      (void)snprintf(str, sizeof(str), "%d", date.tm_mday);
      draw_cell_text(txt,
                     img,
                     str,
                     cell_x,
                     row_y,
                     cell_w,
                     row_h,
                     (date.tm_mon == first.tm_mon) ? color_fg : color_dim);
    }
  }
}

static void calendar_navigate(widget_t* base, enum menu_content_nav_t nav) {
  clock_widget_t* self = (clock_widget_t*)base;
  switch (nav) {
    case MENU_CONTENT_NAV_PREV:
      self->month_offset--;
      break;
    case MENU_CONTENT_NAV_NEXT:
      self->month_offset++;
      break;
    case MENU_CONTENT_NAV_HOME:
      self->month_offset = 0;
      break;
  }
}

static bool calendar_click(widget_t* base, int x, int y) {
  clock_widget_t* self = (clock_widget_t*)base;

  // Only the title row is clickable: the arrows change the month, and the title goes back to the
  // current month.
  if (y >= self->row_h) {
    return false;
  }
  const int mx = x - self->grid_x;
  const int col = (mx >= 0) ? (mx / self->cell_w) : -1;
  if (col == 0) {
    calendar_navigate(base, MENU_CONTENT_NAV_PREV);
  } else if (col == CAL_COLUMNS - 1) {
    calendar_navigate(base, MENU_CONTENT_NAV_NEXT);
  } else {
    calendar_navigate(base, MENU_CONTENT_NAV_HOME);
  }
  return false;
}

static const menu_content_t s_calendar = {
    .reset = calendar_reset,
    .measure = calendar_measure,
    .draw = calendar_draw,
    .visual_hash = calendar_visual_hash,
    .click = calendar_click,
    .navigate = calendar_navigate,
};

//-------------------------------------------------------------------------------------------------
// Interface implementation.
//-------------------------------------------------------------------------------------------------

static void clock_widget_destroy(widget_t* base) {
  clock_widget_t* self = (clock_widget_t*)base;
  if (self == NULL) {
    return;
  }

  wall_clock_unwatch();
  menu_items_destroy(self->menu_items);
  free(self->tool);
  free(self);

  LOG_INFO("clock widget destroyed");
}

static void clock_widget_update(widget_t* base, uint64_t now_ms) {
  clock_widget_t* self = (clock_widget_t*)base;
  if (self == NULL) {
    return;
  }

  // The shown time only changes when the wall clock reaches the next second or minute (depending
  // on the format), or when the wall clock jumps. Ask to be called again by then.
  const uint32_t clock_generation = wall_clock_generation();
  if (now_ms < self->next_update_ms && clock_generation == self->clock_generation) {
    wake_at(self->next_update_ms);
    return;
  }
  struct timespec now;
  clock_gettime(CLOCK_REALTIME, &now);
  const bool has_seconds = wall_clock_format_has_seconds(self->base.cfg->clock_format);
  self->next_update_ms = now_ms + wall_clock_ms_until_next(&now, !has_seconds);
  self->clock_generation = clock_generation;
  wake_at(self->next_update_ms);

  // Format the current time as a string.
  struct tm tm = *localtime(&now.tv_sec);
  self->today = tm;
  char date_str[MAX_DATE_STR_LEN];
  if (strftime(date_str, sizeof(date_str), self->base.cfg->clock_format, &tm)) {
    memcpy(self->date_str, date_str, MAX_DATE_STR_LEN);
  }
}

static uint64_t clock_widget_visual_hash(widget_t* base) {
  clock_widget_t* self = (clock_widget_t*)base;
  return hash_combine_str(0, self->date_str);
}

static bool clock_widget_draw(widget_t* base, image_t* img, int x_pos) {
  clock_widget_t* self = (clock_widget_t*)base;
  if (self == NULL || img == NULL) {
    return false;
  }

  self->base.x1 = self->base.x2 = -1;
  self->base.has_menu = true;

  // Draw the text centered at the given position.
  int y_pos = widget_text_base_y_pos((widget_t*)self, img);
  text_renderer_draw_string(self->base.txt,
                            img,
                            self->date_str,
                            x_pos,
                            y_pos,
                            self->base.cfg->bar_color_fg,
                            TEXT_ANCHOR_CENTER,
                            &self->base.x1,
                            &self->base.x2);

  return true;
}

static const menu_items_t* clock_widget_get_menu_items(widget_t* base) {
  clock_widget_t* self = (clock_widget_t*)base;
  if (self == NULL || self->menu_items == NULL) {
    return NULL;
  }

  menu_items_clear(self->menu_items);
  if (self->tool != NULL) {
    menu_items_append(self->menu_items, "-", NULL, NULL, MENU_SYMBOL_NONE);
    menu_items_append(self->menu_items,
                      _("Calendar..."),
                      clock_widget_action_open_calendar,
                      NULL,
                      MENU_SYMBOL_NONE);
  }

  return self->menu_items;
}

static void clock_widget_reconfigure(widget_t* base) {
  clock_widget_t* self = (clock_widget_t*)base;
  if (self == NULL) {
    return;
  }

  free(self->tool);
  self->tool = resolve_tool(self->base.cfg);

  // The time format may have changed.
  self->next_update_ms = 0;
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
                               .visual_hash = clock_widget_visual_hash,
                               .get_menu_items = clock_widget_get_menu_items,
                               .reconfigure = clock_widget_reconfigure,
                               .menu_content = &s_calendar,
                               .cfg = cfg,
                               .txt = txt,
                               .cluster = cluster,
                           }};

  self->menu_items = menu_items_create(MAX_MENU_ITEMS);
  self->tool = resolve_tool(cfg);
  wall_clock_watch();
  const time_t now = time(NULL);
  self->today = *localtime(&now);

  LOG_INFO("clock widget created");

  return (widget_t*)self;
}
