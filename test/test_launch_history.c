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

#include <desktop/launch_history.h>

#include <minitest.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

//-------------------------------------------------------------------------------------------------
// Helpers.
//-------------------------------------------------------------------------------------------------

static char s_tmpdir[64];
static char s_path[128];

static void setup(void) {
  snprintf(s_tmpdir, sizeof(s_tmpdir), "%s", "/tmp/launch_history_test_XXXXXX");
  if (mkdtemp(s_tmpdir) == NULL) {
    abort();
  }
  snprintf(s_path, sizeof(s_path), "%s/sub/launch_history", s_tmpdir);
}

static void teardown(void) {
  char cmd[160];
  snprintf(cmd, sizeof(cmd), "rm -rf '%s'", s_tmpdir);
  if (system(cmd) != 0) {
    abort();
  }
}

static void write_file(const char* path, const char* contents) {
  char dir[128];
  snprintf(dir, sizeof(dir), "%s/sub", s_tmpdir);
  mkdir(dir, 0700);
  FILE* f = fopen(path, "w");
  if (f == NULL) {
    abort();
  }
  fputs(contents, f);
  fclose(f);
}

static char* read_file(const char* path) {
  static char buf[4096];
  buf[0] = 0;
  FILE* f = fopen(path, "r");
  if (f == NULL) {
    return NULL;
  }
  const size_t n = fread(buf, 1, sizeof(buf) - 1, f);
  buf[n] = 0;
  fclose(f);
  return buf;
}

//-------------------------------------------------------------------------------------------------
// Unit tests.
//-------------------------------------------------------------------------------------------------

static void test_missing_file(void) {
  TEST_CASE("Missing file") {
    setup();
    launch_history_t* h = launch_history_load(s_path);
    CHECK(h != NULL);
    CHECK_EQ_INT(launch_history_count(h), 0);
    CHECK(launch_history_id(h, 0) == NULL);
    launch_history_destroy(h);
    teardown();
  }
}

static void test_round_trip(void) {
  TEST_CASE("Record and load") {
    setup();
    launch_history_record(s_path, "a.desktop");
    launch_history_record(s_path, "b.desktop");
    launch_history_record(s_path, "b.desktop");

    CHECK_EQ_STR(read_file(s_path),
                 "minibar-launch-history/1\n"
                 "b.desktop,196\n"
                 "a.desktop,93\n");

    launch_history_t* h = launch_history_load(s_path);
    CHECK_EQ_INT(launch_history_count(h), 2);
    CHECK_EQ_STR(launch_history_id(h, 0), "b.desktop");
    CHECK_EQ_STR(launch_history_id(h, 1), "a.desktop");
    launch_history_destroy(h);
    teardown();
  }
}

static void test_bubbling(void) {
  TEST_CASE("A new favorite overtakes a stale one") {
    setup();
    for (int i = 0; i < 30; ++i) {
      launch_history_record(s_path, "old.desktop");
    }
    int launches = 0;
    launch_history_t* h = NULL;
    do {
      launch_history_destroy(h);
      launch_history_record(s_path, "new.desktop");
      ++launches;
      h = launch_history_load(s_path);
    } while (strcmp(launch_history_id(h, 0), "new.desktop") != 0 && launches < 100);
    CHECK(launches > 1);
    CHECK(launches < 30);
    CHECK_EQ_INT(launch_history_count(h), 2);
    launch_history_destroy(h);
    teardown();
  }
}

static void test_pruning(void) {
  TEST_CASE("Zero scores are pruned") {
    setup();
    write_file(s_path,
               "minibar-launch-history/1\n"
               "stale.desktop,1\n"
               "kept.desktop,2\n");
    launch_history_record(s_path, "a.desktop");
    CHECK_EQ_STR(read_file(s_path),
                 "minibar-launch-history/1\n"
                 "a.desktop,100\n"
                 "kept.desktop,1\n");
    teardown();
  }

  TEST_CASE("The number of items is capped") {
    setup();
    char contents[4096];
    int len = snprintf(contents, sizeof(contents), "minibar-launch-history/1\n");
    for (int i = 0; i < LAUNCH_HISTORY_MAX_ITEMS + 10; ++i) {
      len += snprintf(
          contents + len, sizeof(contents) - (size_t)len, "app%d.desktop,%d\n", i, 2000 - i);
    }
    write_file(s_path, contents);

    launch_history_t* h = launch_history_load(s_path);
    CHECK_EQ_INT(launch_history_count(h), LAUNCH_HISTORY_MAX_ITEMS);
    launch_history_destroy(h);

    // A new item with a lower score than all the others does not fit.
    launch_history_record(s_path, "new.desktop");
    h = launch_history_load(s_path);
    CHECK_EQ_INT(launch_history_count(h), LAUNCH_HISTORY_MAX_ITEMS);
    CHECK_EQ_STR(launch_history_id(h, 0), "app0.desktop");
    for (int i = 0; i < launch_history_count(h); ++i) {
      CHECK(strcmp(launch_history_id(h, i), "new.desktop") != 0);
    }
    launch_history_destroy(h);
    teardown();
  }
}

static void test_parsing(void) {
  TEST_CASE("Parsing of item lines") {
    setup();
    write_file(s_path,
               "minibar-launch-history/1\r\n"
               "low.desktop,5\n"
               "with,comma.desktop,50\r\n"
               "no-score.desktop\n"
               ",7\n"
               "bad-score.desktop,12x\n"
               "zero.desktop,0\n"
               "low.desktop,500\n"
               "\n");
    launch_history_t* h = launch_history_load(s_path);
    CHECK_EQ_INT(launch_history_count(h), 2);
    CHECK_EQ_STR(launch_history_id(h, 0), "with,comma.desktop");
    CHECK_EQ_STR(launch_history_id(h, 1), "low.desktop");
    launch_history_destroy(h);
    teardown();
  }
}

static void test_versions(void) {
  TEST_CASE("Older or garbled files are replaced") {
    setup();
    write_file(s_path, "minibar-launch-history/0\nold.desktop,100\n");
    launch_history_t* h = launch_history_load(s_path);
    CHECK_EQ_INT(launch_history_count(h), 0);
    launch_history_destroy(h);
    launch_history_record(s_path, "a.desktop");
    CHECK_EQ_STR(read_file(s_path), "minibar-launch-history/1\na.desktop,100\n");

    write_file(s_path, "garbage\nold.desktop,100\n");
    launch_history_record(s_path, "a.desktop");
    CHECK_EQ_STR(read_file(s_path), "minibar-launch-history/1\na.desktop,100\n");
    teardown();
  }

  TEST_CASE("Newer files are left untouched") {
    setup();
    static const char* NEWER = "minibar-launch-history/2\nnew.desktop;100;whatever\n";
    write_file(s_path, NEWER);
    launch_history_t* h = launch_history_load(s_path);
    CHECK_EQ_INT(launch_history_count(h), 0);
    launch_history_destroy(h);
    launch_history_record(s_path, "a.desktop");
    CHECK_EQ_STR(read_file(s_path), NEWER);
    teardown();
  }
}

static void test_write_failure(void) {
  TEST_CASE("Write failures are silent") {
    setup();
    // A regular file in place of a directory makes the write fail (even when running as root).
    char file_path[160];
    snprintf(file_path, sizeof(file_path), "%s/file", s_tmpdir);
    FILE* f = fopen(file_path, "w");
    CHECK(f != NULL);
    fclose(f);
    char path[200];
    snprintf(path, sizeof(path), "%s/sub/launch_history", file_path);
    launch_history_record(path, "a.desktop");
    launch_history_t* h = launch_history_load(path);
    CHECK_EQ_INT(launch_history_count(h), 0);
    launch_history_destroy(h);

    launch_history_record(NULL, "a.desktop");
    launch_history_record(s_path, NULL);
    launch_history_record(s_path, "bad\nid");
    CHECK(read_file(s_path) == NULL);
    teardown();
  }
}

static void test_concurrent_writers(void) {
  TEST_CASE("Concurrent writers never leave a partial file") {
    setup();
    launch_history_record(s_path, "first.desktop");

    enum { NUM_WRITERS = 4, NUM_RECORDS = 50 };
    pid_t pids[NUM_WRITERS];
    for (int w = 0; w < NUM_WRITERS; ++w) {
      pids[w] = fork();
      if (pids[w] == 0) {
        char id[32];
        for (int i = 0; i < NUM_RECORDS; ++i) {
          snprintf(id, sizeof(id), "w%d-%d.desktop", w, i % 8);
          launch_history_record(s_path, id);
        }
        _exit(0);
      }
    }

    bool always_valid = true;
    for (int i = 0; i < 200; ++i) {
      launch_history_t* h = launch_history_load(s_path);
      if (launch_history_count(h) == 0) {
        always_valid = false;
      }
      launch_history_destroy(h);
    }
    for (int w = 0; w < NUM_WRITERS; ++w) {
      waitpid(pids[w], NULL, 0);
    }
    CHECK(always_valid);

    launch_history_t* h = launch_history_load(s_path);
    CHECK(launch_history_count(h) > 0);
    launch_history_destroy(h);
    teardown();
  }
}

TEST_MAIN("launch history") {
  test_missing_file();
  test_round_trip();
  test_bubbling();
  test_pruning();
  test_parsing();
  test_versions();
  test_write_failure();
  test_concurrent_writers();
}
