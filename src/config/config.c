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

static const char* DEFAULT_ICON_THEME = "hicolor";
static const char* DEFAULT_BAR_FONT = "Noto Sans";
static const int DEFAULT_BAR_HEIGHT = 32;
static const int DEFAULT_BAR_SHADOW_SIZE = 6;
static const uint32_t DEFAULT_BAR_COLOR_BG1 = 0x181818ffU;
static const uint32_t DEFAULT_BAR_COLOR_BG2 = 0x101010ffU;
static const uint32_t DEFAULT_BAR_COLOR_FG = 0xeeeeeeffU;
static const uint32_t DEFAULT_BAR_COLOR_FOCUS = 0x443328ffU;
static const uint32_t DEFAULT_BAR_COLOR_SHADOW = 0x00000060;
static const int DEFAULT_POPUP_SCALE = 100;
static const uint32_t DEFAULT_POPUP_COLOR_BG1 = 0x22201cf8U;
static const uint32_t DEFAULT_POPUP_COLOR_BG2 = 0x282220f8U;
static const uint32_t DEFAULT_POPUP_COLOR_FG = 0xeeeeeeffU;
static const uint32_t DEFAULT_POPUP_COLOR_FOCUS = 0x554433ff;
static const uint32_t DEFAULT_POPUP_COLOR_COVER = 0x00000080;
static const int DEFAULT_POPUP_CORNER_RADIUS = 60;
static const int DEFAULT_POPUP_SHADOW_SIZE = 70;
static const bool DEFAULT_WORKSPACE_ENABLED = false;
static const int DEFAULT_WORKSPACE_SCALE = 70;
static const char* DEFAULT_CLOCK_DATE_FMT = "%x %H:%M";
static const char* DEFAULT_CLOCK_TOOL = "";
static const bool DEFAULT_NOTIFICATIONS_ENABLED = true;
static const uint32_t DEFAULT_NOTIFICATIONS_COLOR_CRITICAL = 0xff8866ffU;
static const bool DEFAULT_NOTIFICATIONS_POPUPS = true;
static const int DEFAULT_NOTIFICATIONS_TIMEOUT = 5;
static const int DEFAULT_BRIGHTNESS_STEP = 5;
static const bool DEFAULT_BRIGHTNESS_SHOW_PERCENT = false;
static const int DEFAULT_AUDIO_STEP = 5;
static const int DEFAULT_AUDIO_MAX_VOLUME = 100;
static const bool DEFAULT_AUDIO_SHOW_PERCENT = false;
static const bool DEFAULT_AUDIO_CUE = true;
static const char* DEFAULT_AUDIO_TOOL = "";
static const char* DEFAULT_BLUETOOTH_TOOL = "";
static const uint32_t DEFAULT_NETWORK_COLOR_NO_INTERNET = 0xbb9980ffU;
static const bool DEFAULT_NETWORK_SHOW_SSID = false;
static const char* DEFAULT_NETWORK_TOOL = "";
static const uint32_t DEFAULT_BATTERY_COLOR_CHARGING = 0x44ff44ffU;
static const uint32_t DEFAULT_BATTERY_COLOR_LOW = 0xff8866ffU;
static const bool DEFAULT_BATTERY_SHOW_PERCENT = false;
static const char* DEFAULT_SESSION_LOCK_TOOL = "";
static const int DEFAULT_LAUNCHER_VISIBLE_ROWS = 8;
static const int DEFAULT_LAUNCHER_MAX_RESULTS = 16;
static const int DEFAULT_LAUNCHER_ICON_SIZE = 300;
static const int DEFAULT_LAUNCHER_RECENT_APPS = 8;
static const bool DEFAULT_POLKIT_AGENT = true;
static const bool DEFAULT_OSD_ENABLED = true;

// Opinionated list of apps, with a preference for lightweight yet feature rich alternatives.
static const char* DEFAULT_LAUNCH_MENU =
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

static uint32_t from_hex_nibble(char c) {
  uint32_t c32 = (uint32_t)((uint8_t)c);
  if ((c32 >= (uint32_t)'0') && (c32 <= (uint32_t)'9')) {
    return c32 - (uint32_t)'0';
  }
  if ((c32 >= (uint32_t)'a') && (c32 <= (uint32_t)'f')) {
    return (c32 - (uint32_t)'a') + 0x0aU;
  }
  if ((c32 >= (uint32_t)'A') && (c32 <= (uint32_t)'F')) {
    return (c32 - (uint32_t)'A') + 0x0aU;
  }
  char str[2] = {c, 0};
  LOG_WARN("invalid hexadecimal digit: %s", str);
  return 0U;
}

static uint32_t str_to_color(const char* str) {
  if (str == NULL) {
    return 0x000000ffU;
  }

  size_t len = strlen(str);

  // Drop 0x... prefix?
  if (len > 2 && str[0] == '0' && (str[1] == 'x' || str[1] == 'X')) {
    str += 2;
    len -= 2;
  }

  uint32_t r;
  uint32_t g;
  uint32_t b;
  uint32_t a;

  if (len == 3 || len == 4) {
    r = from_hex_nibble(str[0]) * 0x11U;
    g = from_hex_nibble(str[1]) * 0x11U;
    b = from_hex_nibble(str[2]) * 0x11U;
    if (len == 4) {
      a = from_hex_nibble(str[3]) * 0x11U;
    } else {
      a = 0xffU;
    }
  } else if (len == 6 || len == 8) {
    r = (from_hex_nibble(str[0]) << 4) | from_hex_nibble(str[1]);
    g = (from_hex_nibble(str[2]) << 4) | from_hex_nibble(str[3]);
    b = (from_hex_nibble(str[4]) << 4) | from_hex_nibble(str[5]);
    if (len == 8) {
      a = (from_hex_nibble(str[6]) << 4) | from_hex_nibble(str[7]);
    } else {
      a = 0xffU;
    }
  } else {
    LOG_WARN("invalid color specification: %s", str);
    r = g = b = 0U;
    a = 0xffU;
  }

  uint32_t col = (r << 24) | (g << 16) | (b << 8) | a;
  return col;
}

static enum bar_position_t str_to_bar_position(const char* str, enum bar_position_t fallback) {
  if (strcmp(str, "top") == 0) {
    return BAR_POSITION_TOP;
  }
  if (strcmp(str, "bottom") == 0) {
    return BAR_POSITION_BOTTOM;
  }
  LOG_WARN("invalid bar position (expected top or bottom): %s", str);
  return fallback;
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
    } else if (ini_is_key(ini, "main.icon_theme")) {
      free((void*)self->icon_theme);
      self->icon_theme = strdup(ini_as_str(ini));
    } else if (ini_is_key(ini, "bar.font")) {
      free((void*)self->bar_font);
      self->bar_font = strdup(ini_as_str(ini));
    } else if (ini_is_key(ini, "bar.height")) {
      self->bar_height = ini_as_int(ini);
    } else if (ini_is_key(ini, "bar.position")) {
      self->bar_position = str_to_bar_position(ini_as_str(ini), self->bar_position);
    } else if (ini_is_key(ini, "bar.shadow_size")) {
      self->bar_shadow_size = ini_as_int(ini);
      if (self->bar_shadow_size < 0) {
        self->bar_shadow_size = 0;
      }
    } else if (ini_is_key(ini, "bar.color_bg1")) {
      self->bar_color_bg1 = str_to_color(ini_as_str(ini));
    } else if (ini_is_key(ini, "bar.color_bg2")) {
      self->bar_color_bg2 = str_to_color(ini_as_str(ini));
    } else if (ini_is_key(ini, "bar.color_fg")) {
      self->bar_color_fg = str_to_color(ini_as_str(ini));
    } else if (ini_is_key(ini, "bar.color_focus")) {
      self->bar_color_focus = str_to_color(ini_as_str(ini));
    } else if (ini_is_key(ini, "bar.color_shadow")) {
      self->bar_color_shadow = str_to_color(ini_as_str(ini));
    } else if (ini_is_key(ini, "popup.scale")) {
      self->popup_scale = ini_as_int(ini);
    } else if (ini_is_key(ini, "popup.color_bg1")) {
      self->popup_color_bg1 = str_to_color(ini_as_str(ini));
    } else if (ini_is_key(ini, "popup.color_bg2")) {
      self->popup_color_bg2 = str_to_color(ini_as_str(ini));
    } else if (ini_is_key(ini, "popup.color_fg")) {
      self->popup_color_fg = str_to_color(ini_as_str(ini));
    } else if (ini_is_key(ini, "popup.color_focus")) {
      self->popup_color_focus = str_to_color(ini_as_str(ini));
    } else if (ini_is_key(ini, "popup.color_cover")) {
      self->popup_color_cover = str_to_color(ini_as_str(ini));
    } else if (ini_is_key(ini, "popup.corner_radius")) {
      self->popup_corner_radius = ini_as_int(ini);
    } else if (ini_is_key(ini, "popup.shadow_size")) {
      self->popup_shadow_size = ini_as_int(ini);
      if (self->popup_shadow_size < 0) {
        self->popup_shadow_size = 0;
      }
    } else if (ini_is_key(ini, "launch.menu")) {
      free((void*)self->launch_menu);
      self->launch_menu = strdup(ini_as_str(ini));
    } else if (ini_is_key(ini, "workspace.enabled")) {
      self->workspace_enabled = ini_as_bool(ini);
    } else if (ini_is_key(ini, "workspace.scale")) {
      self->workspace_scale = ini_as_int(ini);
    } else if (ini_is_key(ini, "clock.date_fmt")) {
      free((void*)self->clock_date_fmt);
      self->clock_date_fmt = strdup(ini_as_str(ini));
    } else if (ini_is_key(ini, "clock.tool")) {
      free((void*)self->clock_tool);
      self->clock_tool = strdup(ini_as_str(ini));
    } else if (ini_is_key(ini, "notifications.enabled")) {
      self->notifications_enabled = ini_as_bool(ini);
    } else if (ini_is_key(ini, "notifications.color_critical")) {
      self->notifications_color_critical = str_to_color(ini_as_str(ini));
    } else if (ini_is_key(ini, "notifications.popups")) {
      self->notifications_popups = ini_as_bool(ini);
    } else if (ini_is_key(ini, "notifications.timeout")) {
      self->notifications_timeout = ini_as_int(ini);
    } else if (ini_is_key(ini, "brightness.step")) {
      self->brightness_step = ini_as_int(ini);
    } else if (ini_is_key(ini, "brightness.show_percent")) {
      self->brightness_show_percent = ini_as_bool(ini);
    } else if (ini_is_key(ini, "audio.step")) {
      self->audio_step = ini_as_int(ini);
    } else if (ini_is_key(ini, "audio.max_volume")) {
      self->audio_max_volume = ini_as_int(ini);
    } else if (ini_is_key(ini, "audio.show_percent")) {
      self->audio_show_percent = ini_as_bool(ini);
    } else if (ini_is_key(ini, "audio.cue")) {
      self->audio_cue = ini_as_bool(ini);
    } else if (ini_is_key(ini, "audio.tool")) {
      free((void*)self->audio_tool);
      self->audio_tool = strdup(ini_as_str(ini));
    } else if (ini_is_key(ini, "bluetooth.tool")) {
      free((void*)self->bluetooth_tool);
      self->bluetooth_tool = strdup(ini_as_str(ini));
    } else if (ini_is_key(ini, "network.color_no_internet")) {
      self->network_color_no_internet = str_to_color(ini_as_str(ini));
    } else if (ini_is_key(ini, "network.show_ssid")) {
      self->network_show_ssid = ini_as_bool(ini);
    } else if (ini_is_key(ini, "network.tool")) {
      free((void*)self->network_tool);
      self->network_tool = strdup(ini_as_str(ini));
    } else if (ini_is_key(ini, "battery.color_charging")) {
      self->battery_color_charging = str_to_color(ini_as_str(ini));
    } else if (ini_is_key(ini, "battery.color_low")) {
      self->battery_color_low = str_to_color(ini_as_str(ini));
    } else if (ini_is_key(ini, "battery.show_percent")) {
      self->battery_show_percent = ini_as_bool(ini);
    } else if (ini_is_key(ini, "session.lock_tool")) {
      free((void*)self->session_lock_tool);
      self->session_lock_tool = strdup(ini_as_str(ini));
    } else if (ini_is_key(ini, "launcher.visible_rows")) {
      self->launcher_visible_rows = ini_as_int(ini);
    } else if (ini_is_key(ini, "launcher.max_results")) {
      self->launcher_max_results = ini_as_int(ini);
    } else if (ini_is_key(ini, "launcher.icon_size")) {
      self->launcher_icon_size = ini_as_int(ini);
    } else if (ini_is_key(ini, "launcher.recent_apps")) {
      self->launcher_recent_apps = ini_as_int(ini);
    } else if (ini_is_key(ini, "polkit.agent")) {
      self->polkit_agent = ini_as_bool(ini);
    } else if (ini_is_key(ini, "osd.enabled")) {
      self->osd_enabled = ini_as_bool(ini);
    } else {
      LOG_WARN("unrecognized key: \"%s\"", ini_get_key(ini));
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

static void free_config_strings(config_t* self) {
  free((void*)self->icon_theme);
  free((void*)self->bar_font);
  free((void*)self->clock_date_fmt);
  free((void*)self->clock_tool);
  free((void*)self->network_tool);
  free((void*)self->audio_tool);
  free((void*)self->bluetooth_tool);
  free((void*)self->session_lock_tool);
  free((void*)self->launch_menu);
}

static void load_config_inplace(config_t* self) {
  free_config_strings(self);
  unwatch_config_file(self);

  // Set the default config.
  self->icon_theme = strdup(DEFAULT_ICON_THEME);
  self->bar_font = strdup(DEFAULT_BAR_FONT);
  self->bar_height = DEFAULT_BAR_HEIGHT;
  self->bar_position = BAR_POSITION_TOP;
  self->bar_shadow_size = DEFAULT_BAR_SHADOW_SIZE;
  self->bar_color_bg1 = DEFAULT_BAR_COLOR_BG1;
  self->bar_color_bg2 = DEFAULT_BAR_COLOR_BG2;
  self->bar_color_fg = DEFAULT_BAR_COLOR_FG;
  self->bar_color_focus = DEFAULT_BAR_COLOR_FOCUS;
  self->bar_color_shadow = DEFAULT_BAR_COLOR_SHADOW;
  self->popup_scale = DEFAULT_POPUP_SCALE;
  self->popup_color_bg1 = DEFAULT_POPUP_COLOR_BG1;
  self->popup_color_bg2 = DEFAULT_POPUP_COLOR_BG2;
  self->popup_color_fg = DEFAULT_POPUP_COLOR_FG;
  self->popup_color_focus = DEFAULT_POPUP_COLOR_FOCUS;
  self->popup_color_cover = DEFAULT_POPUP_COLOR_COVER;
  self->popup_corner_radius = DEFAULT_POPUP_CORNER_RADIUS;
  self->popup_shadow_size = DEFAULT_POPUP_SHADOW_SIZE;
  self->launch_menu = strdup(DEFAULT_LAUNCH_MENU);
  self->workspace_enabled = DEFAULT_WORKSPACE_ENABLED;
  self->workspace_scale = DEFAULT_WORKSPACE_SCALE;
  self->clock_date_fmt = strdup(DEFAULT_CLOCK_DATE_FMT);
  self->clock_tool = strdup(DEFAULT_CLOCK_TOOL);
  self->notifications_enabled = DEFAULT_NOTIFICATIONS_ENABLED;
  self->notifications_color_critical = DEFAULT_NOTIFICATIONS_COLOR_CRITICAL;
  self->notifications_popups = DEFAULT_NOTIFICATIONS_POPUPS;
  self->notifications_timeout = DEFAULT_NOTIFICATIONS_TIMEOUT;
  self->brightness_step = DEFAULT_BRIGHTNESS_STEP;
  self->brightness_show_percent = DEFAULT_BRIGHTNESS_SHOW_PERCENT;
  self->audio_step = DEFAULT_AUDIO_STEP;
  self->audio_max_volume = DEFAULT_AUDIO_MAX_VOLUME;
  self->audio_show_percent = DEFAULT_AUDIO_SHOW_PERCENT;
  self->audio_cue = DEFAULT_AUDIO_CUE;
  self->audio_tool = strdup(DEFAULT_AUDIO_TOOL);
  self->bluetooth_tool = strdup(DEFAULT_BLUETOOTH_TOOL);
  self->network_color_no_internet = DEFAULT_NETWORK_COLOR_NO_INTERNET;
  self->network_show_ssid = DEFAULT_NETWORK_SHOW_SSID;
  self->network_tool = strdup(DEFAULT_NETWORK_TOOL);
  self->battery_color_charging = DEFAULT_BATTERY_COLOR_CHARGING;
  self->battery_color_low = DEFAULT_BATTERY_COLOR_LOW;
  self->battery_show_percent = DEFAULT_BATTERY_SHOW_PERCENT;
  self->session_lock_tool = strdup(DEFAULT_SESSION_LOCK_TOOL);
  self->launcher_visible_rows = DEFAULT_LAUNCHER_VISIBLE_ROWS;
  self->launcher_max_results = DEFAULT_LAUNCHER_MAX_RESULTS;
  self->launcher_icon_size = DEFAULT_LAUNCHER_ICON_SIZE;
  self->launcher_recent_apps = DEFAULT_LAUNCHER_RECENT_APPS;
  self->polkit_agent = DEFAULT_POLKIT_AGENT;
  self->osd_enabled = DEFAULT_OSD_ENABLED;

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
