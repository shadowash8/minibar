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
#include <errno.h>
#include <minitest.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

//-------------------------------------------------------------------------------------------------
// Helpers.
//-------------------------------------------------------------------------------------------------

static char s_root[512];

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

static void make_path(char* buffer, size_t buffer_size, const char* relative_path) {
  snprintf(buffer, buffer_size, "%s/%s", s_root, relative_path);
  make_dirs(buffer);
}

static void write_file(const char* path, const char* contents) {
  FILE* file = fopen(path, "wb");
  if (file == NULL) {
    abort();
  }
  if (contents != NULL && contents[0] != 0) {
    if (fwrite(contents, 1, strlen(contents), file) != strlen(contents)) {
      fclose(file);
      abort();
    }
  }
  fclose(file);
}

// Write a PNG file that only consists of the signature and the start of the IHDR chunk.
static void write_png_header(const char* path, unsigned size) {
  const unsigned char header[24] = {
      0x89,
      'P',
      'N',
      'G',
      '\r',
      '\n',
      0x1a,
      '\n',
      0,
      0,
      0,
      13,
      'I',
      'H',
      'D',
      'R',
      0,
      0,
      (unsigned char)(size >> 8),
      (unsigned char)size,
      0,
      0,
      (unsigned char)(size >> 8),
      (unsigned char)size,
  };
  FILE* file = fopen(path, "wb");
  if (file == NULL) {
    abort();
  }
  if (fwrite(header, 1, sizeof(header), file) != sizeof(header)) {
    fclose(file);
    abort();
  }
  fclose(file);
}

static void write_index(const char* path, const char* directories) {
  char contents[512];
  snprintf(
      contents, sizeof(contents), "[Icon Theme]\nName=Test theme\nDirectories=%s\n", directories);
  write_file(path, contents);
}

static void touch_icon_file(const char* theme_root,
                            const char* theme,
                            const char* directory,
                            const char* name,
                            const char* extension) {
  char relative_dir[512];
  snprintf(relative_dir, sizeof(relative_dir), "%s/%s/%s", theme_root, theme, directory);
  char dir_path[1024];
  make_path(dir_path, sizeof(dir_path), relative_dir);

  char* file_path = NULL;
  if (asprintf(&file_path, "%s/%s.%s", dir_path, name, extension) < 0) {
    abort();
  }
  write_file(file_path, "");
  free(file_path);
}

static void touch_icon(const char* theme_root,
                       const char* theme,
                       const char* directory,
                       const char* name) {
  touch_icon_file(theme_root, theme, directory, name, "png");
}

static void touch_svg(const char* theme_root,
                      const char* theme,
                      const char* directory,
                      const char* name) {
  touch_icon_file(theme_root, theme, directory, name, "svg");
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

static icon_theme_t* create_context_with_themes(const char* themes) {
  icon_theme_t* context = icon_theme_create(themes);
  CHECK(context != NULL);
  return context;
}

static icon_theme_t* create_context(void) {
  icon_theme_t* context = icon_theme_create(NULL);
  CHECK(context != NULL);
  return context;
}

static void expect_found(icon_theme_t* context,
                         const char* icon,
                         int size,
                         const char* expected_substring) {
  char* path = icon_theme_find(context, icon, size);
  CHECK(path != NULL);
  if (path != NULL) {
    CHECK(strstr(path, expected_substring) != NULL);
    free(path);
  }
}

static void expect_not_found(icon_theme_t* context, const char* icon, int size) {
  char* path = icon_theme_find(context, icon, size);
  CHECK(path == NULL);
  free(path);
}

static void setup_test_environment(void) {
  char template[] = "/tmp/minibar_icon_theme_XXXXXX";
  char* root = mkdtemp(template);
  if (root == NULL) {
    abort();
  }
  snprintf(s_root, sizeof(s_root), "%s", root);

  char path[1024];

  // Isolate the test from the host's icon themes.
  snprintf(path, sizeof(path), "%s/home", s_root);
  make_dirs(path);
  setenv("HOME", path, 1);

  snprintf(path, sizeof(path), "%s/xdg-home", s_root);
  setenv("XDG_DATA_HOME", path, 1);

  snprintf(path, sizeof(path), "%s/system", s_root);
  setenv("XDG_DATA_DIRS", path, 1);
}

static void populate_icon_themes(void) {
  char path[1024];

  // hicolor, split across two search roots.
  make_path(path, sizeof(path), "xdg-home/icons/hicolor/48x48/apps");
  touch_icon("xdg-home/icons", "hicolor", "48x48/apps", "tie");
  make_path(path, sizeof(path), "xdg-home/icons/hicolor/64x64/apps");
  touch_icon("xdg-home/icons", "hicolor", "64x64/apps", "shared");
  touch_icon("xdg-home/icons", "hicolor", "64x64/apps", "priority");
  make_path(path, sizeof(path), "xdg-home/icons/hicolor/48x48/apps");
  char index_path[1024];
  snprintf(index_path, sizeof(index_path), "%s/xdg-home/icons/hicolor/index.theme", s_root);
  write_index(index_path, "48x48/apps,64x64/apps");

  make_path(path, sizeof(path), "system/icons/hicolor/48x48/apps");
  touch_icon("system/icons", "hicolor", "48x48/apps", "shared");
  touch_icon("system/icons", "hicolor", "48x48/apps", "tie");
  touch_icon("system/icons", "hicolor", "48x48/apps", "hicolor-only");
  touch_icon("system/icons", "hicolor", "48x48/apps", "vector-first");
  snprintf(index_path, sizeof(index_path), "%s/system/icons/hicolor/index.theme", s_root);
  write_index(index_path, "48x48/apps");

  // A secondary theme with multiple sizes.
  make_path(path, sizeof(path), "system/icons/other/16x16/apps");
  touch_icon("system/icons", "other", "16x16/apps", "priority");
  touch_icon("system/icons", "other", "16x16/apps", "size-test");
  make_path(path, sizeof(path), "system/icons/other/32x32/apps");
  touch_icon("system/icons", "other", "32x32/apps", "other-only");
  make_path(path, sizeof(path), "system/icons/other/64x64/apps");
  touch_icon("system/icons", "other", "64x64/apps", "size-test");
  make_path(path, sizeof(path), "system/icons/other/scalable/apps");
  touch_icon("system/icons", "other", "scalable/apps", "scalable");
  snprintf(index_path, sizeof(index_path), "%s/system/icons/other/index.theme", s_root);
  write_index(index_path, "16x16/apps,32x32/apps,64x64/apps,scalable/apps");

  touch_icon("system/icons", "other", "32x32/apps", "inherit-test");
  touch_icon("system/icons", "other", "16x16/apps", "pixmap-size");

  // A theme that declares its directory sizes in index.theme sections, and inherits another theme.
  touch_icon("system/icons", "alpha", "small/apps", "sized");
  touch_icon("system/icons", "alpha", "small@2/apps", "sized");
  touch_icon("system/icons", "alpha", "big/apps", "sized");
  touch_icon("system/icons", "alpha", "vector/apps", "vector");
  touch_svg("system/icons", "alpha", "vector/apps", "svg-only");
  touch_svg("system/icons", "alpha", "vector/apps", "vector-first");
  touch_svg("system/icons", "alpha", "vector/apps", "both");
  touch_icon("system/icons", "alpha", "big/apps", "both");
  touch_svg("system/icons", "alpha", "small/apps", "fixed-svg");
  touch_icon("system/icons", "alpha", "vector/apps", "scalable-png");
  touch_svg("system/icons", "alpha", "vector/apps", "scalable-png");
  snprintf(index_path, sizeof(index_path), "%s/system/icons/alpha/index.theme", s_root);
  write_file(index_path,
             "[Icon Theme]\n"
             "Name=Alpha\n"
             "Inherits=beta,hicolor\n"
             "Directories=small/apps,big/apps,vector/apps\n"
             "ScaledDirectories=small@2/apps\n"
             "\n"
             "[small/apps]\n"
             "Context=Applications\n"
             "Size=16\n"
             "Type=Fixed\n"
             "\n"
             "[big/apps]\n"
             "Size=64\n"
             "Type=Threshold\n"
             "\n"
             "[vector/apps]\n"
             "Size=64\n"
             "Type=Scalable\n"
             "\n"
             "[small@2/apps]\n"
             "Size=24\n"
             "Scale=2\n"
             "Type=Fixed\n");

  touch_icon("system/icons", "beta", "48x48/apps", "inherit-test");
  snprintf(index_path, sizeof(index_path), "%s/system/icons/beta/index.theme", s_root);
  write_index(index_path, "48x48/apps");

  // Legacy pixmaps directory.
  make_path(path, sizeof(path), "system/pixmaps");
  snprintf(path, sizeof(path), "%s/system/pixmaps/pixmap-only.png", s_root);
  write_file(path, "");
  snprintf(path, sizeof(path), "%s/system/pixmaps/pixmap-size.png", s_root);
  write_png_header(path, 64);
  snprintf(path, sizeof(path), "%s/system/pixmaps/pixmap-vector.svg", s_root);
  write_file(path, "");
}

//-------------------------------------------------------------------------------------------------
// Unit tests.
//-------------------------------------------------------------------------------------------------

TEST_MAIN("icon theme lookup") {
  setup_test_environment();
  populate_icon_themes();

  TEST_CASE("references keep the context alive") {
    icon_theme_t* context = create_context();
    if (context == NULL) {
      return;
    }

    CHECK(icon_theme_ref(context) == context);
    icon_theme_unref(context);
    expect_found(context, "other-only", 32, "/other-only.png");
    icon_theme_unref(context);
  }

  TEST_CASE("hicolor is searched before other themes") {
    icon_theme_t* context = create_context();
    if (context == NULL) {
      return;
    }

    // hicolor has a 64x64 priority icon, while "other" has an exact 16x16 match.
    expect_found(context, "priority", 16, "/hicolor/");

    icon_theme_unref(context);
  }

  TEST_CASE("selected themes are searched before hicolor") {
    icon_theme_t* context = create_context_with_themes("other");
    if (context == NULL) {
      return;
    }

    expect_found(context, "priority", 16, "/other/16x16/apps/priority.png");

    // 16x16 is too small for these sizes, so the search continues to hicolor.
    expect_found(context, "priority", 64, "/hicolor/64x64/apps/priority.png");
    expect_found(context, "priority", 22, "/hicolor/64x64/apps/priority.png");

    // ...but 16x16 is good enough for a slightly larger size.
    expect_found(context, "priority", 21, "/other/16x16/apps/priority.png");

    icon_theme_unref(context);
  }

  TEST_CASE("selected themes are searched in priority order") {
    icon_theme_t* context = create_context_with_themes("beta | other");
    if (context != NULL) {
      expect_found(context, "inherit-test", 40, "/beta/48x48/apps/inherit-test.png");
      icon_theme_unref(context);
    }

    context = create_context_with_themes("  no-such-theme|other |beta");
    if (context != NULL) {
      expect_found(context, "inherit-test", 40, "/other/32x32/apps/inherit-test.png");
      icon_theme_unref(context);
    }
  }

  TEST_CASE("inherited themes are searched") {
    icon_theme_t* context = create_context();
    if (context == NULL) {
      return;
    }

    // Without a selected theme, the best size of all the installed themes is used.
    expect_found(context, "inherit-test", 32, "/other/32x32/apps/inherit-test.png");
    icon_theme_unref(context);

    // The alpha theme inherits the beta theme, which has an adequate size.
    context = create_context_with_themes("alpha");
    if (context == NULL) {
      return;
    }
    expect_found(context, "inherit-test", 32, "/beta/48x48/apps/inherit-test.png");

    icon_theme_unref(context);
  }

  TEST_CASE("directory sizes are read from index.theme") {
    icon_theme_t* context = create_context_with_themes("alpha");
    if (context == NULL) {
      return;
    }

    expect_found(context, "sized", 16, "/alpha/small/apps/sized.png");
    expect_found(context, "sized", 48, "/alpha/small@2/apps/sized.png");
    expect_found(context, "sized", 60, "/alpha/big/apps/sized.png");

    icon_theme_unref(context);
  }

  TEST_CASE("the size of unthemed icons is taken into account") {
    icon_theme_t* context = create_context();
    if (context == NULL) {
      return;
    }

    expect_found(context, "pixmap-size", 64, "/system/pixmaps/pixmap-size.png");

    // The pixmap is too small, and the other theme does not have a better size.
    expect_found(context, "pixmap-size", 200, "/system/pixmaps/pixmap-size.png");
    icon_theme_unref(context);

    // An exact match in a selected theme wins.
    context = create_context_with_themes("other");
    if (context == NULL) {
      return;
    }
    expect_found(context, "pixmap-size", 16, "/other/16x16/apps/pixmap-size.png");

    icon_theme_unref(context);
  }

  TEST_CASE("other installed themes are used as fallback") {
    icon_theme_t* context = create_context();
    if (context == NULL) {
      return;
    }

    expect_found(context, "other-only", 32, "/other/32x32/apps/other-only.png");
    expect_not_found(context, "no-such-icon", 32);

    icon_theme_unref(context);
  }

  TEST_CASE("the best size variant is selected") {
    icon_theme_t* context = create_context();
    if (context == NULL) {
      return;
    }

    expect_found(context, "size-test", 48, "/other/64x64/apps/size-test.png");
    expect_found(context, "size-test", 16, "/other/16x16/apps/size-test.png");
    expect_found(context, "size-test", 100, "/other/64x64/apps/size-test.png");

    icon_theme_unref(context);
  }

  TEST_CASE("themes are merged across search roots") {
    icon_theme_t* context = create_context();
    if (context == NULL) {
      return;
    }

    expect_found(context, "shared", 48, "/system/icons/hicolor/48x48/apps/shared.png");
    expect_found(context, "hicolor-only", 48, "/system/icons/hicolor/48x48/apps/hicolor-only.png");

    // Equal size variants prefer the earlier search root.
    expect_found(context, "tie", 48, "/xdg-home/icons/hicolor/48x48/apps/tie.png");

    icon_theme_unref(context);
  }

  TEST_CASE("raster icons in scalable directories use the directory size") {
    icon_theme_t* context = create_context_with_themes("alpha");
    if (context == NULL) {
      return;
    }

    expect_found(context, "vector", 64, "/alpha/vector/apps/vector.png");

    // A directory without a known size is ignored.
    expect_not_found(context, "scalable", 32);

    icon_theme_unref(context);
  }

#ifdef HAS_SVG
  TEST_CASE("SVG icons are found in scalable directories") {
    icon_theme_t* context = create_context_with_themes("alpha");
    if (context == NULL) {
      return;
    }

    expect_found(context, "svg-only", 32, "/alpha/vector/apps/svg-only.svg");
    expect_found(context, "svg-only", 512, "/alpha/vector/apps/svg-only.svg");
    expect_found(context, "svg-only.svg", 32, "/alpha/vector/apps/svg-only.svg");
    expect_found(context, "svg-only.png", 32, "/alpha/vector/apps/svg-only.svg");

    icon_theme_unref(context);
  }

  TEST_CASE("SVG icons are found in themes that are not selected") {
    icon_theme_t* context = create_context();
    if (context == NULL) {
      return;
    }

    expect_found(context, "svg-only", 32, "/alpha/vector/apps/svg-only.svg");

    icon_theme_unref(context);
  }

  TEST_CASE("a PNG that is large enough is preferred over an SVG") {
    icon_theme_t* context = create_context_with_themes("alpha");
    if (context == NULL) {
      return;
    }

    expect_found(context, "both", 48, "/alpha/big/apps/both.png");
    expect_found(context, "both", 64, "/alpha/big/apps/both.png");
    expect_found(context, "both", 65, "/alpha/vector/apps/both.svg");
    expect_found(context, "both", 256, "/alpha/vector/apps/both.svg");

    icon_theme_unref(context);
  }

  TEST_CASE("an SVG in a selected theme is used before hicolor") {
    icon_theme_t* context = create_context_with_themes("alpha");
    if (context == NULL) {
      return;
    }

    expect_found(context, "vector-first", 48, "/alpha/vector/apps/vector-first.svg");

    icon_theme_unref(context);
  }

  TEST_CASE("SVG icons are only used from scalable directories") {
    icon_theme_t* context = create_context_with_themes("alpha");
    if (context == NULL) {
      return;
    }

    expect_not_found(context, "fixed-svg", 16);

    // A scalable directory can hold both formats (the directory size is 64).
    expect_found(context, "scalable-png", 64, "/alpha/vector/apps/scalable-png.png");
    expect_found(context, "scalable-png", 128, "/alpha/vector/apps/scalable-png.svg");

    icon_theme_unref(context);
  }

  TEST_CASE("unthemed SVG icons are found") {
    icon_theme_t* context = create_context();
    if (context == NULL) {
      return;
    }

    expect_found(context, "pixmap-vector", 32, "/system/pixmaps/pixmap-vector.svg");

    icon_theme_unref(context);
  }
#else
  TEST_CASE("SVG icons are ignored without SVG support") {
    icon_theme_t* context = create_context_with_themes("alpha");
    if (context == NULL) {
      return;
    }

    expect_not_found(context, "svg-only", 32);
    expect_not_found(context, "pixmap-vector", 32);
    expect_found(context, "both", 256, "/alpha/big/apps/both.png");
    expect_found(context, "vector-first", 48, "/hicolor/48x48/apps/vector-first.png");

    icon_theme_unref(context);
  }
#endif

  TEST_CASE("pixmaps directories are used as a final fallback") {
    icon_theme_t* context = create_context();
    if (context == NULL) {
      return;
    }

    expect_found(context, "pixmap-only", 32, "/system/pixmaps/pixmap-only.png");

    icon_theme_unref(context);
  }

  TEST_CASE("absolute paths are returned directly") {
    icon_theme_t* context = create_context();
    if (context == NULL) {
      return;
    }

    char absolute_path[1024];
    snprintf(absolute_path,
             sizeof(absolute_path),
             "%s/system/icons/other/32x32/apps/other-only.png",
             s_root);
    expect_found(context, absolute_path, 32, absolute_path);
    expect_not_found(context, "/this/file/does/not/exist.png", 32);

    icon_theme_unref(context);
  }

  TEST_CASE("unsupported extensions are replaced with .png") {
    icon_theme_t* context = create_context();
    if (context == NULL) {
      return;
    }

    expect_found(context, "other-only.svg", 32, "/other-only.png");
    expect_found(context, "other-only.xpm", 32, "/other-only.png");

    icon_theme_unref(context);
  }

  TEST_CASE("path traversal is rejected") {
    icon_theme_t* context = create_context();
    if (context == NULL) {
      return;
    }

    expect_not_found(context, "../other-only", 32);
    expect_not_found(context, "foo/bar", 32);
    expect_not_found(context, "foo\\bar", 32);
    expect_not_found(context, "..", 32);
    expect_not_found(context, "", 32);
    CHECK(icon_theme_find(context, "other-only", 0) == NULL);

    icon_theme_unref(context);
  }

  remove_tree(s_root);
}
