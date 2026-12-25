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

#include <minitest.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

//-------------------------------------------------------------------------------------------------
// Helpers.
//-------------------------------------------------------------------------------------------------

// A temporary directory that acts as XDG_CONFIG_HOME, with the user configuration file and a
// themes directory.
static char s_tmpdir[64];

static void write_file(const char* rel_path, const char* str) {
  char path[256];
  snprintf(path, sizeof(path), "%s/%s", s_tmpdir, rel_path);
  FILE* f = fopen(path, "wb");
  if (f == NULL || fputs(str, f) < 0 || fclose(f) != 0) {
    abort();
  }
}

static void make_dir(const char* rel_path) {
  char path[256];
  snprintf(path, sizeof(path), "%s/%s", s_tmpdir, rel_path);
  if (mkdir(path, 0700) != 0) {
    abort();
  }
}

static void setup(void) {
  char template[] = "/tmp/config_test_XXXXXX";
  if (mkdtemp(template) == NULL) {
    abort();
  }
  snprintf(s_tmpdir, sizeof(s_tmpdir), "%s", template);
  make_dir("minibar");
  make_dir("minibar/themes");

  // Only the files in the temporary directory may be found.
  setenv("XDG_CONFIG_HOME", s_tmpdir, 1);
  setenv("XDG_CONFIG_DIRS", "/nonexistent", 1);
  setenv("XDG_DATA_HOME", "/nonexistent", 1);
  setenv("XDG_DATA_DIRS", "/nonexistent", 1);
  setenv("HOME", "/nonexistent", 1);
  unsetenv("MINIBAR_THEMEDIR");
}

static void teardown(void) {
  char cmd[128];
  snprintf(cmd, sizeof(cmd), "rm -rf %s", s_tmpdir);
  if (system(cmd) != 0) {
    abort();
  }
}

// Load a configuration with the given contents of the user configuration file.
static config_t* load(const char* str) {
  write_file("minibar/minibar.ini", str);
  return config_load();
}

//-------------------------------------------------------------------------------------------------
// Unit tests.
//-------------------------------------------------------------------------------------------------

static void test_defaults(void) {
  TEST_CASE("Defaults") {
    // GIVEN
    // WHEN
    config_t* cfg = load("");

    // THEN
    CHECK_EQ_STR(cfg->main_icon_theme, "hicolor");
    CHECK_EQ_STR(cfg->main_font, "Noto Sans");
    CHECK_EQ_INT(cfg->bar_height, 32);
    CHECK_EQ_INT((int)cfg->bar_position, (int)BAR_POSITION_TOP);
    CHECK_EQ_INT(cfg->bar_shadow_size, 6);
    CHECK_EQ_UINTX(cfg->bar_color_fg, 0xeeeeeeffU);
    CHECK_EQ_UINTX(cfg->popup_color_bg_top, color_from_straight(0x22201cf8U));
    CHECK_EQ_BOOL(cfg->popup_detached, false);
    CHECK_EQ_BOOL(cfg->workspace_enabled, false);
    CHECK_EQ_BOOL(cfg->osd_enabled, true);
    CHECK_EQ_STR(cfg->clock_tool, "");
    CHECK_EQ_STR(cfg->launch_icon, "");
    CHECK(strlen(cfg->launch_menu) > 0);

    config_destroy(cfg);
  }
}

static void test_types(void) {
  TEST_CASE("Types") {
    // GIVEN
    static const char* TEST_STR =
        "[main]\n"
        "icon_theme = Papirus|hicolor\n"
        "[bar]\n"
        "height = 40\n"
        "position = bottom\n"
        "color_fg = 102030\n"
        "[popup]\n"
        "detached = true\n"
        "[launch]\n"
        "icon = ~/.config/minibar/arch.svg\n"
        "[workspace]\n"
        "enabled = yes\n"
        "[osd]\n"
        "enabled = off\n";

    // WHEN
    config_t* cfg = load(TEST_STR);

    // THEN
    CHECK_EQ_STR(cfg->main_icon_theme, "Papirus|hicolor");
    CHECK_EQ_INT(cfg->bar_height, 40);
    CHECK_EQ_INT((int)cfg->bar_position, (int)BAR_POSITION_BOTTOM);
    CHECK_EQ_UINTX(cfg->bar_color_fg, 0x102030ffU);
    CHECK_EQ_BOOL(cfg->popup_detached, true);
    CHECK_EQ_STR(cfg->launch_icon, "~/.config/minibar/arch.svg");
    CHECK_EQ_BOOL(cfg->workspace_enabled, true);
    CHECK_EQ_BOOL(cfg->osd_enabled, false);

    config_destroy(cfg);
  }
}

static void test_colors(void) {
  TEST_CASE("Color forms") {
    // GIVEN
    static const char* TEST_STR =
        "[bar]\n"
        "color_bg_top = 1a2\n"
        "color_bg_bottom = 1a2b\n"
        "color_fg = 0x11AAbb\n"
        "color_focus = 11aabb80\n"
        "[main]\n"
        "color_shadow = 0X12345678\n";

    // WHEN
    config_t* cfg = load(TEST_STR);

    // THEN
    CHECK_EQ_UINTX(cfg->bar_color_bg_top, 0x11aa22ffU);
    CHECK_EQ_UINTX(cfg->bar_color_bg_bottom, color_from_straight(0x11aa22bbU));
    CHECK_EQ_UINTX(cfg->bar_color_fg, 0x11aabbffU);
    CHECK_EQ_UINTX(cfg->bar_color_focus, color_from_straight(0x11aabb80U));
    CHECK_EQ_UINTX(cfg->main_color_shadow, color_from_straight(0x12345678U));

    config_destroy(cfg);
  }
}

static void test_clamping(void) {
  TEST_CASE("Numbers are clamped to their range") {
    // GIVEN
    static const char* TEST_STR =
        "[bar]\n"
        "height = -5\n"
        "shadow_size = 100000\n"
        "[popup]\n"
        "scale = 1000000\n"
        "shadow_size = -1\n"
        "[audio]\n"
        "step = 0\n"
        "max_volume = 99999999999999999999\n"
        "[launcher]\n"
        "visible_rows = 0\n"
        "recent_apps = 33\n";

    // WHEN
    config_t* cfg = load(TEST_STR);

    // THEN
    CHECK_EQ_INT(cfg->bar_height, 8);
    CHECK_EQ_INT(cfg->bar_shadow_size, 128);
    CHECK_EQ_INT(cfg->popup_scale, 400);
    CHECK_EQ_INT(cfg->popup_shadow_size, 0);
    CHECK_EQ_INT(cfg->audio_step, 1);
    CHECK_EQ_INT(cfg->audio_max_volume, 150);
    CHECK_EQ_INT(cfg->launcher_visible_rows, 1);
    CHECK_EQ_INT(cfg->launcher_recent_apps, 32);

    config_destroy(cfg);
  }
}

static void test_invalid_values(void) {
  TEST_CASE("Invalid values keep the default") {
    // GIVEN
    static const char* TEST_STR =
        "[bar]\n"
        "height = 40px\n"
        "position = left\n"
        "shadow_size =\n"
        "color_fg = zzz\n"
        "color_focus = #112233\n"
        "color_bg_top = 12345\n"
        "color_bg_bottom = 12345g\n"
        "[popup]\n"
        "scale = big\n"
        "[workspace]\n"
        "enabled = maybe\n"
        "[osd]\n"
        "enabled = 2\n"
        "[nosuch]\n"
        "key = 1\n"
        "[audio]\n"
        "cue = false\n"
        "[brightness]\n"
        "step = 7\n";

    // WHEN
    config_t* cfg = load(TEST_STR);

    // THEN
    CHECK_EQ_INT(cfg->bar_height, 32);
    CHECK_EQ_INT((int)cfg->bar_position, (int)BAR_POSITION_TOP);
    CHECK_EQ_INT(cfg->bar_shadow_size, 6);
    CHECK_EQ_UINTX(cfg->bar_color_fg, 0xeeeeeeffU);
    CHECK_EQ_UINTX(cfg->bar_color_focus, 0x443328ffU);
    CHECK_EQ_UINTX(cfg->bar_color_bg_top, 0x181818ffU);
    CHECK_EQ_UINTX(cfg->bar_color_bg_bottom, 0x101010ffU);
    CHECK_EQ_INT(cfg->popup_scale, 100);
    CHECK_EQ_BOOL(cfg->workspace_enabled, false);
    CHECK_EQ_BOOL(cfg->osd_enabled, true);

    // Keys that have been renamed (here "audio.cue") are unrecognized keys.
    CHECK_EQ_BOOL(cfg->audio_cue_enabled, true);

    // ...and the keys after the invalid ones are still loaded.
    CHECK_EQ_INT(cfg->brightness_step, 7);

    config_destroy(cfg);
  }

  TEST_CASE("Too long strings keep the default") {
    // GIVEN
    static char s_str[4096];
    const int prefix_len = snprintf(s_str, sizeof(s_str), "[clock]\ntool = ");
    memset(&s_str[prefix_len], 'x', 2000);
    s_str[prefix_len + 2000] = 0;

    // WHEN
    config_t* cfg = load(s_str);

    // THEN
    CHECK_EQ_STR(cfg->clock_tool, "");

    config_destroy(cfg);
  }
}

static void test_includes(void) {
  TEST_CASE("Includes are loaded in place") {
    // GIVEN
    write_file("minibar/themes/mytheme.ini", "[bar]\nheight = 50\ncolor_fg = 111111\n");
    write_file("minibar/extra.ini", "[bar]\nshadow_size = 9\n");
    static const char* TEST_STR =
        "[bar]\n"
        "color_fg = 222222\n"
        "[main]\n"
        "include = mytheme\n"
        "include = extra.ini\n"
        "include = nosuchtheme\n"
        "[bar]\n"
        "height = 60\n";

    // WHEN
    config_t* cfg = load(TEST_STR);

    // THEN
    CHECK_EQ_UINTX(cfg->bar_color_fg, 0x111111ffU);
    CHECK_EQ_INT(cfg->bar_height, 60);
    CHECK_EQ_INT(cfg->bar_shadow_size, 9);

    config_destroy(cfg);
  }

  TEST_CASE("Circular includes end") {
    // GIVEN
    write_file("minibar/loop.ini", "[bar]\nheight = 44\n[main]\ninclude = loop.ini\n");

    // WHEN
    config_t* cfg = load("[main]\ninclude = loop.ini\n");

    // THEN
    CHECK_EQ_INT(cfg->bar_height, 44);

    config_destroy(cfg);
  }
}

static void test_reload(void) {
  TEST_CASE("Reloading starts over from the defaults") {
    // GIVEN
    config_t* cfg = load("[main]\nfont = Mono\n[bar]\nheight = 40\n");
    CHECK_EQ_INT(cfg->bar_height, 40);
    CHECK_EQ_STR(cfg->main_font, "Mono");

    // WHEN
    write_file("minibar/minibar.ini", "[bar]\nshadow_size = 3\n");
    config_reload(cfg);

    // THEN
    CHECK_EQ_INT(cfg->bar_height, 32);
    CHECK_EQ_STR(cfg->main_font, "Noto Sans");
    CHECK_EQ_INT(cfg->bar_shadow_size, 3);

    config_destroy(cfg);
  }
}

TEST_MAIN("configuration") {
  setup();
  test_defaults();
  test_types();
  test_colors();
  test_clamping();
  test_invalid_values();
  test_includes();
  test_reload();
  teardown();
}
