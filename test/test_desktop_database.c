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

#include <desktop/desktop_database.h>
#include <desktop/desktop_entry.h>

#include <dirent.h>
#include <errno.h>
#include <minitest.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

//-------------------------------------------------------------------------------------------------
// Helpers.
//-------------------------------------------------------------------------------------------------

static char s_tmpdir[64];
static char s_data_home[128];
static char s_data_dir[128];

static void remove_tree(const char* path) {
  struct stat st;
  if (lstat(path, &st) != 0) {
    return;
  }
  if (!S_ISDIR(st.st_mode)) {
    unlink(path);
    return;
  }

  DIR* d = opendir(path);
  if (d != NULL) {
    const struct dirent* ent;
    while ((ent = readdir(d)) != NULL) {
      if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0) {
        continue;
      }
      char child[512];
      snprintf(child, sizeof(child), "%s/%s", path, ent->d_name);
      remove_tree(child);
    }
    closedir(d);
  }
  rmdir(path);
}

static void mkdir_p(const char* path) {
  char tmp[512];
  snprintf(tmp, sizeof(tmp), "%s", path);
  for (char* c = tmp + 1; *c != '\0'; ++c) {
    if (*c == '/') {
      *c = '\0';
      if (mkdir(tmp, 0700) != 0 && errno != EEXIST) {
        abort();
      }
      *c = '/';
    }
  }
  if (mkdir(tmp, 0700) != 0 && errno != EEXIST) {
    abort();
  }
}

static void setup(void) {
  snprintf(s_tmpdir, sizeof(s_tmpdir), "%s", "/tmp/desktop_db_test_XXXXXX");
  if (mkdtemp(s_tmpdir) == NULL) {
    abort();
  }
  snprintf(s_data_home, sizeof(s_data_home), "%s/home", s_tmpdir);
  snprintf(s_data_dir, sizeof(s_data_dir), "%s/sys", s_tmpdir);

  char app_home[256];
  char app_sys[256];
  snprintf(app_home, sizeof(app_home), "%s/applications", s_data_home);
  snprintf(app_sys, sizeof(app_sys), "%s/applications", s_data_dir);
  mkdir_p(app_home);
  mkdir_p(app_sys);

  setenv("XDG_DATA_HOME", s_data_home, 1);
  setenv("XDG_DATA_DIRS", s_data_dir, 1);
}

static void teardown(void) {
  remove_tree(s_tmpdir);
}

static void write_desktop(const char* data_root, const char* filename, const char* contents) {
  char path[512];
  snprintf(path, sizeof(path), "%s/applications/%s", data_root, filename);
  FILE* f = fopen(path, "w");
  if (f == NULL) {
    abort();
  }
  fputs(contents, f);
  fclose(f);
}

//-------------------------------------------------------------------------------------------------
// Unit tests.
//-------------------------------------------------------------------------------------------------

static void test_empty_and_invalid(void) {
  TEST_CASE("Empty database and invalid arguments") {
    setup();
    desktop_database_t* db = desktop_database_create();
    CHECK(db != NULL);
    desktop_database_refresh(db);

    desktop_entry_t* apps[4];
    CHECK_EQ_INT(desktop_database_app_count(NULL), 0);
    CHECK_EQ_INT(desktop_database_app_count(db), 0);
    CHECK_EQ_INT(desktop_database_list_apps(NULL, apps, 4), 0);
    CHECK_EQ_INT(desktop_database_list_apps(db, NULL, 4), 0);
    CHECK_EQ_INT(desktop_database_list_apps(db, apps, 0), 0);
    CHECK_EQ_INT(desktop_database_list_apps(db, apps, 4), 0);

    desktop_database_destroy(db);
    teardown();
  }
}

static void test_list_apps_alphabetical(void) {
  TEST_CASE("Alphabetical order and filtering") {
    setup();
    write_desktop(
        s_data_dir, "zeta.desktop", "[Desktop Entry]\nType=Application\nName=Zed\nExec=zed\n");
    write_desktop(s_data_dir,
                  "alpha.desktop",
                  "[Desktop Entry]\nType=Application\nName=abiword\nExec=abiword\n");
    write_desktop(s_data_dir,
                  "beta.desktop",
                  "[Desktop Entry]\nType=Application\nName=Alacritty\nExec=alacritty\n");
    write_desktop(
        s_data_dir, "gamma.desktop", "[Desktop Entry]\nType=Application\nName=btop\nExec=btop\n");
    write_desktop(s_data_dir,
                  "noname.desktop",
                  "[Desktop Entry]\nType=Application\nExec=/usr/bin/cat-tool %u\n");
    write_desktop(s_data_dir,
                  "hidden.desktop",
                  "[Desktop Entry]\nType=Application\nName=AAHidden\nExec=h\nHidden=true\n");
    write_desktop(s_data_dir,
                  "nodisp.desktop",
                  "[Desktop Entry]\nType=Application\nName=AANoDisp\nExec=nd\nNoDisplay=true\n");
    write_desktop(
        s_data_dir, "link.desktop", "[Desktop Entry]\nType=Link\nName=AALink\nExec=lnk\n");
    write_desktop(
        s_data_dir, "noexec.desktop", "[Desktop Entry]\nType=Application\nName=AANoExec\n");

    desktop_database_t* db = desktop_database_create();
    CHECK(db != NULL);
    desktop_database_refresh(db);

    CHECK_EQ_INT(desktop_database_app_count(db), 5);

    desktop_entry_t* apps[8];
    CHECK_EQ_INT(desktop_database_list_apps(db, apps, 8), 5);

    char buf[64];
    CHECK_EQ_STR(desktop_entry_display_name(apps[0], buf, sizeof(buf)), "abiword");
    CHECK_EQ_STR(desktop_entry_display_name(apps[1], buf, sizeof(buf)), "Alacritty");
    CHECK_EQ_STR(desktop_entry_display_name(apps[2], buf, sizeof(buf)), "btop");
    CHECK_EQ_STR(desktop_entry_display_name(apps[3], buf, sizeof(buf)), "cat-tool");
    CHECK_EQ_STR(desktop_entry_display_name(apps[4], buf, sizeof(buf)), "Zed");

    // Passing a smaller max_apps still returns the alphabetically first entries.
    desktop_entry_t* subset[3];
    CHECK_EQ_INT(desktop_database_list_apps(db, subset, 3), 3);
    CHECK_EQ_STR(desktop_entry_display_name(subset[0], buf, sizeof(buf)), "abiword");
    CHECK_EQ_STR(desktop_entry_display_name(subset[1], buf, sizeof(buf)), "Alacritty");
    CHECK_EQ_STR(desktop_entry_display_name(subset[2], buf, sizeof(buf)), "btop");

    desktop_database_destroy(db);
    teardown();
  }
}

static void test_tiebreakers_and_precedence(void) {
  TEST_CASE("Case, ID tiebreakers, and query precedence") {
    setup();
    write_desktop(
        s_data_dir, "b_lower.desktop", "[Desktop Entry]\nType=Application\nName=foo\nExec=f1\n");
    write_desktop(
        s_data_dir, "a_upper.desktop", "[Desktop Entry]\nType=Application\nName=Foo\nExec=f2\n");
    write_desktop(
        s_data_dir, "d_dup.desktop", "[Desktop Entry]\nType=Application\nName=Same\nExec=s1\n");
    write_desktop(
        s_data_dir, "c_dup.desktop", "[Desktop Entry]\nType=Application\nName=Same\nExec=s2\n");
    write_desktop(
        s_data_home, "over.desktop", "[Desktop Entry]\nType=Application\nName=User App\nExec=u\n");
    write_desktop(
        s_data_dir, "over.desktop", "[Desktop Entry]\nType=Application\nName=System App\nExec=s\n");

    desktop_database_t* db = desktop_database_create();
    CHECK(db != NULL);
    desktop_database_refresh(db);

    CHECK_EQ_INT(desktop_database_app_count(db), 5);

    desktop_entry_t* apps[8];
    CHECK_EQ_INT(desktop_database_list_apps(db, apps, 8), 5);
    CHECK_EQ_STR(apps[0]->id, "a_upper.desktop");
    CHECK_EQ_STR(apps[1]->id, "b_lower.desktop");
    CHECK_EQ_STR(apps[2]->id, "c_dup.desktop");
    CHECK_EQ_STR(apps[3]->id, "d_dup.desktop");
    CHECK_EQ_STR(apps[4]->id, "over.desktop");
    CHECK_EQ_STR(apps[4]->name, "User App");

    // Querying still finds the user override and preserves query behavior.
    desktop_entry_t* matches[4];
    CHECK_EQ_INT(desktop_database_query_apps(db, "App", matches, 4), 1);
    CHECK_EQ_STR(matches[0]->name, "User App");

    desktop_database_destroy(db);
    teardown();
  }
}

TEST_MAIN("desktop database") {
  test_empty_and_invalid();
  test_list_apps_alphabetical();
  test_tiebreakers_and_precedence();
}
