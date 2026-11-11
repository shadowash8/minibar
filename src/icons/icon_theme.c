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
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#include <base/ini.h>
#include <base/str_list.h>
#include <base/string_utils.h>

#define LOG_MODULE "icon_theme"
#define LOG_ENABLE_DBG 0
#include <base/log.h>

#define NO_SIZE_PENALTY 100000
#define MAX_INHERIT_DEPTH 8
#define MAX_ICON_SIZE 4096
#define MAX_ICON_SCALE 16

// A vector icon is preferred over magnifying a smaller raster icon, but not over a raster icon that
// is at least as large as the requested size.
#define VECTOR_SCORE (NO_SIZE_PENALTY - 1)

// Vector icons (SVG) are only looked for when they can be loaded.
#ifdef HAS_SVG
static const bool HAS_VECTOR_ICONS = true;
#else
static const bool HAS_VECTOR_ICONS = false;
#endif

//-------------------------------------------------------------------------------------------------
// Private types.
//-------------------------------------------------------------------------------------------------

typedef struct {
  char* path;
  int size;  // Pixel size of the icons in the directory (nominal size times scale).
  int root_index;
  bool scalable;  // The directory may hold vector icons, which can be rendered at any size.
} icon_dir_t;

typedef struct {
  char* name;
  icon_dir_t* dirs;
  int count;
  int capacity;
  str_list_t inherits;
  bool in_chain;
} icon_theme_entry_t;

struct icon_theme_s {
  icon_theme_entry_t* themes;  // themes[0] is always hicolor.
  int count;
  int capacity;
  int* chain;  // Indices of the themes to search first, in priority order.
  int chain_count;
  str_list_t unthemed_dirs;
};

// A directory that is declared by an index.theme file.
typedef struct {
  char* name;
  int size;
  int scale;
  bool scalable;
} index_dir_t;

typedef struct {
  index_dir_t* dirs;
  int count;
  int capacity;
  int last;  // The most recently matched directory (sections usually come in list order).
} index_t;

// The file names to look for during a lookup.
typedef struct {
  char* png;
  char* svg;  // NULL if vector icons are not supported.
} icon_names_t;

// The best icon file found so far during a lookup.
typedef struct {
  char* path;
  int size;
  int score;
  int root_index;
} candidate_t;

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

// Build a "<name><extension>" file name. If the icon value already has an image extension, that
// extension is replaced. This also handles desktop files that (incorrectly) include an extension.
static char* make_file_name(const char* icon, const char* extension) {
  size_t base_len = strlen(icon);

  static const char* const REPLACE_SUFFIXES[] = {
      ".png",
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

  const size_t len = base_len + strlen(extension) + 1;
  char* name = (char*)malloc(len);
  if (name == NULL) {
    return NULL;
  }
  snprintf(name, len, "%.*s%s", (int)base_len, icon, extension);
  return name;
}

// Get the path of a file in a directory, or NULL if there is no such file.
static char* find_file(const char* dir, const char* file_name) {
  if (file_name == NULL) {
    return NULL;
  }
  char* path = join_path(dir, file_name, "");
  if (path != NULL && !is_regular_file(path)) {
    free(path);
    path = NULL;
  }
  return path;
}

//-------------------------------------------------------------------------------------------------
// Theme loading.
//-------------------------------------------------------------------------------------------------

// Owns the path handed to it, so the parameter is intentionally non-const.
static bool theme_add_dir(icon_theme_entry_t* entry,
                          char* path,  // NOLINT(readability-non-const-parameter)
                          int size,
                          int root_index,
                          bool scalable) {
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
      .scalable = scalable,
  };
  ++entry->count;
  return true;
}

// Derive the icon size from a directory name such as "48x48/apps" or "48x48@2x/apps". This is the
// fallback for themes that do not declare the size of a directory in its index.theme section.
static void parse_directory_name(const char* dir, int* size, int* scale) {
  *size = 0;
  *scale = 1;

  const char* x = strchr(dir, 'x');
  if (x == NULL) {
    return;
  }

  char* end = NULL;
  const long width = strtol(dir, &end, 10);
  if (end != x || width < 1 || width > MAX_ICON_SIZE) {
    return;
  }

  const long height = strtol(x + 1, &end, 10);
  if (end == x + 1 || height < 1 || height > MAX_ICON_SIZE) {
    return;
  }

  if (*end == '@') {
    const char* scale_str = end + 1;
    const long value = strtol(scale_str, &end, 10);
    if (end == scale_str || value < 1 || value > MAX_ICON_SCALE) {
      return;
    }
    *scale = (int)value;
  }

  *size = (int)width;
}

// Get the next item of a comma separated list, with surrounding whitespace removed. The list is
// modified in place.
static char* next_list_item(char** cursor, char separator) {
  char* item = *cursor;
  if (item == NULL) {
    return NULL;
  }

  char* end = strchr(item, separator);
  if (end != NULL) {
    *cursor = end + 1;
  } else {
    *cursor = NULL;
    end = item + strlen(item);
  }

  while (is_whitespace(*item)) {
    ++item;
  }
  while (end > item && is_whitespace(end[-1])) {
    --end;
  }
  *end = 0;
  return item;
}

static index_dir_t* index_add_dir(index_t* index, const char* name, size_t name_len) {
  if (index->count >= index->capacity) {
    const int new_capacity = index->capacity > 0 ? index->capacity * 2 : 64;
    index_dir_t* new_dirs =
        (index_dir_t*)realloc(index->dirs, (size_t)new_capacity * sizeof(index_dir_t));
    if (new_dirs == NULL) {
      return NULL;
    }
    index->dirs = new_dirs;
    index->capacity = new_capacity;
  }

  char* name_copy = strndup(name, name_len);
  if (name_copy == NULL) {
    return NULL;
  }

  index_dir_t* dir = &index->dirs[index->count];
  *dir = (index_dir_t){.name = name_copy, .size = 0, .scale = 1, .scalable = false};
  parse_directory_name(name_copy, &dir->size, &dir->scale);
  index->last = index->count;
  ++index->count;
  return dir;
}

// Find the directory for an index.theme section, or add it if it is not listed.
static index_dir_t* index_get_dir(index_t* index, const char* name, size_t name_len) {
  for (int i = 0; i < index->count; ++i) {
    const int k = (index->last + i) % index->count;
    index_dir_t* dir = &index->dirs[k];
    if (strncmp(dir->name, name, name_len) == 0 && dir->name[name_len] == 0) {
      index->last = k;
      return dir;
    }
  }
  return index_add_dir(index, name, name_len);
}

static void index_add_dir_list(index_t* index, const char* list) {
  char* copy = strdup(list);
  if (copy == NULL) {
    return;
  }

  char* cursor = copy;
  for (char* item = next_list_item(&cursor, ','); item != NULL;
       item = next_list_item(&cursor, ',')) {
    if (item[0] != 0) {
      index_add_dir(index, item, strlen(item));
    }
  }
  index->last = 0;

  free(copy);
}

static void add_inherits(icon_theme_entry_t* entry, const char* list) {
  char* copy = strdup(list);
  if (copy == NULL) {
    return;
  }

  char* cursor = copy;
  for (char* item = next_list_item(&cursor, ','); item != NULL;
       item = next_list_item(&cursor, ',')) {
    str_list_add(&entry->inherits, item);
  }

  free(copy);
}

static void parse_index_line(const ini_t* ini, index_t* index, icon_theme_entry_t* entry) {
  static const char THEME_SECTION[] = "Icon Theme";

  // Keys are on the form "section.name", where the section is a directory or "Icon Theme".
  const char* key = ini_get_key(ini);
  const char* value = ini_as_str(ini);
  const char* dot = key != NULL ? strrchr(key, '.') : NULL;
  if (dot == NULL || value == NULL) {
    return;
  }
  const size_t section_len = (size_t)(dot - key);
  const char* name = dot + 1;

  if (section_len == sizeof(THEME_SECTION) - 1 && memcmp(key, THEME_SECTION, section_len) == 0) {
    if (strcmp(name, "Directories") == 0 || strcmp(name, "ScaledDirectories") == 0) {
      index_add_dir_list(index, value);
    } else if (strcmp(name, "Inherits") == 0) {
      add_inherits(entry, value);
    }
    return;
  }

  const bool is_size = strcmp(name, "Size") == 0;
  const bool is_scale = strcmp(name, "Scale") == 0;
  const bool is_type = strcmp(name, "Type") == 0;
  if (!is_size && !is_scale && !is_type) {
    return;
  }

  index_dir_t* dir = index_get_dir(index, key, section_len);
  if (dir == NULL) {
    return;
  }

  if (is_type) {
    // Scalable directories may hold vector icons.
    dir->scalable = str_equal_ignore_case(value, "Scalable");
    return;
  }

  const int number = ini_as_int(ini);
  if (is_size && number >= 1 && number <= MAX_ICON_SIZE) {
    dir->size = number;
  } else if (is_scale && number >= 1 && number <= MAX_ICON_SCALE) {
    dir->scale = number;
  }
}

static bool parse_theme_index(const char* index_path,
                              icon_theme_entry_t* entry,
                              const char* theme_root,
                              int root_index) {
  ini_t* ini = ini_open(index_path);
  if (ini == NULL) {
    return false;
  }

  index_t index = {.dirs = NULL, .count = 0, .capacity = 0, .last = 0};
  while (ini_next(ini)) {
    if (ini_has_key_value(ini)) {
      parse_index_line(ini, &index, entry);
    }
  }
  ini_close(ini);

  bool found_directories = false;
  for (int i = 0; i < index.count; ++i) {
    index_dir_t* dir = &index.dirs[i];
    // Directories of all types are used: a scalable directory may hold raster icons that are
    // drawn for the nominal size of the directory.
    if (dir->size > 0 || (dir->scalable && HAS_VECTOR_ICONS)) {
      char* dir_path = join_path(theme_root, entry->name, dir->name);
      if (dir_path != NULL) {
        if (theme_add_dir(entry, dir_path, dir->size * dir->scale, root_index, dir->scalable)) {
          found_directories = true;
        } else {
          free(dir_path);
        }
      }
    }
    free(dir->name);
  }
  free(index.dirs);

  return found_directories;
}

static int find_theme(const icon_theme_t* self, const char* name) {
  for (int i = 0; i < self->count; ++i) {
    if (strcmp(self->themes[i].name, name) == 0) {
      return i;
    }
  }
  return -1;
}

static icon_theme_entry_t* add_theme(icon_theme_t* self, const char* name) {
  const int existing = find_theme(self, name);
  if (existing >= 0) {
    return &self->themes[existing];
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
      .in_chain = false,
  };
  str_list_init(&entry->inherits);
  ++self->count;
  return entry;
}

static int compare_strings(const void* a, const void* b) {
  const char* const* lhs = (const char* const*)a;
  const char* const* rhs = (const char* const*)b;
  return strcmp(*lhs, *rhs);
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
  // hicolor is always the first theme in the list.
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

// Collect the directories that can hold icon themes, and the legacy pixmaps directories.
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

// Add a theme and the themes that it inherits from (depth first) to the search chain.
static void chain_add(icon_theme_t* self, const char* name, int depth) {
  const int index = find_theme(self, name);
  if (index < 0) {
    LOG_DBG("icon theme \"%s\" is not installed", name);
    return;
  }

  // hicolor is always added last.
  icon_theme_entry_t* entry = &self->themes[index];
  if (index == 0 || entry->in_chain) {
    return;
  }
  entry->in_chain = true;
  self->chain[self->chain_count] = index;
  ++self->chain_count;

  if (depth >= MAX_INHERIT_DEPTH) {
    return;
  }
  for (int i = 0; i < entry->inherits.count; ++i) {
    chain_add(self, entry->inherits.items[i], depth + 1);
  }
}

static bool build_chain(icon_theme_t* self, const char* themes) {
  self->chain = (int*)malloc((size_t)self->count * sizeof(int));
  if (self->chain == NULL) {
    return false;
  }

  char* copy = strdup(themes != NULL ? themes : "");
  if (copy == NULL) {
    return false;
  }
  char* cursor = copy;
  for (char* item = next_list_item(&cursor, '|'); item != NULL;
       item = next_list_item(&cursor, '|')) {
    if (item[0] != 0) {
      chain_add(self, item, 0);
    }
  }
  free(copy);

  self->themes[0].in_chain = true;
  self->chain[self->chain_count] = 0;
  ++self->chain_count;
  return true;
}

//-------------------------------------------------------------------------------------------------
// Lookup.
//-------------------------------------------------------------------------------------------------

// Lower is better: an exact match, then the smallest larger size, then the largest smaller size.
static int size_score(int size, int target) {
  if (size == target) {
    return 0;
  }
  if (size > target) {
    return 1 + (size - target);
  }
  return NO_SIZE_PENALTY + (target - size);
}

// An icon is good enough if it does not have to be magnified by more than 4/3.
static bool is_adequate(const candidate_t* candidate, int target) {
  return candidate->path != NULL && (candidate->size * 4) >= (target * 3);
}

// Get the pixel size of a PNG file, or zero if it can not be determined.
static int png_file_size(const char* path) {
  static const uint8_t SIGNATURE[8] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n'};

  FILE* file = fopen(path, "rb");
  if (file == NULL) {
    return 0;
  }
  uint8_t header[24];
  const size_t num_read = fread(header, 1, sizeof(header), file);
  fclose(file);

  if (num_read != sizeof(header) || memcmp(header, SIGNATURE, sizeof(SIGNATURE)) != 0 ||
      memcmp(&header[12], "IHDR", 4) != 0) {
    return 0;
  }

  // The width and height are big endian. Ignore sizes that do not fit in 16 bits.
  if (header[16] != 0 || header[17] != 0 || header[20] != 0 || header[21] != 0) {
    return 0;
  }
  const int width = (header[18] << 8) | header[19];
  const int height = (header[22] << 8) | header[23];
  return width < height ? width : height;
}

// Replace the candidate with a file in a theme directory, if the file exists and is better. Equal
// variants prefer the earlier search root within the theme.
static void consider_themed(candidate_t* best,
                            const icon_dir_t* dir,
                            const char* file_name,
                            int size,
                            int score) {
  // Only look for the file if it would be an improvement.
  if (best->path != NULL &&
      (score > best->score || (score == best->score && dir->root_index >= best->root_index))) {
    return;
  }

  char* path = find_file(dir->path, file_name);
  if (path == NULL) {
    return;
  }

  free(best->path);
  *best = (candidate_t){
      .path = path,
      .size = size,
      .score = score,
      .root_index = dir->root_index,
  };
}

// Update the candidate if the theme has a better variant of the icon, but never replace an equally
// good icon from another theme.
static void search_theme(const icon_theme_entry_t* theme,
                         const icon_names_t* names,
                         int pixel_size,
                         candidate_t* best) {
  if (best->path != NULL) {
    best->root_index = -1;
  }

  for (int i = 0; i < theme->count; ++i) {
    const icon_dir_t* dir = &theme->dirs[i];

    // Raster icons are drawn for the size of the directory.
    if (dir->size > 0) {
      consider_themed(best, dir, names->png, dir->size, size_score(dir->size, pixel_size));
    }

    // Vector icons fit any size. They are only looked for in scalable directories, which is where
    // themes keep them, to avoid a second file lookup in every other directory.
    if (dir->scalable) {
      consider_themed(best, dir, names->svg, pixel_size, VECTOR_SCORE);
    }
  }
}

// Replace the candidate with an icon that is not part of a theme, if it is better. Takes ownership
// of the path, so the parameter is intentionally non-const.
// NOLINTNEXTLINE(readability-non-const-parameter)
static void consider_unthemed(candidate_t* best, char* path, int size, int score) {
  if (path == NULL) {
    return;
  }
  if (best->path != NULL && score >= best->score) {
    free(path);
    return;
  }

  free(best->path);
  *best = (candidate_t){.path = path, .size = size, .score = score, .root_index = -1};
}

// Update the candidate if there is a better icon that is not part of a theme.
static void search_unthemed(const str_list_t* dirs,
                            const icon_names_t* names,
                            int pixel_size,
                            candidate_t* best) {
  for (int i = 0; i < dirs->count && !is_adequate(best, pixel_size); ++i) {
    char* png_path = find_file(dirs->items[i], names->png);
    if (png_path != NULL) {
      const int size = png_file_size(png_path);
      consider_unthemed(best, png_path, size, size_score(size, pixel_size));
    }

    consider_unthemed(best, find_file(dirs->items[i], names->svg), pixel_size, VECTOR_SCORE);
  }
}

//-------------------------------------------------------------------------------------------------
// Public API.
//-------------------------------------------------------------------------------------------------

icon_theme_t* icon_theme_create(const char* themes) {
  icon_theme_t* self = (icon_theme_t*)calloc(1, sizeof(icon_theme_t));
  if (self == NULL) {
    return NULL;
  }
  str_list_init(&self->unthemed_dirs);

  str_list_t theme_roots;
  str_list_t pixmap_dirs;
  str_list_init(&theme_roots);
  str_list_init(&pixmap_dirs);
  build_search_roots(&theme_roots, &pixmap_dirs);

  const bool ok = build_theme_list(self, &theme_roots) && build_chain(self, themes);

  // Unthemed icons can be found directly in the theme roots and in the pixmaps directories.
  for (int i = 0; i < theme_roots.count; ++i) {
    str_list_add(&self->unthemed_dirs, theme_roots.items[i]);
  }
  for (int i = 0; i < pixmap_dirs.count; ++i) {
    str_list_add(&self->unthemed_dirs, pixmap_dirs.items[i]);
  }
  str_list_free(&theme_roots);
  str_list_free(&pixmap_dirs);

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
    str_list_free(&theme->inherits);
  }
  free(self->themes);
  free(self->chain);
  str_list_free(&self->unthemed_dirs);
  free(self);
}

char* icon_theme_find(icon_theme_t* self, const char* icon, int pixel_size) {
  if (self == NULL || icon == NULL || icon[0] == 0 || pixel_size < 1) {
    return NULL;
  }

  // Absolute paths are used directly. The loader verifies that the file format is supported.
  if (icon[0] == '/') {
    return is_regular_file(icon) ? strdup(icon) : NULL;
  }

  if (has_path_separator(icon)) {
    return NULL;
  }

  icon_names_t names = {
      .png = make_file_name(icon, ".png"),
      .svg = HAS_VECTOR_ICONS ? make_file_name(icon, ".svg") : NULL,
  };
  if (names.png == NULL) {
    free(names.svg);
    return NULL;
  }

  candidate_t best = {.path = NULL, .size = 0, .score = 0, .root_index = -1};

  // 1) The selected themes, the themes that they inherit from and hicolor, in priority order. The
  // first theme that has the icon in an adequate size wins.
  for (int i = 0; i < self->chain_count && !is_adequate(&best, pixel_size); ++i) {
    search_theme(&self->themes[self->chain[i]], &names, pixel_size, &best);
  }

  // 2) Icons that are not part of a theme.
  search_unthemed(&self->unthemed_dirs, &names, pixel_size, &best);

  // 3) The best size from any other installed theme. If there is no adequate size anywhere, the
  // result is the best of the inadequate sizes (preferring 1, 2 and 3 in that order).
  if (!is_adequate(&best, pixel_size)) {
    for (int i = 0; i < self->count; ++i) {
      if (!self->themes[i].in_chain) {
        search_theme(&self->themes[i], &names, pixel_size, &best);
      }
    }
  }

  free(names.png);
  free(names.svg);
  return best.path;
}
