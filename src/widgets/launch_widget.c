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

#include <widgets/launch_widget.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <base/i18n.h>
#include <base/throttle.h>
#include <base/time_utils.h>
#include <config/config.h>
#include <desktop/desktop_database.h>
#include <desktop/desktop_entry.h>
#include <desktop/file_index.h>
#include <gfx/gfx.h>
#include <gfx/icon_makers.h>
#include <gfx/image.h>
#include <gfx/image_loader.h>
#include <gfx/mask.h>
#include <icons/icon_theme.h>
#include <system/sys_utils.h>
#include <text/text_renderer.h>
#include <ui/dialog_factory.h>
#include <ui/menu_items.h>
#include <ui/widget.h>

#define LOG_MODULE "launch_widget"
#define LOG_ENABLE_DBG 0
#include <base/log.h>

// Maximum number of apps to show in the launch menu.
#define MAX_APPS 32

typedef struct {
  char* exec;
  char* path;  // Working directory (NULL for the default).
  char* caption;
  char* icon;
} application_t;

typedef struct {
  widget_t base;
  mask_t* mask;
  image_t* icon;
  int icon_size;
  bool icon_loaded;
  menu_items_t* menu_items;
  desktop_database_t* db;
  file_index_t* files;
  throttle_t db_refresh;  // Throttles the desktop database refreshes.
  application_t apps[MAX_APPS];
  int app_count;
} launch_widget_t;

//-------------------------------------------------------------------------------------------------
// Configuration.
//-------------------------------------------------------------------------------------------------

#define MASK_HEIGHT_PERC 56           // Height of masks (% of bar height).
#define DB_REFRESH_INTERVAL_MS 10000  // Minimum time between desktop DB refreshes (ms).

//-------------------------------------------------------------------------------------------------
// Helpers.
//-------------------------------------------------------------------------------------------------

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
    free(self->apps[k].path);
    free(self->apps[k].caption);
    free(self->apps[k].icon);
  }
  self->app_count = 0;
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

// Check if a command exists on the PATH (first token of the command line).
static bool command_exists_on_path(const char* command) {
  if (command == NULL || command[0] == '\0') {
    return false;
  }
  return exec_exists_on_path(command);
}

// Build a desktop entry ID from a configured .desktop filename (replace '/' with '-').
static char* desktop_id_from_menu_spec(const char* spec) {
  if (spec == NULL) {
    return NULL;
  }
  char* id = strdup(spec);
  if (id == NULL) {
    return NULL;
  }
  for (char* c = id; *c != '\0'; ++c) {
    if (*c == '/') {
      *c = '-';
    }
  }
  return id;
}

//-------------------------------------------------------------------------------------------------
// Search-and-launch action.
//-------------------------------------------------------------------------------------------------

static void launch_widget_refresh_db(launch_widget_t* self) {
  if (self == NULL || self->db == NULL) {
    return;
  }
  desktop_database_refresh(self->db);
  throttle_restart(&self->db_refresh, time_now_ms());
}

static void launch_widget_open_launcher(launch_widget_t* self, const char* initial_query) {
  if (self == NULL || self->base.launcher_factory.open == NULL) {
    return;
  }

  // Make sure the borrowed database is populated before the launcher queries it. The launcher
  // itself never refreshes the database.
  if (throttle_ready(&self->db_refresh, time_now_ms())) {
    launch_widget_refresh_db(self);
  }

  self->base.launcher_factory.open(&self->base.launcher_factory, self->db, initial_query);
}

static void launch_widget_action_search(widget_t* base, void* user_data) {
  (void)user_data;
  launch_widget_open_launcher((launch_widget_t*)base, NULL);
}

static void launch_widget_action_find_files(widget_t* base, void* user_data) {
  (void)user_data;
  launch_widget_open_files(base);
}

static bool launch_widget_on_text(widget_t* base, const char* text) {
  launch_widget_open_launcher((launch_widget_t*)base, text);
  return true;
}

//-------------------------------------------------------------------------------------------------
// Menu action.
//-------------------------------------------------------------------------------------------------

static void launch_widget_action_launch(widget_t* base, void* user_data) {
  (void)base;
  application_t* app = (application_t*)user_data;
  if (app != NULL && app->exec != NULL) {
    sys_launch_program_deferred(app->exec, app->path, true);
  }
}

static void launch_widget_action_about(widget_t* base, void* user_data) {
  (void)user_data;
  if (base != NULL && base->dialog_factory.open != NULL) {
    base->dialog_factory.open(&base->dialog_factory, DIALOG_KIND_ABOUT, NULL, NULL, NULL);
  }
}

//-------------------------------------------------------------------------------------------------
// Graphics rendering logic.
//-------------------------------------------------------------------------------------------------

static void launch_widget_clear_icon(launch_widget_t* self) {
  if (self == NULL) {
    return;
  }
  image_destroy(self->icon);
  self->icon = NULL;
  mask_destroy(self->mask);
  self->mask = NULL;
  self->icon_size = 0;
  self->icon_loaded = false;
}

static image_t* launch_widget_load_icon(const config_t* cfg, int icon_size) {
  const char* spec = cfg->launch_icon;
  if (spec == NULL || spec[0] == '\0') {
    return NULL;
  }

  if (spec[0] == '/') {
    return image_load_file(spec, icon_size, icon_size);
  }

  if (spec[0] == '~' && spec[1] == '/') {
    const char* home = getenv("HOME");
    if (home == NULL || home[0] == '\0') {
      return NULL;
    }
    char path[2048];
    const int len = snprintf(path, sizeof(path), "%s%s", home, spec + 1);
    if (len < 0 || (size_t)len >= sizeof(path)) {
      return NULL;
    }
    return image_load_file(path, icon_size, icon_size);
  }

  icon_theme_t* theme = icon_theme_create(cfg->main_icon_theme);
  if (theme == NULL) {
    return NULL;
  }
  char* path = icon_theme_find(theme, spec, icon_size);
  icon_theme_unref(theme);
  if (path == NULL) {
    return NULL;
  }
  image_t* img = image_load_file(path, icon_size, icon_size);
  free(path);
  return img;
}

static void launch_widget_refresh_masks(launch_widget_t* self, int img_height) {
  if (self == NULL) {
    return;
  }

  // Icon height, in pixels.
  int icon_size = (img_height * MASK_HEIGHT_PERC + 50) / 100;
  if (icon_size < 1) {
    icon_size = 1;
  }

  if (self->icon_loaded && self->icon_size == icon_size) {
    return;
  }

  // Re-load the icon (or regenerate the default mask) when the size or config changed.
  launch_widget_clear_icon(self);
  self->icon_size = icon_size;
  self->icon_loaded = true;

  const char* spec = self->base.cfg->launch_icon;
  if (spec != NULL && spec[0] != '\0') {
    self->icon = launch_widget_load_icon(self->base.cfg, icon_size);
    if (self->icon == NULL) {
      LOG_WARN("failed to load launch icon '%s', using default", spec);
    }
  }
  if (self->icon == NULL) {
    self->mask = make_m_icon(icon_size, icon_size);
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

  launch_widget_clear_icon(self);
  menu_items_destroy(self->menu_items);
  launch_widget_clear_apps(self);
  if (self->db != NULL) {
    desktop_database_destroy(self->db);
  }
  if (self->files != NULL) {
    file_index_release(self->files);
  }

  free(self);

  LOG_INFO("launch widget destroyed");
}

static uint64_t launch_widget_visual_hash(widget_t* base) {
  // The launch widget has no state that affects how it is drawn.
  (void)base;
  return 0;
}

static bool launch_widget_draw(widget_t* base, image_t* img, int x_pos) {
  launch_widget_t* self = (launch_widget_t*)base;

  self->base.x1 = self->base.x2 = -1;
  self->base.has_menu = false;

  if (self == NULL || img == NULL) {
    return false;
  }

  launch_widget_refresh_masks(self, img->height);

  self->base.x1 = x_pos;

  if (self->icon != NULL) {
    int y_pos = (img->height - self->icon->height) / 2;
    gfx_draw_image(img, x_pos, y_pos, self->icon);
    x_pos += self->icon->width;
  } else if (self->mask != NULL) {
    int y_pos = (img->height - self->mask->height) / 2;
    gfx_draw_mask(img, x_pos, y_pos, self->mask, self->base.cfg->bar_color_fg);
    x_pos += self->mask->width;
  }

  self->base.x2 = x_pos;
  self->base.has_menu = true;

  return true;
}

static void launch_widget_reconfigure(widget_t* base) {
  launch_widget_t* self = (launch_widget_t*)base;
  if (self == NULL) {
    return;
  }

  // Invalidate the cached icon and menu so they are reloaded from the new configuration.
  launch_widget_clear_icon(self);
  menu_items_destroy(self->menu_items);
  self->menu_items = NULL;
  launch_widget_clear_apps(self);
}

static const menu_items_t* launch_widget_get_menu_items(widget_t* base) {
  launch_widget_t* self = (launch_widget_t*)base;
  if (self == NULL) {
    return NULL;
  }

  // Can we use the cached menu? Even if we have a cached launch menu we refresh it (refresh the
  // desktop database and re-build the menu) at regular intervals in order to catch changes in
  // installed programs. Since this function is only called when the menu is visible, the menu will
  // typically be refreshed when the menu is opened.
  if (self->menu_items != NULL && !throttle_ready(&self->db_refresh, time_now_ms())) {
    return self->menu_items;
  }

  LOG_DBG("refreshing the desktop entry DB");

  // Refresh the database (might take a few ms as it scans all installed apps on the system).
  if (self->db == NULL) {
    return NULL;
  }
  launch_widget_refresh_db(self);

  // Clear menu and apps.
  menu_items_destroy(self->menu_items);
  self->menu_items = NULL;
  launch_widget_clear_apps(self);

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
    char* path = NULL;
    char* name = NULL;
    char* icon = NULL;

    if (str_ends_width(menu_item_spec, ".desktop")) {
      // Look up the desktop entry in the database.
      char* id = desktop_id_from_menu_spec(menu_item_spec);
      if (id == NULL) {
        continue;
      }
      desktop_entry_t* entry = desktop_database_find(self->db, id);
      free(id);
      if (entry == NULL) {
        continue;
      }
      if (!entry->is_application || entry->hidden || entry->nodisplay) {
        continue;
      }

      if (entry->name != NULL && entry->name[0] != '\0') {
        name = strdup(entry->name);
      } else {
        // Fallback to the desktop file name without extension.
        const char* dot = strchr(menu_item_spec, '.');
        size_t stem_len = dot ? (size_t)(dot - menu_item_spec) : strlen(menu_item_spec);
        name = strndup(menu_item_spec, stem_len);
      }

      if (entry->exec == NULL || entry->exec[0] == '\0') {
        free(name);
        name = NULL;
        continue;
      }
      exec = strdup(entry->exec);

      bool exec_ok = false;
      if (entry->try_exec != NULL && entry->try_exec[0] != '\0') {
        exec_ok = command_exists_on_path(entry->try_exec);
      } else {
        exec_ok = command_exists_on_path(exec);
      }
      if (!exec_ok) {
        free(exec);
        free(name);
        exec = NULL;
        name = NULL;
        continue;
      }
      if (entry->path != NULL && entry->path[0] != '\0') {
        path = strdup(entry->path);
      }
      if (entry->icon != NULL && entry->icon[0] != '\0') {
        icon = strdup(entry->icon);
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

      if (exec == NULL || !exec_exists_on_path(exec)) {
        free(exec);
        free(name);
        continue;
      }
    }

    if (exec == NULL) {
      free(path);
      free(name);
      free(icon);
      continue;
    }

    // Append the new app description.
    char* clean_exec = desktop_entry_strip_field_codes(exec);
    free(exec);
    if (clean_exec != NULL && name != NULL && self->app_count < MAX_APPS) {
      // If we have a pending separator, now is the time to insert it.
      if (has_pending_separator) {
        if (self->app_count > 0 && self->app_count < MAX_APPS) {
          char* caption = strdup("-");
          if (caption != NULL) {
            application_t app = {.exec = NULL, .caption = caption};
            self->apps[self->app_count++] = app;
          }
        }
        has_pending_separator = false;
      }

      // Append the actual app.
      application_t app = {.exec = clean_exec, .path = path, .caption = name, .icon = icon};
      self->apps[self->app_count++] = app;
      found_alternative = true;
    } else {
      free(clean_exec);
      free(path);
      free(name);
      free(icon);
    }
  }

  // Create the menu.
  self->menu_items = menu_items_create(5 + self->app_count);
  if (self->menu_items != NULL) {
    // The launcher and about go at the top/bottom depending on top/bottom bar placement.
    const bool swap_order = (self->base.cfg->bar_position == BAR_POSITION_BOTTOM) ? true : false;
    if (swap_order) {
      menu_items_append(
          self->menu_items, _("About..."), launch_widget_action_about, NULL, MENU_SYMBOL_NONE);
    } else {
      menu_items_append(
          self->menu_items, _("Launch..."), launch_widget_action_search, NULL, MENU_SYMBOL_SEARCH);
      menu_items_append(self->menu_items,
                        _("Find Files..."),
                        launch_widget_action_find_files,
                        NULL,
                        MENU_SYMBOL_SEARCH);
    }
    menu_items_append(self->menu_items, "-", NULL, NULL, MENU_SYMBOL_NONE);

    // Add all the found applications to the menu.
    for (int k = 0; k < self->app_count; ++k) {
      application_t* app = &self->apps[k];
      menu_action_t action = (app->exec != NULL) ? launch_widget_action_launch : NULL;
      menu_items_append(self->menu_items, app->caption, action, app, MENU_SYMBOL_NONE);
      menu_items_set_icon(self->menu_items, self->menu_items->size - 1, app->icon);
    }

    // Add the bottom menu item.
    if (self->app_count > 0) {
      menu_items_append(self->menu_items, "-", NULL, NULL, MENU_SYMBOL_NONE);
    }
    if (swap_order) {
      menu_items_append(self->menu_items,
                        _("Find Files..."),
                        launch_widget_action_find_files,
                        NULL,
                        MENU_SYMBOL_SEARCH);
      menu_items_append(
          self->menu_items, _("Launch..."), launch_widget_action_search, NULL, MENU_SYMBOL_SEARCH);
    } else {
      menu_items_append(
          self->menu_items, _("About..."), launch_widget_action_about, NULL, MENU_SYMBOL_NONE);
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
              .draw = launch_widget_draw,
              .visual_hash = launch_widget_visual_hash,
              .get_menu_items = launch_widget_get_menu_items,
              .reconfigure = launch_widget_reconfigure,
              .on_text = launch_widget_on_text,
              .cfg = cfg,
              .txt = txt,
              .cluster = cluster,
          },
      .mask = NULL,
      .icon = NULL,
      .icon_size = 0,
      .icon_loaded = false,
      .menu_items = NULL,
      .db = desktop_database_create(),
      .files = file_index_acquire(),
      .app_count = 0,
  };
  throttle_init(&self->db_refresh, DB_REFRESH_INTERVAL_MS);
  if (self->db == NULL || self->files == NULL) {
    desktop_database_destroy(self->db);
    file_index_release(self->files);
    free(self);
    return NULL;
  }

  LOG_INFO("launch widget created");

  return (widget_t*)self;
}

void launch_widget_open_search(widget_t* widget) {
  launch_widget_open_launcher((launch_widget_t*)widget, NULL);
}

void launch_widget_open_files(widget_t* widget) {
  launch_widget_t* self = (launch_widget_t*)widget;
  if (self == NULL || self->base.launcher_factory.open_files == NULL) {
    return;
  }
  self->base.launcher_factory.open_files(&self->base.launcher_factory, self->files);
}
