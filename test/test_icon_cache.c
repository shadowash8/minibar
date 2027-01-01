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

#include <icons/icon_cache.h>

#include <dirent.h>
#include <errno.h>
#include <minitest.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include <gfx/image.h>
#include <icons/icon_theme.h>

//-------------------------------------------------------------------------------------------------
// Helpers.
//-------------------------------------------------------------------------------------------------

static char s_root[512];
static char s_theme_dir[2048];
static char s_home[1024];
static char s_data_home[1024];
static char s_data_dirs[1024];

static void make_dirs(const char* path) {
  char buffer[1024];
  snprintf(buffer, sizeof(buffer), "%s", path);

  for (char* p = buffer + 1; *p != 0; ++p) {
    if (*p != '/') {
      continue;
    }
    *p = 0;
    if (mkdir(buffer, 0700) != 0 && errno != EEXIST) {
      abort();
    }
    *p = '/';
  }

  if (mkdir(buffer, 0700) != 0 && errno != EEXIST) {
    abort();
  }
}

static void remove_tree(const char* path) {
  DIR* dir = opendir(path);
  if (dir == NULL) {
    unlink(path);
    return;
  }

  struct dirent* entry = NULL;
  while ((entry = readdir(dir)) != NULL) {
    if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0) {
      continue;
    }

    char child[1024];
    snprintf(child, sizeof(child), "%s/%s", path, entry->d_name);

    struct stat st;
    if (lstat(child, &st) == 0 && S_ISDIR(st.st_mode)) {
      remove_tree(child);
    } else {
      unlink(child);
    }
  }

  closedir(dir);
  rmdir(path);
}

static const char* test_data_dir(void) {
  const char* dir = getenv("TEST_DATA_DIR");
  return (dir != NULL && dir[0] != 0) ? dir : "test/data";
}

static void copy_file(const char* source, const char* destination) {
  FILE* input = fopen(source, "rb");
  FILE* output = fopen(destination, "wb");
  if (input == NULL || output == NULL) {
    if (input != NULL) {
      fclose(input);
    }
    if (output != NULL) {
      fclose(output);
    }
    abort();
  }

  uint8_t buffer[4096];
  size_t num_read = 0;
  while ((num_read = fread(buffer, 1, sizeof(buffer), input)) > 0) {
    if (fwrite(buffer, 1, num_read, output) != num_read) {
      fclose(input);
      fclose(output);
      abort();
    }
  }

  fclose(input);
  fclose(output);
}

static char* join_path(const char* base, const char* suffix) {
  char* path = NULL;
  if (asprintf(&path, "%s/%s", base, suffix) < 0) {
    abort();
  }
  return path;
}

static void copy_fixture(const char* fixture_name, const char* destination) {
  char* source = join_path(test_data_dir(), fixture_name);
  copy_file(source, destination);
  free(source);
}

static void set_test_environment(void) {
  setenv("HOME", s_home, 1);
  setenv("XDG_DATA_HOME", s_data_home, 1);
  setenv("XDG_DATA_DIRS", s_data_dirs, 1);
}

static void setup_test_environment(void) {
  char template[] = "/tmp/minibar_icon_cache_XXXXXX";
  char* root = mkdtemp(template);
  if (root == NULL) {
    abort();
  }
  snprintf(s_root, sizeof(s_root), "%s", root);

  snprintf(s_home, sizeof(s_home), "%s/home", s_root);
  snprintf(s_data_home, sizeof(s_data_home), "%s/xdg-home", s_root);
  snprintf(s_data_dirs, sizeof(s_data_dirs), "%s/system", s_root);
  make_dirs(s_home);
  make_dirs(s_data_home);
  make_dirs(s_data_dirs);

  snprintf(s_theme_dir, sizeof(s_theme_dir), "%s/icons/hicolor/2x2/apps", s_data_home);
  make_dirs(s_theme_dir);

  char* index_path = join_path(s_data_home, "icons/hicolor/index.theme");
  FILE* file = fopen(index_path, "wb");
  if (file == NULL) {
    abort();
  }
  fputs("[Icon Theme]\nName=Test theme\nDirectories=2x2/apps\n", file);
  fclose(file);
  free(index_path);

  char* app_path = join_path(s_theme_dir, "app.png");
  copy_fixture("rgba_2x2.png", app_path);
  free(app_path);

  char* generic_path = join_path(s_theme_dir, "application-x-executable.png");
  copy_fixture("palette_trns_2x2.png", generic_path);
  free(generic_path);

  set_test_environment();
}

static void
check_pixel(const image_t* img, int x, int y, uint8_t b, uint8_t g, uint8_t r, uint8_t a) {
  const uint8_t* pixel = img->pixels + (ptrdiff_t)y * img->byte_stride + (ptrdiff_t)x * 4;
  CHECK_EQ_INT(pixel[0], b);
  CHECK_EQ_INT(pixel[1], g);
  CHECK_EQ_INT(pixel[2], r);
  CHECK_EQ_INT(pixel[3], a);
}

//-------------------------------------------------------------------------------------------------
// Unit tests.
//-------------------------------------------------------------------------------------------------

TEST_MAIN("icon cache") {
  setup_test_environment();

  TEST_CASE("invalid pixel sizes are rejected") {
    CHECK(icon_cache_create(0, NULL) == NULL);
    CHECK(icon_cache_create(-1, NULL) == NULL);

    icon_theme_t* theme = icon_theme_create(NULL);
    CHECK(theme != NULL);
    if (theme != NULL) {
      CHECK(icon_cache_create_with_theme(0, theme) == NULL);
      CHECK(icon_cache_create_with_theme(2, NULL) == NULL);
      icon_theme_unref(theme);
    }
  }

  TEST_CASE("caches can share an icon theme") {
    icon_theme_t* theme = icon_theme_create(NULL);
    CHECK(theme != NULL);
    if (theme == NULL) {
      return;
    }

    icon_cache_t* large = icon_cache_create_with_theme(4, theme);
    icon_cache_t* small = icon_cache_create_with_theme(2, theme);
    CHECK(large != NULL);
    CHECK(small != NULL);

    if (large != NULL) {
      CHECK_EQ_INT(icon_cache_pixel_size(large), 4);
      CHECK(icon_cache_get(large, "app") != NULL);
    }
    if (small != NULL) {
      CHECK_EQ_INT(icon_cache_pixel_size(small), 2);
      CHECK(icon_cache_get(small, "app") != NULL);
    }

    // Destroying the caches only releases their references to the theme.
    icon_cache_destroy(large);
    icon_cache_destroy(small);
    char* path = icon_theme_find(theme, "app", 2);
    CHECK(path != NULL);
    free(path);
    icon_theme_unref(theme);
  }

  TEST_CASE("icons are loaded lazily and cached") {
    icon_cache_t* cache = icon_cache_create(2, NULL);
    CHECK(cache != NULL);
    if (cache == NULL) {
      return;
    }

    const image_t* icon = icon_cache_get(cache, "app");
    CHECK(icon != NULL);
    if (icon != NULL) {
      CHECK_EQ_INT(icon->width, 2);
      CHECK_EQ_INT(icon->height, 2);
      check_pixel(icon, 0, 0, 0, 0, 255, 255);
    }

    // A second lookup returns the same cached image.
    const image_t* again = icon_cache_get(cache, "app");
    CHECK(again == icon);

    icon_cache_destroy(cache);
  }

  TEST_CASE("absolute icon paths are supported") {
    icon_cache_t* cache = icon_cache_create(2, NULL);
    CHECK(cache != NULL);
    if (cache == NULL) {
      return;
    }

    char* absolute_path = join_path(s_theme_dir, "app.png");

    const image_t* icon = icon_cache_get(cache, absolute_path);
    CHECK(icon != NULL);
    if (icon != NULL) {
      check_pixel(icon, 0, 0, 0, 0, 255, 255);
    }

    free(absolute_path);
    icon_cache_destroy(cache);
  }

  TEST_CASE("missing icons fall back to the generic icon") {
    icon_cache_t* cache = icon_cache_create(2, NULL);
    CHECK(cache != NULL);
    if (cache == NULL) {
      return;
    }

    const image_t* generic = icon_cache_get(cache, NULL);
    CHECK(generic != NULL);
    if (generic != NULL) {
      check_pixel(generic, 0, 0, 0, 0, 255, 255);
    }

    CHECK(icon_cache_get(cache, "") == generic);
    CHECK(icon_cache_get(cache, "does-not-exist") == generic);

    icon_cache_destroy(cache);
  }

  TEST_CASE("misses are negatively cached") {
    icon_cache_t* cache = icon_cache_create(2, NULL);
    CHECK(cache != NULL);
    if (cache == NULL) {
      return;
    }

    const image_t* generic = icon_cache_get(cache, "late-icon");
    CHECK(generic != NULL);

    // Create the icon after the first miss. The negative cache entry must still win.
    char* late_path = join_path(s_theme_dir, "late-icon.png");
    copy_fixture("gray_2x2.png", late_path);
    free(late_path);

    CHECK(icon_cache_get(cache, "late-icon") == generic);

    icon_cache_destroy(cache);
  }

  TEST_CASE("least-recently-used entries are evicted") {
    icon_cache_t* cache = icon_cache_create(2, NULL);
    CHECK(cache != NULL);
    if (cache == NULL) {
      return;
    }

    const image_t* generic = icon_cache_get(cache, NULL);
    CHECK(generic != NULL);

    char* lru_paths[32] = {0};
    char icon_names[32][32];
    for (int i = 0; i < 32; ++i) {
      snprintf(icon_names[i], sizeof(icon_names[i]), "lru%d", i);
      char file_name[32];
      snprintf(file_name, sizeof(file_name), "lru%d.png", i);
      lru_paths[i] = join_path(s_theme_dir, file_name);
      copy_fixture("rgba_2x2.png", lru_paths[i]);
    }

    // The generic icon is already cached, so only 31 more entries fit.
    for (int i = 0; i < 31; ++i) {
      CHECK(icon_cache_get(cache, icon_names[i]) != NULL);
    }

    // Touch the generic entry so that lru0 becomes the least recently used entry.
    CHECK(icon_cache_get(cache, NULL) == generic);

    // This insertion evicts lru0.
    CHECK(icon_cache_get(cache, icon_names[31]) != NULL);

    // Remove the evicted icon from disk. lru1 is still cached.
    CHECK(unlink(lru_paths[0]) == 0);
    CHECK(icon_cache_get(cache, icon_names[1]) != NULL);

    // lru0 must be reloaded from disk, fail, and fall back to the cached generic icon.
    CHECK(icon_cache_get(cache, icon_names[0]) == generic);

    for (int i = 0; i < 32; ++i) {
      free(lru_paths[i]);
    }
    icon_cache_destroy(cache);
  }

  TEST_CASE("no generic icon means no fallback") {
    // Use an empty environment for this final test.
    char empty_home[1024];
    char empty_data_home[1024];
    char empty_data_dirs[1024];
    snprintf(empty_home, sizeof(empty_home), "%s/empty-home", s_root);
    snprintf(empty_data_home, sizeof(empty_data_home), "%s/empty-xdg-home", s_root);
    snprintf(empty_data_dirs, sizeof(empty_data_dirs), "%s/empty-system", s_root);
    make_dirs(empty_home);
    make_dirs(empty_data_home);
    make_dirs(empty_data_dirs);

    setenv("HOME", empty_home, 1);
    setenv("XDG_DATA_HOME", empty_data_home, 1);
    setenv("XDG_DATA_DIRS", empty_data_dirs, 1);

    icon_cache_t* cache = icon_cache_create(2, NULL);
    CHECK(cache != NULL);
    if (cache != NULL) {
      CHECK(icon_cache_get(cache, "does-not-exist") == NULL);
      CHECK(icon_cache_get(cache, NULL) == NULL);
      CHECK(icon_cache_try_get(cache, "does-not-exist") == NULL);
      CHECK(icon_cache_try_get(cache, NULL) == NULL);
      icon_cache_destroy(cache);
    }

    set_test_environment();
  }

  remove_tree(s_root);
}
