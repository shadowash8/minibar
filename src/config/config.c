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

#include <config/config.h>

#include <base/color.h>
#include <base/ini.h>

#include <errno.h>
#include <limits.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/inotify.h>
#include <sys/stat.h>
#include <unistd.h>

#define LOG_MODULE "config"
#define LOG_ENABLE_DBG 0
#include <base/log.h>

// Opinionated list of apps, with a preference for lightweight yet feature rich alternatives.
static const char DEFAULT_LAUNCH_MENU[] =
    // Web browser.
    "firefox.desktop"
    "|firefox_firefox.desktop"
    ",ungoogled-chromium.desktop"
    "|chromium.desktop"
    "|chrome.desktop"
    ",org.gnome.Epiphany.desktop"

    ",-"

    // Terminal.
    ",qterminal.desktop"
    "|lxterminal.desktop"
    "|foot.desktop"
    "|org.codeberg.dnkl.foot.desktop"
    "|Alacritty.desktop"
    "|kitty.desktop"
    "|com.mitchellh.ghostty.desktop"
    "|debian-xterm.desktop"
    "|xterm.desktop"

    // Text editor.
    ",org.xfce.mousepad.desktop"
    "|org.x.editor.desktop"
    "|org.gnome.TextEditor.desktop"
    "|org.kde.kate.desktop"
    "|dev.zed.Zed.desktop"

    // File manager.
    ",thunar.desktop"
    "|nemo.desktop"
    "|pcmanfm-qt.desktop"
    "|pcmanfm.desktop"
    "|caja.desktop"
    "|org.gnome.Nautilus.desktop"
    "|org.kde.dolphin.desktop"

    // Calculator.
    ",galculator.desktop"
    "|qalculate-gtk.desktop"
    "|org.gnome.Calculator.desktop"

    ",-"

    // Office.
    ",abiword.desktop"
    ",libreoffice-writer.desktop"
    ",libreoffice-calc.desktop"
    ",libreoffice-impress.desktop"

    ",-"

    // Graphics.
    ",gimp.desktop"
    ",org.inkscape.Inkscape.desktop";

//-------------------------------------------------------------------------------------------------
// The configuration keys.
//-------------------------------------------------------------------------------------------------

enum key_type_t {
  KEY_TYPE_STR,    // const char* field. Limited to max bytes.
  KEY_TYPE_INT,    // int field. Clamped to min..max.
  KEY_TYPE_BOOL,   // bool field.
  KEY_TYPE_COLOR,  // color_t field. Given without premultiplied alpha in files and in the table.
  KEY_TYPE_ENUM,   // int sized enum field. The value is the index of the name in the names list.
};

// A configuration key. This table is the single definition of the keys, their defaults and their
// valid ranges: values that are loaded from a file are validated against it, so that the fields of
// config_t are always within range.
typedef struct {
  const char* key;  // Full key name ("section.key").
  const char* str;  // STR: The default value. ENUM: The names, each one terminated by a zero.
  uint32_t def;     // INT, BOOL, COLOR and ENUM: The default value.
  int32_t min;      // INT: The lowest value.
  int32_t max;      // INT: The highest value. STR: The maximum length (in bytes).
  uint16_t offset;  // Offset of the field in config_t.
  uint8_t type;     // The type of the field (key_type_t).
} config_key_t;

_Static_assert(sizeof(enum bar_position_t) == sizeof(int), "enum fields are accessed as int");

// Maximum length of string values.
#define MAX_STR_LEN 1024
#define MAX_MENU_LEN 16384

#define FIELD(field) (uint16_t)offsetof(config_t, field)
#define KEY_STR(key, field, def, max_len) {key, def, 0U, 0, max_len, FIELD(field), KEY_TYPE_STR}
#define KEY_INT(key, field, def, min, max) {key, NULL, def, min, max, FIELD(field), KEY_TYPE_INT}
#define KEY_BOOL(key, field, def) {key, NULL, def, 0, 0, FIELD(field), KEY_TYPE_BOOL}
#define KEY_COLOR(key, field, def) {key, NULL, def, 0, 0, FIELD(field), KEY_TYPE_COLOR}
#define KEY_ENUM(key, field, def, names) {key, names, def, 0, 0, FIELD(field), KEY_TYPE_ENUM}

// Note: Keep this in sync with doc/config.md.
static const config_key_t KEYS[] = {
    KEY_STR("main.icon_theme", main_icon_theme, "hicolor", MAX_STR_LEN),
    KEY_STR("main.font", main_font, "Noto Sans", MAX_STR_LEN),
    KEY_COLOR("main.color_shadow", main_color_shadow, 0x00000060U),
    KEY_INT("bar.height", bar_height, 32, 8, 512),
    KEY_ENUM("bar.position", bar_position, BAR_POSITION_TOP, "top\0bottom\0"),
    KEY_INT("bar.shadow_size", bar_shadow_size, 6, 0, 128),
    KEY_COLOR("bar.color_bg_top", bar_color_bg_top, 0x181818ffU),
    KEY_COLOR("bar.color_bg_bottom", bar_color_bg_bottom, 0x101010ffU),
    KEY_COLOR("bar.color_fg", bar_color_fg, 0xeeeeeeffU),
    KEY_COLOR("bar.color_focus", bar_color_focus, 0x443328ffU),
    KEY_INT("popup.scale", popup_scale, 100, 25, 400),
    KEY_COLOR("popup.color_bg_top", popup_color_bg_top, 0x22201cf8U),
    KEY_COLOR("popup.color_bg_bottom", popup_color_bg_bottom, 0x282220f8U),
    KEY_COLOR("popup.color_fg", popup_color_fg, 0xeeeeeeffU),
    KEY_COLOR("popup.color_focus", popup_color_focus, 0x554433ffU),
    KEY_COLOR("popup.color_cover", popup_color_cover, 0x00000080U),
    KEY_INT("popup.corner_radius", popup_corner_radius, 10, 0, 128),
    KEY_INT("popup.shadow_size", popup_shadow_size, 11, 0, 128),
    KEY_BOOL("popup.detached", popup_detached, false),
    KEY_STR("launch.icon", launch_icon, "", MAX_STR_LEN),
    KEY_STR("launch.menu", launch_menu, DEFAULT_LAUNCH_MENU, MAX_MENU_LEN),
    KEY_BOOL("workspace.enabled", workspace_enabled, false),
    KEY_INT("workspace.scale", workspace_scale, 70, 10, 100),
    KEY_STR("clock.format", clock_format, "%x %H:%M", MAX_STR_LEN),
    KEY_STR("clock.tool", clock_tool, "", MAX_STR_LEN),
    KEY_BOOL("tray.enabled", tray_enabled, true),
    KEY_BOOL("notifications.enabled", notifications_enabled, true),
    KEY_COLOR("notifications.color_critical", notifications_color_critical, 0xff8866ffU),
    KEY_BOOL("notifications.show_banners", notifications_show_banners, true),
    KEY_INT("notifications.banner_timeout", notifications_banner_timeout, 5, 0, 3600),
    KEY_INT("brightness.step", brightness_step, 5, 1, 100),
    KEY_BOOL("brightness.show_percent", brightness_show_percent, false),
    KEY_INT("audio.step", audio_step, 5, 1, 100),
    KEY_INT("audio.max_volume", audio_max_volume, 100, 1, 150),
    KEY_BOOL("audio.show_percent", audio_show_percent, false),
    KEY_BOOL("audio.cue_enabled", audio_cue_enabled, true),
    KEY_STR("audio.tool", audio_tool, "", MAX_STR_LEN),
    KEY_STR("bluetooth.tool", bluetooth_tool, "", MAX_STR_LEN),
    KEY_COLOR("network.color_no_internet", network_color_no_internet, 0xbb9980ffU),
    KEY_BOOL("network.show_ssid", network_show_ssid, false),
    KEY_STR("network.tool", network_tool, "", MAX_STR_LEN),
    KEY_COLOR("battery.color_charging", battery_color_charging, 0x44ff44ffU),
    KEY_COLOR("battery.color_low", battery_color_low, 0xff8866ffU),
    KEY_BOOL("battery.show_percent", battery_show_percent, false),
    KEY_STR("session.lock_tool", session_lock_tool, "", MAX_STR_LEN),
    KEY_INT("launcher.visible_rows", launcher_visible_rows, 8, 1, 100),
    KEY_INT("launcher.max_results", launcher_max_results, 16, 1, 999),
    KEY_INT("launcher.icon_scale", launcher_icon_scale, 300, 10, 1000),
    KEY_INT("launcher.recent_apps", launcher_recent_apps, 8, 0, 32),
    KEY_BOOL("polkit.enabled", polkit_enabled, true),
    KEY_BOOL("osd.enabled", osd_enabled, true),
};

#define NUM_KEYS (sizeof(KEYS) / sizeof(KEYS[0]))

// Pointer to the field of a key (the type of the field is given by the key type).
static void* key_field(config_t* self, const config_key_t* key) {
  return (char*)self + key->offset;
}

static void set_str_field(config_t* self, const config_key_t* key, const char* value) {
  const char** field = (const char**)key_field(self, key);
  char* copy = strdup(value);
  if (copy != NULL) {
    free((void*)*field);
    *field = copy;
  }
}

//-------------------------------------------------------------------------------------------------
// Helpers.
//-------------------------------------------------------------------------------------------------

static bool file_exists(const char* filename) {
  if (filename == NULL) {
    return false;
  }
  struct stat buf;
  if (stat(filename, &buf) != 0) {
    return false;
  }
  return S_ISREG(buf.st_mode);
}

static const char* concat_paths(const char* a, const char* b) {
  static char s_buf[2048];
  s_buf[0] = 0;
  size_t a_len = strlen(a);
  size_t b_len = strlen(b);
  if ((a_len + b_len + 1) > sizeof(s_buf)) {
    return NULL;
  }
  snprintf(s_buf, sizeof(s_buf), "%s%s", a, b);
  return s_buf;
}

static const char* find_system_config_file(void) {
  const char* dirs = getenv("XDG_CONFIG_DIRS");
  if (dirs != NULL) {
    static char dirs_copy[4096];
    dirs_copy[0] = 0;
    strncpy(dirs_copy, dirs, sizeof(dirs_copy) - 1);
    dirs_copy[sizeof(dirs_copy) - 1] = 0;

    const char* sep = ":";
    char* ctx = NULL;
    const char* dir = strtok_r(dirs_copy, sep, &ctx);
    while (dir != NULL) {
      const char* path = concat_paths(dir, "/minibar/minibar.ini");
      if (path != NULL && file_exists(path)) {
        return path;
      }
      dir = strtok_r(NULL, sep, &ctx);
    }
  } else {
    const char* path = "/etc/minibar/minibar.ini";
    if (file_exists(path)) {
      return path;
    }
  }
  return NULL;
}

static const char* find_user_config_file(void) {
  const char* filename = NULL;
  const char* dir_path = getenv("XDG_CONFIG_HOME");
  if (dir_path != NULL) {
    filename = concat_paths(dir_path, "/minibar/minibar.ini");
    if (file_exists(filename)) {
      return filename;
    }
  }
  dir_path = getenv("HOME");
  if (dir_path != NULL) {
    filename = concat_paths(dir_path, "/.config/minibar/minibar.ini");
    if (file_exists(filename)) {
      return filename;
    }
  }
  return NULL;
}

// Get an environment variable, treating an empty value as unset (as per the XDG base directory
// specification).
static const char* get_env_dir(const char* name) {
  const char* value = getenv(name);
  return (value != NULL && value[0] != 0) ? value : NULL;
}

// Find <dir><rel> in a colon-separated list of directories. The found path is written to path.
static bool find_in_dirs(const char* dirs, const char* rel, char* path, size_t path_size) {
  while (dirs != NULL && *dirs != 0) {
    const char* sep = strchr(dirs, ':');
    const int dir_len = sep != NULL ? (int)(sep - dirs) : (int)strlen(dirs);
    if (dir_len > 0) {
      const int len = snprintf(path, path_size, "%.*s%s", dir_len, dirs, rel);
      if (len > 0 && (size_t)len < path_size && file_exists(path)) {
        return true;
      }
    }
    dirs = sep != NULL ? sep + 1 : NULL;
  }
  return false;
}

// Find <xdg_var><rel>, falling back to $HOME<home_rel><rel> if xdg_var is not set.
static bool find_in_xdg_home(const char* xdg_var,
                             const char* home_rel,
                             const char* rel,
                             char* path,
                             size_t path_size) {
  const char* dir = get_env_dir(xdg_var);
  if (dir != NULL) {
    return find_in_dirs(dir, rel, path, path_size);
  }
  const char* home = get_env_dir("HOME");
  if (home == NULL) {
    return false;
  }
  char home_dir[PATH_MAX];
  const int len = snprintf(home_dir, sizeof(home_dir), "%s%s", home, home_rel);
  if (len <= 0 || (size_t)len >= sizeof(home_dir) || strchr(home_dir, ':') != NULL) {
    return false;
  }
  return find_in_dirs(home_dir, rel, path, path_size);
}

static bool has_ini_suffix(const char* name) {
  static const char SUFFIX[] = ".ini";
  const size_t len = strlen(name);
  return len >= sizeof(SUFFIX) - 1 && strcmp(name + len - (sizeof(SUFFIX) - 1), SUFFIX) == 0;
}

// Find the file for an include value (a file path or a theme name), as given by the "main.include"
// key in including_file. Note: The found path is written to path, and no static buffers (e.g.
// concat_paths()) may be used, since including_file must remain valid during nested includes.
static bool find_include_file(const char* name,
                              const char* including_file,
                              char* path,
                              size_t path_size) {
  int len = 0;

  // A value that contains a slash or ends with ".ini" is a file path, relative to the directory of
  // the including file.
  if (strchr(name, '/') != NULL || has_ini_suffix(name)) {
    const char* slash = strrchr(including_file, '/');
    if (name[0] == '/' || slash == NULL) {
      len = snprintf(path, path_size, "%s", name);
    } else {
      const int dir_len = (int)(slash - including_file);
      len = snprintf(path, path_size, "%.*s/%s", dir_len, including_file, name);
    }
    return len > 0 && (size_t)len < path_size && file_exists(path);
  }

  // Otherwise, look for <name>.ini in the themes directories. MINIBAR_THEMEDIR (e.g. for running
  // from the source tree) and THEMEDIR (the install directory) contain the theme files directly.
  static const char THEMES_SUBDIR[] = "/minibar/themes";
  char rel[NAME_MAX + 32];
  len = snprintf(rel, sizeof(rel), "%s/%s.ini", THEMES_SUBDIR, name);
  if (len <= 0 || (size_t)len >= sizeof(rel)) {
    return false;
  }
  const char* file_rel = rel + (sizeof(THEMES_SUBDIR) - 1);
  const char* data_dirs = get_env_dir("XDG_DATA_DIRS");
  return find_in_dirs(get_env_dir("MINIBAR_THEMEDIR"), file_rel, path, path_size) ||
         find_in_xdg_home("XDG_CONFIG_HOME", "/.config", rel, path, path_size) ||
         find_in_xdg_home("XDG_DATA_HOME", "/.local/share", rel, path, path_size) ||
         find_in_dirs(
             data_dirs != NULL ? data_dirs : "/usr/local/share:/usr/share", rel, path, path_size) ||
         find_in_dirs(THEMEDIR, file_rel, path, path_size);
}

// Convert a hexadecimal digit to its value, or return -1 if it is not a hexadecimal digit.
static int from_hex_digit(char c) {
  if (c >= '0' && c <= '9') {
    return c - '0';
  }
  if (c >= 'a' && c <= 'f') {
    return (c - 'a') + 10;
  }
  if (c >= 'A' && c <= 'F') {
    return (c - 'A') + 10;
  }
  return -1;
}

// Parse a color specification: rgb, rgba, rrggbb or rrggbbaa (hexadecimal), with an optional "0x"
// prefix. Colors are given without premultiplied alpha by the user, and this is where they
// are converted. The color is left untouched on failure.
static bool parse_color(const char* str, color_t* color) {
  if (str[0] == '0' && (str[1] == 'x' || str[1] == 'X')) {
    str += 2;
  }

  const size_t len = strlen(str);
  if (len != 3 && len != 4 && len != 6 && len != 8) {
    return false;
  }

  // Collect the digits. Short forms have one digit per component, which is repeated.
  const bool is_short = len <= 4;
  uint32_t col = 0U;
  for (size_t i = 0; i < len; ++i) {
    const int digit = from_hex_digit(str[i]);
    if (digit < 0) {
      return false;
    }
    col = (col << 4) | (uint32_t)digit;
    if (is_short) {
      col = (col << 4) | (uint32_t)digit;
    }
  }

  // Colors without an alpha component are opaque.
  if (len == 3 || len == 6) {
    col = (col << 8) | 0xffU;
  }

  *color = color_from_straight(col);
  return true;
}

// Find a name in a list of zero terminated names. Returns the index of the name, or -1.
static int find_enum_name(const char* names, const char* name) {
  int index = 0;
  for (; *names != 0; names += strlen(names) + 1) {
    if (strcmp(names, name) == 0) {
      return index;
    }
    ++index;
  }
  return -1;
}

// Set the field of a key from the current value of an INI file, if the value is valid.
static void load_key(config_t* self, const config_key_t* key, const ini_t* ini, const char* file) {
  const char* str = ini_as_str(ini);
  const int line = ini_line(ini);
  bool ok = true;

  switch ((enum key_type_t)key->type) {
    case KEY_TYPE_STR:
      ok = strlen(str) <= (size_t)key->max;
      if (ok) {
        set_str_field(self, key, str);
      }
      break;

    case KEY_TYPE_INT: {
      int value = 0;
      ok = ini_try_int(ini, &value);
      if (ok) {
        int clamped = value;
        if (clamped < key->min) {
          clamped = key->min;
        } else if (clamped > key->max) {
          clamped = key->max;
        }
        if (clamped != value) {
          LOG_WARN("%s:%d: %s: %d is out of range (%d..%d), using %d",
                   file,
                   line,
                   key->key,
                   value,
                   key->min,
                   key->max,
                   clamped);
        }
        *(int*)key_field(self, key) = clamped;
      }
      break;
    }

    case KEY_TYPE_BOOL:
      ok = ini_try_bool(ini, (bool*)key_field(self, key));
      break;

    case KEY_TYPE_COLOR:
      ok = parse_color(str, (color_t*)key_field(self, key));
      break;

    case KEY_TYPE_ENUM: {
      const int value = find_enum_name(key->str, str);
      ok = value >= 0;
      if (ok) {
        memcpy(key_field(self, key), &value, sizeof(value));
      }
      break;
    }
  }

  if (!ok) {
    LOG_WARN(
        "%s:%d: %s: invalid value \"%.64s\", keeping the current value", file, line, key->key, str);
  }
}

// Set all fields to their default values.
static void load_defaults(config_t* self) {
  for (size_t i = 0; i < NUM_KEYS; ++i) {
    const config_key_t* key = &KEYS[i];
    switch ((enum key_type_t)key->type) {
      case KEY_TYPE_STR:
        set_str_field(self, key, key->str);
        break;
      case KEY_TYPE_INT:
      case KEY_TYPE_ENUM: {
        const int value = (int)key->def;
        memcpy(key_field(self, key), &value, sizeof(value));
        break;
      }
      case KEY_TYPE_BOOL:
        *(bool*)key_field(self, key) = key->def != 0U;
        break;
      case KEY_TYPE_COLOR:
        *(color_t*)key_field(self, key) = color_from_straight(key->def);
        break;
    }
  }
}

static void free_config_strings(config_t* self) {
  for (size_t i = 0; i < NUM_KEYS; ++i) {
    if (KEYS[i].type == KEY_TYPE_STR) {
      const char** field = (const char**)key_field(self, &KEYS[i]);
      free((void*)*field);
      *field = NULL;
    }
  }
}

// Maximum nesting level of included files (guards against circular includes).
#define MAX_INCLUDE_DEPTH 8

static void load_config_file(config_t* self, const char* filename, int depth);

// Load a file that is included by the "main.include" key in including_file.
static void load_include(config_t* self, const char* value, const char* including_file, int depth) {
  char name[PATH_MAX];
  snprintf(name, sizeof(name), "%s", value);
  if (name[0] == 0) {
    return;
  }
  if (depth >= MAX_INCLUDE_DEPTH) {
    LOG_WARN("include depth exceeded (circular include?): \"%s\" in %s", name, including_file);
    return;
  }
  char path[PATH_MAX];
  if (!find_include_file(name, including_file, path, sizeof(path))) {
    LOG_WARN("include not found: \"%s\" in %s", name, including_file);
    return;
  }
  load_config_file(self, path, depth + 1);
}

// Load a configuration file. Included files are loaded at the point where they are included, so
// keys after the include override the included settings.
static void load_config_file(config_t* self, const char* filename, int depth) {
  ini_t* ini = ini_open(filename);
  if (ini == NULL) {
    return;
  }
  LOG_INFO("loading configuration file %s", filename);

  while (ini_next(ini)) {
    if (!ini_has_key_value(ini)) {
      continue;
    }
    if (ini_is_key(ini, "main.include")) {
      load_include(self, ini_as_str(ini), filename, depth);
      continue;
    }

    const config_key_t* key = NULL;
    for (size_t i = 0; i < NUM_KEYS && key == NULL; ++i) {
      if (ini_is_key(ini, KEYS[i].key)) {
        key = &KEYS[i];
      }
    }
    if (key != NULL) {
      load_key(self, key, ini, filename);
    } else {
      LOG_WARN("%s:%d: unrecognized key: \"%s\"", filename, ini_line(ini), ini_get_key(ini));
    }
  }

  ini_close(ini);
}

static void unwatch_config_file(config_t* self) {
  if (self->watch.wd != -1) {
    inotify_rm_watch(self->watch.fd, self->watch.wd);
    self->watch.wd = -1;
  }
  free(self->watch.filename);
  self->watch.filename = NULL;
}

static void watch_config_file(config_t* self, const char* filename) {
  if (self->watch.fd == -1) {
    return;
  }

  // Get the parent directory path, which is what we want to place a watch on (e.g. in case an
  // editor saves to the file by creating a new file and renaming it).
  const char* slash = strrchr(filename, '/');
  if (slash == NULL || slash == filename) {
    return;
  }
  char* dir_path = strndup(filename, (size_t)(slash - filename));
  if (dir_path == NULL) {
    return;
  }

  // Make sure we don't leave a previous watch armed (e.g. when reloading the configuration).
  unwatch_config_file(self);

  // Set up an inotify watch on the directory.
  const uint32_t mask =
      IN_CLOSE_WRITE | IN_MOVED_TO | IN_CREATE | IN_DELETE | IN_DELETE_SELF | IN_MOVE_SELF;
  self->watch.wd = inotify_add_watch(self->watch.fd, dir_path, mask);
  if (self->watch.wd == -1) {
    LOG_ERRNO("failed to watch directory %s", dir_path);
    goto done;
  }

  // Remember the basename so that we can filter out events for other files in the directory.
  self->watch.filename = strdup(slash + 1);
  if (self->watch.filename == NULL) {
    unwatch_config_file(self);
    goto done;
  }

done:
  free(dir_path);
}

static void load_config_inplace(config_t* self) {
  unwatch_config_file(self);

  // Start from the default configuration.
  load_defaults(self);

  // Load the system config file (XDG_CONFIG_DIRS first, then fallback).
  const char* system_config = find_system_config_file();
  if (system_config != NULL) {
    load_config_file(self, system_config, 0);
  }

  // Load the user config file (replaces system config values).
  const char* user_config = find_user_config_file();
  if (user_config != NULL) {
    load_config_file(self, user_config, 0);
    watch_config_file(self, user_config);
  }
}

//-------------------------------------------------------------------------------------------------
// Public API.
//-------------------------------------------------------------------------------------------------

config_t* config_load(void) {
  // Create the config object.
  config_t* self = (config_t*)malloc(sizeof(config_t));
  if (self == NULL) {
    return NULL;
  }

  // Clear the config.
  *self = (config_t){0};
  self->watch.wd = -1;
  self->watch.filename = NULL;

  // The inotify instance lives as long as the config, so that its file descriptor stays the same
  // when the configuration is reloaded (only the watch is replaced). It is non-blocking so that it
  // can be polled by the main loop.
  self->watch.fd = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
  if (self->watch.fd == -1) {
    LOG_ERRNO("failed to create inotify instance");
  }

  load_config_inplace(self);

  return self;
}

void config_destroy(config_t* self) {
  if (self == NULL) {
    return;
  }
  unwatch_config_file(self);
  if (self->watch.fd != -1) {
    close(self->watch.fd);
  }
  free_config_strings(self);
  free(self);
}

bool config_watch_triggered(config_t* self) {
  if (self == NULL || self->watch.fd == -1 || self->watch.filename == NULL) {
    return false;
  }

  bool triggered = false;
  union {
    struct inotify_event ev;
    char buf[sizeof(struct inotify_event) + NAME_MAX + 1];
  } event_buf;

  while (true) {
    const ssize_t len = read(self->watch.fd, event_buf.buf, sizeof(event_buf.buf));
    if (len == -1) {
      if (errno == EINTR) {
        continue;
      }
      if (errno != EAGAIN) {
        LOG_ERRNO("failed to read inotify events");
      }
      break;
    }
    if (len == 0) {
      break;
    }

    for (const char* ptr = event_buf.buf; ptr < event_buf.buf + len;) {
      const struct inotify_event* ev = (const struct inotify_event*)ptr;

      // Events affecting the watched directory itself (e.g. it was removed or moved away) are
      // always relevant. Events for other files in the directory are filtered out.
      if ((ev->mask & (IN_DELETE_SELF | IN_MOVE_SELF)) != 0 ||
          (ev->len > 0 && strcmp(ev->name, self->watch.filename) == 0)) {
        triggered = true;
      }

      ptr += sizeof(struct inotify_event) + ev->len;
    }
  }

  return triggered;
}

void config_reload(config_t* self) {
  if (self == NULL) {
    return;
  }

  load_config_inplace(self);
}
