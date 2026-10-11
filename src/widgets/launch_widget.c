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

#include "launch_widget.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "../config.h"
#include "../gfx/gfx.h"
#include "../gfx/icon_makers.h"
#include "../ini.h"
#include "../menu_items.h"
#include "../sys_utils.h"

#define LOG_MODULE "launch_widget"
#define LOG_ENABLE_DBG 0
#include "../log.h"

// Maximum number of apps to show in the launch menu.
#define MAX_APPS 32

typedef struct {
  char* exec;
  char* caption;
} application_t;

typedef struct {
  widget_t base;
  icon_t* icon;
  menu_items_t* menu_items;
  application_t apps[MAX_APPS];
  int app_count;
} launch_widget_t;

//-------------------------------------------------------------------------------------------------
// Configuration.
//-------------------------------------------------------------------------------------------------

#define ICON_HEIGHT_PERC 56  // Height of icons (% of bar height).

//-------------------------------------------------------------------------------------------------
// Helpers.
//-------------------------------------------------------------------------------------------------

enum key_l10n_level_t {
  KEY_L10N_NONE = 0,
  KEY_L10N_SHORT = 1,
  KEY_L10N_FULL = 2,
};

static bool str_ends_width(const char* str, const char* ending) {
  const size_t el = strlen(ending);
  const size_t sl = strlen(str);

  if (sl < el) {
    return false;
  }

  for (size_t i = 0; i < el; ++i) {
    if (str[sl - el + i] != ending[i]) {
      return false;
    }
  }

  return true;
}

static void launch_widget_clear_apps(launch_widget_t* self) {
  for (int k = 0; k < self->app_count; ++k) {
    free(self->apps[k].exec);
    free(self->apps[k].caption);
  }
  self->app_count = 0;
}

static char* strip_exec_field_codes(const char* exec) {
  if (exec == NULL) {
    return NULL;
  }

  char* result = strdup(exec);
  if (result == NULL) {
    return NULL;
  }

  char* src = result;
  char* dst = result;

  // Strip field codes from a desktop file Exec string (e.g. %U, %f, %%).
  while (*src != 0) {
    if (*src == '%' && *(src + 1) != 0) {
      char code = *(src + 1);
      if (code == '%') {
        *dst++ = '%';
        src += 2;
      } else if ((code >= 'a' && code <= 'z') || (code >= 'A' && code <= 'Z')) {
        src += 2;
      } else {
        *dst++ = *src++;
      }
    } else {
      *dst++ = *src++;
    }
  }
  *dst = 0;

  // Trim trailing whitespace.
  while (dst > result && (dst[-1] == ' ' || dst[-1] == '\t')) {
    dst--;
  }
  *dst = 0;

  return result;
}

static bool exec_exists_on_path(const char* command) {
  // Extract the exec name from the command line (e.g. "foot" from "foot -T Terminal").
  const char* exec_end = command;
  while (*exec_end != ' ' && *exec_end != '\t' && *exec_end != '\0') {
    exec_end++;
  }
  char* exec_name = strndup(command, (size_t)(exec_end - command));
  if (exec_name == NULL) {
    return false;
  }

  // Check if the exec exists on the PATH.
  bool exec_exists = sys_find_on_path(exec_name);
  free(exec_name);

  return exec_exists;
}

// Find a .desktop file first in ~/.local/share/applications/ then in /usr/share/applications/.
static char* find_desktop_file(const char* name) {
  // Try ~/.local/share/applications/ first.
  const char* home = getenv("HOME");
  if (home != NULL) {
    char path[4096];
    int len = snprintf(path, sizeof(path), "%s/.local/share/applications/%s", home, name);
    if (len > 0 && (size_t)len < sizeof(path) && access(path, F_OK) == 0) {
      return strdup(path);
    }
  }

  // Then try /usr/share/applications/.
  {
    char path[4096];
    int len = snprintf(path, sizeof(path), "/usr/share/applications/%s", name);
    if (len > 0 && (size_t)len < sizeof(path) && access(path, F_OK) == 0) {
      return strdup(path);
    }
  }

  return NULL;
}

//-------------------------------------------------------------------------------------------------
// Menu action.
//-------------------------------------------------------------------------------------------------

static void launch_widget_action_launch(widget_t* base, void* user_data) {
  (void)base;
  application_t* app = (application_t*)user_data;
  if (app != NULL && app->exec != NULL) {
    sys_launch_program(app->exec, true);
  }
}

//-------------------------------------------------------------------------------------------------
// Graphics rendering logic.
//-------------------------------------------------------------------------------------------------

static void launch_widget_refresh_icons(launch_widget_t* self, int img_height) {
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
    self->icon = make_m_icon(icon_height, icon_height);
  }
}

//-------------------------------------------------------------------------------------------------
// Interface implementation.
//-------------------------------------------------------------------------------------------------

static void launch_widget_destroy(widget_t* base) {
  launch_widget_t* self = (launch_widget_t*)base;
  if (self == NULL) {
    return;
  }

  icon_destroy(self->icon);
  menu_items_destroy(self->menu_items);
  launch_widget_clear_apps(self);

  free(self);

  LOG_INFO("launch widget destroyed");
}

static bool launch_widget_update(widget_t* base) {
  (void)base;
  return false;
}

static bool launch_widget_draw(widget_t* base, image_t* img, int x_pos) {
  launch_widget_t* self = (launch_widget_t*)base;

  self->base.x1 = self->base.x2 = -1;
  self->base.clickable = false;

  if (self == NULL || img == NULL) {
    return false;
  }

  launch_widget_refresh_icons(self, img->height);

  self->base.x1 = x_pos;

  if (self->icon != NULL) {
    int y_pos = (img->height - self->icon->height) / 2;
    gfx_draw_icon(img, x_pos, y_pos, self->icon, self->base.cfg->theme_color_fg);
    x_pos += self->icon->width;
  }

  self->base.x2 = x_pos;
  self->base.clickable = true;

  return true;
}

static void launch_widget_reconfigure(widget_t* base) {
  launch_widget_t* self = (launch_widget_t*)base;
  if (self == NULL) {
    return;
  }

  // Invalidate the cached menu so that it is re-parsed from the new configuration.
  menu_items_destroy(self->menu_items);
  self->menu_items = NULL;
  launch_widget_clear_apps(self);
}

static const menu_items_t* launch_widget_get_menu_items(widget_t* base) {
  launch_widget_t* self = (launch_widget_t*)base;
  if (self == NULL) {
    return NULL;
  }

  if (self->menu_items != NULL) {
    return self->menu_items;
  }

  // Parse locale from LANG env var.
  // LANG format: "en_US.UTF-8" → full = "en_US", short = "en".
  char locale_full[64] = "";
  char locale_short[8] = "";
  {
    const char* lang = getenv("LANG");
    if (lang != NULL && lang[0] != 0) {
      const char* dot = strchr(lang, '.');
      size_t len = dot ? (size_t)(dot - lang) : strlen(lang);
      if (len > 0 && len < sizeof(locale_full)) {
        memcpy(locale_full, lang, len);
        locale_full[len] = 0;
      }
      const char* underscore = strchr(locale_full, '_');
      if (underscore != NULL) {
        size_t short_len = (size_t)(underscore - locale_full);
        if (short_len > 0 && short_len < sizeof(locale_short)) {
          memcpy(locale_short, locale_full, short_len);
          locale_short[short_len] = 0;
        }
      }
    }
  }

  launch_widget_clear_apps(self);

  // Pre-build localized key names.
  char n_key_full[128];
  char n_key_short[128];
  if (locale_full[0] != 0) {
    snprintf(n_key_full, sizeof(n_key_full), "Desktop Entry.Name[%s]", locale_full);
  } else {
    n_key_full[0] = 0;
  }
  if (locale_short[0] != 0) {
    snprintf(n_key_short, sizeof(n_key_short), "Desktop Entry.Name[%s]", locale_short);
  } else {
    n_key_short[0] = 0;
  }

  bool found_alternative = false;
  bool has_pending_separator = false;
  const char* menu_str = self->base.cfg->launch_menu;
  while (*menu_str != 0) {
    // Is this an alternative among several alternatives?
    bool is_alternative = false;
    if (*menu_str == '|') {
      is_alternative = true;
      ++menu_str;
    } else {
      found_alternative = false;
    }
    if (*menu_str == ',') {
      ++menu_str;
    }

    // Skip leading whitespace.
    for (; *menu_str != 0 && (unsigned char)*menu_str <= 32U; ++menu_str) {
    }
    const char* begin = menu_str;

    // Find the end of the menu item spec.
    for (; *menu_str != 0 && *menu_str != ',' && *menu_str != '|'; ++menu_str) {
    }
    const char* end = menu_str;

    // Skip trailing whitespace.
    size_t len = (size_t)(end - begin);
    for (; len > 0U && (unsigned char)begin[len - 1] <= 32U; --len) {
    }

    // Extract the menu item spec.
    char menu_item_spec[256];
    if (len >= sizeof(menu_item_spec)) {
      LOG_WARN("too long menu item filename");
      continue;
    }
    memcpy(menu_item_spec, begin, len);
    menu_item_spec[len] = 0;

    // If we already have an alternative for this menu slot, skip this entry.
    if (is_alternative && found_alternative) {
      continue;
    }

    // Is this a separator?
    if (menu_item_spec[0] == '-' && menu_item_spec[1] == 0) {
      has_pending_separator = true;
      found_alternative = true;
      continue;
    }

    char* exec = NULL;
    char* name = NULL;

    if (str_ends_width(menu_item_spec, ".desktop")) {
      // Find and load the desktop file.
      char* path = find_desktop_file(menu_item_spec);
      if (path == NULL) {
        continue;
      }
      ini_t* ini = ini_open(path);
      free(path);
      if (ini == NULL) {
        continue;
      }

      // Parse the desktop file.
      enum key_l10n_level_t name_l10n_level = KEY_L10N_NONE;

      while (ini_next(ini)) {
        if (!ini_has_key_value(ini)) {
          continue;
        }

        // Extract Exec.
        if (ini_is_key(ini, "Desktop Entry.Exec")) {
          free(exec);
          exec = strdup(ini_as_str(ini));
        }

        // Extract Name - higher internationalization levels have priority.
        if (name_l10n_level <= KEY_L10N_NONE && ini_is_key(ini, "Desktop Entry.Name")) {
          free(name);
          name = strdup(ini_as_str(ini));
          name_l10n_level = KEY_L10N_NONE;
        }
        if (name_l10n_level <= KEY_L10N_SHORT && n_key_short[0] != 0 &&
            ini_is_key(ini, n_key_short)) {
          free(name);
          name = strdup(ini_as_str(ini));
          name_l10n_level = KEY_L10N_SHORT;
        }
        if (name_l10n_level <= KEY_L10N_FULL && n_key_full[0] != 0 && ini_is_key(ini, n_key_full)) {
          free(name);
          name = strdup(ini_as_str(ini));
          name_l10n_level = KEY_L10N_FULL;
        }
      }

      ini_close(ini);

      if (name == NULL) {
        // Fallback to the desktop file name without extension.
        const char* dot = strchr(menu_item_spec, '.');
        size_t stem_len = dot ? (size_t)(dot - menu_item_spec) : strlen(menu_item_spec);
        name = strndup(menu_item_spec, stem_len);
      }
    } else {
      // The menu entry is a plain shell command (not a .desktop file).
      const char* colon = strchr(menu_item_spec, ':');
      if (colon != NULL) {
        exec = strndup(menu_item_spec, (size_t)(colon - menu_item_spec));
        name = strdup(colon + 1);
      } else {
        exec = strdup(menu_item_spec);
        name = strdup(menu_item_spec);
      }
    }

    if (exec == NULL || !exec_exists_on_path(exec)) {
      free(exec);
      free(name);
      continue;
    }

    // Append the new app description.
    char* clean_exec = strip_exec_field_codes(exec);
    free(exec);
    if (clean_exec != NULL && name != NULL) {
      // If we have a pending separator, now is the time to insert it.
      if (has_pending_separator) {
        char* caption = strdup("-");
        application_t app = {.exec = NULL, .caption = caption};
        self->apps[self->app_count++] = app;
        has_pending_separator = false;
      }

      // Append the actual app.
      application_t app = {.exec = clean_exec, .caption = name};
      self->apps[self->app_count++] = app;
      found_alternative = true;
    } else {
      free(clean_exec);
      free(name);
    }
  }

  // Create the menu.
  if (self->app_count > 0) {
    self->menu_items = menu_items_create(self->app_count);
    for (int k = 0; k < self->app_count; ++k) {
      application_t* app = &self->apps[k];
      menu_action_t action = (app->exec != NULL) ? launch_widget_action_launch : NULL;
      menu_items_append(self->menu_items, app->caption, action, app, MIS_NONE);
    }
  }

  return self->menu_items;
}

//-------------------------------------------------------------------------------------------------
// Public API.
//-------------------------------------------------------------------------------------------------

widget_t* launch_widget_create(const config_t* cfg,
                               text_renderer_t* txt,
                               enum widget_cluster_t cluster) {
  launch_widget_t* self = (launch_widget_t*)malloc(sizeof(launch_widget_t));
  if (self == NULL) {
    return NULL;
  }
  *self = (launch_widget_t){
      .base =
          (widget_t){
              .destroy = launch_widget_destroy,
              .update = launch_widget_update,
              .draw = launch_widget_draw,
              .get_menu_items = launch_widget_get_menu_items,
              .reconfigure = launch_widget_reconfigure,
              .cfg = cfg,
              .txt = txt,
              .cluster = cluster,
          },
  };

  LOG_INFO("launch widget created");

  return (widget_t*)self;
}
