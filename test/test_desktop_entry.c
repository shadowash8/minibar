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

#include <desktop/desktop_entry.h>

#include <minitest.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

//-------------------------------------------------------------------------------------------------
// Helpers.
//-------------------------------------------------------------------------------------------------

static const char* command_name(const char* exec) {
  static char buffer[64];
  char* exec_copy = exec != NULL ? strdup(exec) : NULL;
  const desktop_entry_t entry = {.exec = exec_copy};
  const bool found = desktop_entry_command_name(&entry, buffer, sizeof(buffer));
  free(exec_copy);
  if (!found && buffer[0] != 0) {
    return "(non-empty buffer on failure)";
  }
  return found ? buffer : NULL;
}

static desktop_entry_t* load_from_string(const char* contents) {
  char path[] = "/tmp/desktop_entry_test_XXXXXX";
  const int fd = mkstemp(path);
  if (fd < 0) {
    abort();
  }
  FILE* f = fdopen(fd, "w");
  if (f == NULL) {
    abort();
  }
  fputs(contents, f);
  fclose(f);
  desktop_entry_t* entry = load_desktop_file(path);
  unlink(path);
  return entry;
}

//-------------------------------------------------------------------------------------------------
// Unit tests.
//-------------------------------------------------------------------------------------------------

static void test_command_name(void) {
  TEST_CASE("Plain commands") {
    CHECK_EQ_STR(command_name("ptyxis"), "ptyxis");
    CHECK_EQ_STR(command_name("firefox %u"), "firefox");
    CHECK_EQ_STR(command_name("/usr/lib/firefox/firefox-bin %u"), "firefox-bin");
    CHECK_EQ_STR(command_name("  /snap/bin/chromium\t%U"), "chromium");
    CHECK_EQ_STR(command_name("\"/opt/My App/my-app\" --flag"), "my-app");
  }

  TEST_CASE("Commands run with env") {
    CHECK_EQ_STR(command_name("env WINEPREFIX=\"/home/u/my wine\" wine start /ProgIDOpen x %f"),
                 "wine");
    CHECK_EQ_STR(command_name("/usr/bin/env -i BAR=1 some-app --x=y"), "some-app");
    CHECK(command_name("env FOO=1") == NULL);
  }

  TEST_CASE("Flatpak commands") {
    CHECK_EQ_STR(command_name("/usr/bin/flatpak run --branch=stable --arch=x86_64 "
                              "--command=firefox --file-forwarding org.mozilla.firefox @@u %u @@"),
                 "firefox");
    CHECK_EQ_STR(command_name("flatpak run --command=/app/bin/tool org.example.Tool"), "tool");
    CHECK(command_name("flatpak run org.example.Tool") == NULL);
  }

  TEST_CASE("No command") {
    CHECK(command_name(NULL) == NULL);
    CHECK(command_name("") == NULL);
    CHECK(command_name("  \t") == NULL);
    CHECK(!desktop_entry_command_name(NULL, NULL, 0));
  }

  TEST_CASE("Long names are truncated") {
    char buffer[5];
    const desktop_entry_t entry = {.exec = (char*)"/usr/bin/gnome-terminal"};
    CHECK(desktop_entry_command_name(&entry, buffer, sizeof(buffer)));
    CHECK_EQ_STR(buffer, "gnom");
  }
}

static void test_source(void) {
  TEST_CASE("Packaging source") {
    desktop_entry_t* native = load_from_string("[Desktop Entry]\nName=A\nExec=a\n");
    CHECK(native != NULL);
    CHECK_EQ_INT(native->source, DESKTOP_ENTRY_SOURCE_NATIVE);
    desktop_entry_destroy(native);

    desktop_entry_t* flatpak =
        load_from_string("[Desktop Entry]\nName=A\nExec=a\nX-Flatpak=org.example.A\n");
    CHECK(flatpak != NULL);
    CHECK_EQ_INT(flatpak->source, DESKTOP_ENTRY_SOURCE_FLATPAK);
    desktop_entry_destroy(flatpak);

    desktop_entry_t* snap =
        load_from_string("[Desktop Entry]\nX-SnapInstanceName=a\nName=A\nExec=a\n");
    CHECK(snap != NULL);
    CHECK_EQ_INT(snap->source, DESKTOP_ENTRY_SOURCE_SNAP);
    desktop_entry_destroy(snap);

    // Keys in other groups are ignored.
    desktop_entry_t* other =
        load_from_string("[Desktop Entry]\nName=A\nExec=a\n[Desktop Action x]\nX-Flatpak=b\n");
    CHECK(other != NULL);
    CHECK_EQ_INT(other->source, DESKTOP_ENTRY_SOURCE_NATIVE);
    desktop_entry_destroy(other);
  }
}

static void test_display_name(void) {
  TEST_CASE("Display name") {
    char buf[64];
    const desktop_entry_t named = {.name = (char*)"Firefox", .exec = (char*)"firefox"};
    CHECK_EQ_STR(desktop_entry_display_name(&named, buf, sizeof(buf)), "Firefox");

    const desktop_entry_t fallback = {.name = (char*)"", .exec = (char*)"/usr/bin/my-tool %u"};
    CHECK_EQ_STR(desktop_entry_display_name(&fallback, buf, sizeof(buf)), "my-tool");

    const desktop_entry_t missing = {.name = NULL, .exec = NULL};
    CHECK_EQ_STR(desktop_entry_display_name(&missing, buf, sizeof(buf)), "?");
    CHECK_EQ_STR(desktop_entry_display_name(NULL, buf, sizeof(buf)), "?");
  }
}

TEST_MAIN("desktop entry") {
  test_command_name();
  test_source();
  test_display_name();
}
