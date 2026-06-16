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

#include "../gfx/gfx.h"
#include "../gfx/icon_makers.h"
#include "../ini.h"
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

typedef struct {
  const char* filename;  // .desktop filename.
  int app_id;            // Only one item with the same app_id will be used.
} whitelist_item_t;

// Opinionated list of apps, with a preference for lightweight yet feature rich alternatives.
static const whitelist_item_t g_whitelist[] = {
    {"firefox.desktop", 1},
    {"ungoogled-chromium.desktop", 1},
    {"chromium.desktop", 1},
    {"chrome.desktop", 1},

    {"foot.desktop", 2},
    {"org.codeberg.dnkl.foot.desktop", 2},
    {"Alacritty.desktop", 2},
    {"kitty.desktop", 2},
    {"debian-xterm.desktop", 2},
    {"xterm.desktop", 2},

    {"pcmanfm.desktop", 3},
    {"thunar.desktop", 3},
    {"nemo.desktop", 3},

    {"libreoffice-writer.desktop", 4},
    {"libreoffice-calc.desktop", 5},
    {"libreoffice-impress.desktop", 6},
    {"gimp.desktop", 7},
    {"org.inkscape.Inkscape.desktop", 8},
};
#define WHITELIST_SIZE (sizeof(g_whitelist) / sizeof(g_whitelist[0]))

//-------------------------------------------------------------------------------------------------
// Helpers.
//-------------------------------------------------------------------------------------------------

enum key_l10n_level_t {
  KEY_L10N_NONE = 0,
  KEY_L10N_SHORT = 1,
  KEY_L10N_FULL = 2,
};

static void launch_widget_clear_apps(launch_widget_t* self) {
  for (int k = 0; k < self->app_count; ++k) {
    free(self->apps[k].exec);
    free(self->apps[k].caption);
  }
  self->app_count = 0;
}

static char* make_caption(const char* generic_name, const char* name, const char* desktop_name) {
  char* caption = NULL;

  if (name != NULL && generic_name != NULL) {
    size_t len = strlen(name) + strlen(generic_name) + 5;
    caption = (char*)malloc(len);
    snprintf(caption, len, "%s (%s)", name, generic_name);
  } else if (name != NULL) {
    caption = strdup(name);
  } else if (generic_name != NULL) {
    caption = strdup(generic_name);
  } else {
    const char* dot = strchr(desktop_name, '.');
    size_t stem_len = dot ? (size_t)(dot - desktop_name) : strlen(desktop_name);
    caption = strndup(desktop_name, stem_len);
  }

  return caption;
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
  char gn_key_full[128];
  char gn_key_short[128];
  if (locale_full[0] != 0) {
    snprintf(n_key_full, sizeof(n_key_full), "Desktop Entry.Name[%s]", locale_full);
    snprintf(gn_key_full, sizeof(gn_key_full), "Desktop Entry.GenericName[%s]", locale_full);
  } else {
    n_key_full[0] = 0;
    gn_key_full[0] = 0;
  }
  if (locale_short[0] != 0) {
    snprintf(n_key_short, sizeof(n_key_short), "Desktop Entry.Name[%s]", locale_short);
    snprintf(gn_key_short, sizeof(gn_key_short), "Desktop Entry.GenericName[%s]", locale_short);
  } else {
    n_key_short[0] = 0;
    gn_key_short[0] = 0;
  }

  int last_found_app_id = -1;
  for (size_t i = 0; i < WHITELIST_SIZE && self->app_count < MAX_APPS; i++) {
    char* path = find_desktop_file(g_whitelist[i].filename);
    if (path == NULL) {
      continue;
    }

    // Only include apps of the same id once.
    if (g_whitelist[i].app_id == last_found_app_id) {
      continue;
    }

    ini_t* ini = ini_open(path);
    free(path);
    if (ini == NULL) {
      continue;
    }

    char* exec = NULL;

    char* name = NULL;
    enum key_l10n_level_t name_l10n_level = KEY_L10N_NONE;

    char* generic_name = NULL;
    enum key_l10n_level_t generic_name_l10n_level = KEY_L10N_NONE;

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
      if (name_l10n_level <= KEY_L10N_FULL && n_key_full[0] != 0 && ini_is_key(ini, n_key_full)) {
        free(name);
        name = strdup(ini_as_str(ini));
        name_l10n_level = KEY_L10N_FULL;
      }
      if (name_l10n_level <= KEY_L10N_SHORT && n_key_short[0] != 0 &&
          ini_is_key(ini, n_key_short)) {
        free(name);
        name = strdup(ini_as_str(ini));
        name_l10n_level = KEY_L10N_SHORT;
      }

      // Extract GenericName - higher internationalization levels have priority.
      if (generic_name_l10n_level <= KEY_L10N_NONE &&
          ini_is_key(ini, "Desktop Entry.GenericName")) {
        free(generic_name);
        generic_name = strdup(ini_as_str(ini));
        generic_name_l10n_level = KEY_L10N_NONE;
      }
      if (generic_name_l10n_level <= KEY_L10N_FULL && gn_key_full[0] != 0 &&
          ini_is_key(ini, gn_key_full)) {
        free(generic_name);
        generic_name = strdup(ini_as_str(ini));
        generic_name_l10n_level = KEY_L10N_FULL;
      }
      if (generic_name_l10n_level <= KEY_L10N_SHORT && gn_key_short[0] != 0 &&
          ini_is_key(ini, gn_key_short)) {
        free(generic_name);
        generic_name = strdup(ini_as_str(ini));
        generic_name_l10n_level = KEY_L10N_SHORT;
      }
    }

    ini_close(ini);

    if (exec == NULL) {
      free(name);
      free(generic_name);
      continue;
    }

    // Append the new app description.
    char* clean_exec = strip_exec_field_codes(exec);
    char* caption = make_caption(generic_name, name, g_whitelist[i].filename);
    if (clean_exec != NULL && caption != NULL) {
      application_t app = {.exec = clean_exec, .caption = caption};
      self->apps[self->app_count++] = app;
      last_found_app_id = g_whitelist[i].app_id;
    } else {
      free(clean_exec);
      free(caption);
    }

    free(name);
    free(generic_name);
    free(exec);
  }

  if (self->app_count > 0) {
    self->menu_items = menu_items_create(self->app_count);
    for (int k = 0; k < self->app_count; ++k) {
      application_t* app = &self->apps[k];
      menu_items_append(self->menu_items, app->caption, launch_widget_action_launch, app);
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
              .cfg = cfg,
              .txt = txt,
              .cluster = cluster,
          },
  };

  LOG_INFO("launch widget created");

  return (widget_t*)self;
}
