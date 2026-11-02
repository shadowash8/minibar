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
// THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING
// BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND
// NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM,
// DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
// OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
//-------------------------------------------------------------------------------------------------

#include <icons/icon_theme.h>

#include <dirent.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#include <base/ini.h>
#include <base/string_utils.h>

#define LOG_MODULE "icon_theme"
#define LOG_ENABLE_DBG 0
#include <base/log.h>

#define NO_SIZE_PENALTY 100000

//-------------------------------------------------------------------------------------------------
// Private types.
//-------------------------------------------------------------------------------------------------

typedef struct {
  char** items;
  int count;
  int capacity;
} str_list_t;

typedef struct {
  char* path;
  int size;
  int root_index;
} icon_dir_t;

typedef struct {
  char* name;
  icon_dir_t* dirs;
  int count;
  int capacity;
} icon_theme_entry_t;

struct icon_theme_s {
  icon_theme_entry_t* themes;
  int count;
  int capacity;
  str_list_t pixmap_dirs;
};

//-------------------------------------------------------------------------------------------------
// String list helpers.
//-------------------------------------------------------------------------------------------------

static void str_list_init(str_list_t* list) {
  *list = (str_list_t){.items = NULL, .count = 0, .capacity = 0};
}

static void str_list_free(str_list_t* list) {
  if (list == NULL) {
    return;
  }
  for (int i = 0; i < list->count; ++i) {
    free(list->items[i]);
  }
  free((void*)list->items);
  str_list_init(list);
}

static bool str_list_contains(const str_list_t* list, const char* value) {
  for (int i = 0; i < list->count; ++i) {
    if (strcmp(list->items[i], value) == 0) {
      return true;
    }
  }
  return false;
}

static bool str_list_add(str_list_t* list, const char* value) {
  if (value == NULL || value[0] == 0) {
    return true;
  }

  if (str_list_contains(list, value)) {
    return true;
  }

  if (list->count >= list->capacity) {
    const int new_capacity = list->capacity > 0 ? list->capacity * 2 : 16;
    char** new_items = (char**)realloc((void*)list->items, (size_t)new_capacity * sizeof(char*));
    if (new_items == NULL) {
      return false;
    }
    list->items = new_items;
    list->capacity = new_capacity;
  }

  char* copy = strdup(value);
  if (copy == NULL) {
    return false;
  }
  list->items[list->count] = copy;
  ++list->count;
  return true;
}

static int compare_strings(const void* a, const void* b) {
  const char* const* lhs = (const char* const*)a;
  const char* const* rhs = (const char* const*)b;
  return strcmp(*lhs, *rhs);
}

//-------------------------------------------------------------------------------------------------
// Path helpers.
//-------------------------------------------------------------------------------------------------

static char* join_path(const char* first, const char* second, const char* third) {
  const size_t first_len = strlen(first);
  const size_t second_len = strlen(second);
  const size_t third_len = strlen(third);
  const size_t len = first_len + second_len + third_len + 3;

  char* result = (char*)malloc(len);
  if (result == NULL) {
    return NULL;
  }

  if (third_len > 0) {
    snprintf(result, len, "%s/%s/%s", first, second, third);
  } else if (second_len > 0) {
    snprintf(result, len, "%s/%s", first, second);
  } else {
    snprintf(result, len, "%s", first);
  }
  return result;
}

static bool is_regular_file(const char* path) {
  struct stat st;
  return stat(path, &st) == 0 && S_ISREG(st.st_mode);
}

static bool has_path_separator(const char* str) {
  return strchr(str, '/') != NULL || strchr(str, '\\') != NULL || strstr(str, "..") != NULL;
}

static bool has_suffix_ignore_case(const char* str, const char* suffix) {
  const size_t str_len = strlen(str);
  const size_t suffix_len = strlen(suffix);
  if (suffix_len > str_len) {
    return false;
  }
  return strcasecmp(str + str_len - suffix_len, suffix) == 0;
}

// Build a "<name>.png" file name. If the icon value already has a supported image extension, that
// extension is replaced. This also handles desktop files that (incorrectly) include an extension.
static char* make_png_file_name(const char* icon) {
  size_t base_len = strlen(icon);

  static const char* const REPLACE_SUFFIXES[] = {
      ".svg",
      ".xpm",
      ".jpg",
      ".jpeg",
      ".bmp",
      ".gif",
      ".tga",
      ".webp",
  };
  for (size_t i = 0; i < sizeof(REPLACE_SUFFIXES) / sizeof(REPLACE_SUFFIXES[0]); ++i) {
    if (has_suffix_ignore_case(icon, REPLACE_SUFFIXES[i])) {
      base_len -= strlen(REPLACE_SUFFIXES[i]);
      break;
    }
  }

  if (base_len >= 4 && strncasecmp(icon + base_len - 4, ".png", 4) == 0) {
    return strdup(icon);
  }

  char* name = (char*)malloc(base_len + 5);
  if (name == NULL) {
    return NULL;
  }
  snprintf(name, base_len + 5, "%.*s.png", (int)base_len, icon);
  return name;
}

//-------------------------------------------------------------------------------------------------
// Theme loading.
//-------------------------------------------------------------------------------------------------

static int parse_directory_size(const char* dir) {
  const char* x = strchr(dir, 'x');
  if (x == NULL) {
    return 0;
  }

  char* end = NULL;
  const long width = strtol(dir, &end, 10);
  if (end != x || width < 1 || width > 4096) {
    return 0;
  }

  const long height = strtol(x + 1, &end, 10);
  if (end == x + 1 || height < 1 || height > 4096) {
    return 0;
  }

  // Scaled directories are for higher output scales than minibar currently renders at.
  if (*end == '@') {
    return 0;
  }

  return (int)width;
}

// Owns the path handed to it, so the parameter is intentionally non-const.
// NOLINTNEXTLINE(readability-non-const-parameter)
static bool theme_add_dir(icon_theme_entry_t* entry, char* path, int size, int root_index) {
  if (entry->count >= entry->capacity) {
    const int new_capacity = entry->capacity > 0 ? entry->capacity * 2 : 32;
    icon_dir_t* new_dirs =
        (icon_dir_t*)realloc(entry->dirs, (size_t)new_capacity * sizeof(icon_dir_t));
    if (new_dirs == NULL) {
      return false;
    }
    entry->dirs = new_dirs;
    entry->capacity = new_capacity;
  }

  entry->dirs[entry->count] = (icon_dir_t){
      .path = path,
      .size = size,
      .root_index = root_index,
  };
  ++entry->count;
  return true;
}

static bool parse_theme_index(const char* index_path,
                              icon_theme_entry_t* entry,
                              const char* theme_root,
                              int root_index) {
  ini_t* ini = ini_open(index_path);
  if (ini == NULL) {
    return false;
  }

  bool found_directories = false;
  while (ini_next(ini)) {
    if (!ini_is_key(ini, "Icon Theme.Directories")) {
      continue;
    }

    const char* value = ini_as_str(ini);
    if (value == NULL) {
      continue;
    }

    char* copy = strdup(value);
    if (copy == NULL) {
      continue;
    }

    char* save_ptr = NULL;
    for (char* token = strtok_r(copy, ",", &save_ptr); token != NULL;
         token = strtok_r(NULL, ",", &save_ptr)) {
      while (is_whitespace(*token)) {
        ++token;
      }
      char* end = token + strlen(token);
      while (end > token && is_whitespace(end[-1])) {
        --end;
      }
      *end = 0;

      const int size = parse_directory_size(token);
      if (size <= 0) {
        continue;
      }

      char* dir_path = join_path(theme_root, entry->name, token);
      if (dir_path == NULL) {
        continue;
      }

      if (theme_add_dir(entry, dir_path, size, root_index)) {
        found_directories = true;
      } else {
        free(dir_path);
      }
    }

    free(copy);
  }

  ini_close(ini);
  return found_directories;
}

static icon_theme_entry_t* find_theme(icon_theme_t* self, const char* name) {
  for (int i = 0; i < self->count; ++i) {
    if (strcmp(self->themes[i].name, name) == 0) {
      return &self->themes[i];
    }
  }
  return NULL;
}

static icon_theme_entry_t* add_theme(icon_theme_t* self, const char* name) {
  icon_theme_entry_t* existing = find_theme(self, name);
  if (existing != NULL) {
    return existing;
  }

  if (self->count >= self->capacity) {
    const int new_capacity = self->capacity > 0 ? self->capacity * 2 : 16;
    icon_theme_entry_t* new_themes = (icon_theme_entry_t*)realloc(
        self->themes, (size_t)new_capacity * sizeof(icon_theme_entry_t));
    if (new_themes == NULL) {
      return NULL;
    }
    self->themes = new_themes;
    self->capacity = new_capacity;
  }

  char* name_copy = strdup(name);
  if (name_copy == NULL) {
    return NULL;
  }

  icon_theme_entry_t* entry = &self->themes[self->count];
  *entry = (icon_theme_entry_t){
      .name = name_copy,
      .dirs = NULL,
      .count = 0,
      .capacity = 0,
  };
  ++self->count;
  return entry;
}

static void collect_theme_names(const str_list_t* roots, str_list_t* names) {
  for (int i = 0; i < roots->count; ++i) {
    DIR* dir = opendir(roots->items[i]);
    if (dir == NULL) {
      continue;
    }

    struct dirent* entry = NULL;
    while ((entry = readdir(dir)) != NULL) {
      if (entry->d_name[0] == '.' || strcmp(entry->d_name, "hicolor") == 0) {
        continue;
      }

      char* index_path = join_path(roots->items[i], entry->d_name, "index.theme");
      if (index_path == NULL) {
        continue;
      }
      if (is_regular_file(index_path)) {
        str_list_add(names, entry->d_name);
      }
      free(index_path);
    }

    closedir(dir);
  }

  if (names->count > 1) {
    qsort((void*)names->items, (size_t)names->count, sizeof(char*), compare_strings);
  }
}

static bool build_theme_list(icon_theme_t* self, const str_list_t* roots) {
  // hicolor is always searched first.
  icon_theme_entry_t* hicolor = add_theme(self, "hicolor");
  if (hicolor == NULL) {
    return false;
  }
  for (int i = 0; i < roots->count; ++i) {
    char* index_path = join_path(roots->items[i], "hicolor", "index.theme");
    if (index_path == NULL) {
      continue;
    }
    if (is_regular_file(index_path)) {
      parse_theme_index(index_path, hicolor, roots->items[i], i);
    }
    free(index_path);
  }

  str_list_t names;
  str_list_init(&names);
  collect_theme_names(roots, &names);

  bool ok = true;
  for (int i = 0; i < names.count; ++i) {
    icon_theme_entry_t* entry = add_theme(self, names.items[i]);
    if (entry == NULL) {
      ok = false;
      break;
    }
    for (int root = 0; root < roots->count; ++root) {
      char* index_path = join_path(roots->items[root], names.items[i], "index.theme");
      if (index_path == NULL) {
        continue;
      }
      if (is_regular_file(index_path)) {
        parse_theme_index(index_path, entry, roots->items[root], root);
      }
      free(index_path);
    }
  }

  str_list_free(&names);
  return ok;
}

static void split_paths(const char* value, str_list_t* out) {
  if (value == NULL) {
    return;
  }

  char* copy = strdup(value);
  if (copy == NULL) {
    return;
  }

  char* save_ptr = NULL;
  for (char* token = strtok_r(copy, ":", &save_ptr); token != NULL;
       token = strtok_r(NULL, ":", &save_ptr)) {
    str_list_add(out, token);
  }

  free(copy);
}

static void build_search_roots(str_list_t* theme_roots, str_list_t* pixmap_dirs) {
  const char* home = getenv("HOME");

  if (home != NULL && home[0] != 0) {
    char* legacy = join_path(home, ".icons", "");
    if (legacy != NULL) {
      str_list_add(theme_roots, legacy);
      free(legacy);
    }
  }

  const char* xdg_data_home = getenv("XDG_DATA_HOME");
  char* data_home = NULL;
  if (xdg_data_home != NULL && xdg_data_home[0] != 0) {
    data_home = strdup(xdg_data_home);
  } else if (home != NULL && home[0] != 0) {
    data_home = join_path(home, ".local", "share");
  }

  if (data_home != NULL) {
    char* icons = join_path(data_home, "icons", "");
    char* pixmaps = join_path(data_home, "pixmaps", "");
    if (icons != NULL) {
      str_list_add(theme_roots, icons);
      free(icons);
    }
    if (pixmaps != NULL) {
      str_list_add(pixmap_dirs, pixmaps);
      free(pixmaps);
    }
    free(data_home);
  }

  const char* xdg_data_dirs = getenv("XDG_DATA_DIRS");
  str_list_t data_dirs;
  str_list_init(&data_dirs);
  if (xdg_data_dirs != NULL && xdg_data_dirs[0] != 0) {
    split_paths(xdg_data_dirs, &data_dirs);
  } else {
    str_list_add(&data_dirs, "/usr/local/share");
    str_list_add(&data_dirs, "/usr/share");
  }

  for (int i = 0; i < data_dirs.count; ++i) {
    char* icons = join_path(data_dirs.items[i], "icons", "");
    char* pixmaps = join_path(data_dirs.items[i], "pixmaps", "");
    if (icons != NULL) {
      str_list_add(theme_roots, icons);
      free(icons);
    }
    if (pixmaps != NULL) {
      str_list_add(pixmap_dirs, pixmaps);
      free(pixmaps);
    }
  }
  str_list_free(&data_dirs);
}

//-------------------------------------------------------------------------------------------------
// Lookup.
//-------------------------------------------------------------------------------------------------

static int size_score(int size, int target) {
  if (size == target) {
    return 0;
  }
  if (size > target) {
    return 1 + (size - target);
  }
  return NO_SIZE_PENALTY + (target - size);
}

static char* find_in_theme(const icon_theme_entry_t* theme, const char* file_name, int pixel_size) {
  char* best_path = NULL;
  int best_score = 0;
  int best_root = 0;

  for (int i = 0; i < theme->count; ++i) {
    const icon_dir_t* dir = &theme->dirs[i];
    char* path = join_path(dir->path, file_name, "");
    if (path == NULL) {
      continue;
    }

    if (!is_regular_file(path)) {
      free(path);
      continue;
    }

    const int score = size_score(dir->size, pixel_size);
    if (best_path == NULL || score < best_score ||
        (score == best_score && dir->root_index < best_root)) {
      free(best_path);
      best_path = path;
      best_score = score;
      best_root = dir->root_index;
    } else {
      free(path);
    }
  }

  return best_path;
}

static char* find_in_pixmaps(const str_list_t* pixmap_dirs, const char* file_name) {
  for (int i = 0; i < pixmap_dirs->count; ++i) {
    char* path = join_path(pixmap_dirs->items[i], file_name, "");
    if (path == NULL) {
      continue;
    }
    if (is_regular_file(path)) {
      return path;
    }
    free(path);
  }
  return NULL;
}

//-------------------------------------------------------------------------------------------------
// Public API.
//-------------------------------------------------------------------------------------------------

icon_theme_t* icon_theme_create(void) {
  icon_theme_t* self = (icon_theme_t*)calloc(1, sizeof(icon_theme_t));
  if (self == NULL) {
    return NULL;
  }
  str_list_init(&self->pixmap_dirs);

  str_list_t theme_roots;
  str_list_t pixmap_dirs;
  str_list_init(&theme_roots);
  str_list_init(&pixmap_dirs);
  build_search_roots(&theme_roots, &pixmap_dirs);

  const bool ok = build_theme_list(self, &theme_roots);

  // Transfer the pixmap list to the context.
  self->pixmap_dirs = pixmap_dirs;
  str_list_free(&theme_roots);

  if (!ok) {
    icon_theme_destroy(self);
    return NULL;
  }

  return self;
}

void icon_theme_destroy(icon_theme_t* self) {
  if (self == NULL) {
    return;
  }

  for (int i = 0; i < self->count; ++i) {
    icon_theme_entry_t* theme = &self->themes[i];
    for (int k = 0; k < theme->count; ++k) {
      free(theme->dirs[k].path);
    }
    free(theme->dirs);
    free(theme->name);
  }
  free(self->themes);
  str_list_free(&self->pixmap_dirs);
  free(self);
}

char* icon_theme_find(icon_theme_t* self, const char* icon, int pixel_size) {
  if (self == NULL || icon == NULL || icon[0] == 0 || pixel_size < 1) {
    return NULL;
  }

  // Absolute paths are used directly. The loader verifies that the file is a PNG.
  if (icon[0] == '/') {
    return is_regular_file(icon) ? strdup(icon) : NULL;
  }

  if (has_path_separator(icon)) {
    return NULL;
  }

  char* file_name = make_png_file_name(icon);
  if (file_name == NULL) {
    return NULL;
  }

  char* found = NULL;
  for (int i = 0; i < self->count && found == NULL; ++i) {
    found = find_in_theme(&self->themes[i], file_name, pixel_size);
  }

  if (found == NULL) {
    found = find_in_pixmaps(&self->pixmap_dirs, file_name);
  }

  free(file_name);
  return found;
}
