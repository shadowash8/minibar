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

#include <desktop/file_index.h>

#include <dirent.h>
#include <errno.h>
#include <minitest.h>
#include <poll.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include <base/fd_watch.h>
#include <base/job.h>

//-------------------------------------------------------------------------------------------------
// Helpers.
//-------------------------------------------------------------------------------------------------

static char s_tmpdir[64];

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
  snprintf(s_tmpdir, sizeof(s_tmpdir), "%s", "/tmp/file_index_test_XXXXXX");
  if (mkdtemp(s_tmpdir) == NULL) {
    abort();
  }
}

static void teardown(void) {
  remove_tree(s_tmpdir);
}

static void write_file(const char* rel_path, const char* contents) {
  char path[512];
  snprintf(path, sizeof(path), "%s/%s", s_tmpdir, rel_path);
  char* slash = strrchr(path, '/');
  if (slash != NULL) {
    *slash = '\0';
    mkdir_p(path);
    *slash = '/';
  }
  FILE* f = fopen(path, "w");
  if (f == NULL) {
    abort();
  }
  fputs(contents, f);
  fclose(f);
}

static void make_symlink(const char* target, const char* rel_link) {
  char link_path[512];
  snprintf(link_path, sizeof(link_path), "%s/%s", s_tmpdir, rel_link);
  if (symlink(target, link_path) != 0) {
    abort();
  }
}

static int s_callback_calls;

static void on_scan_done(void* user_data) {
  (void)user_data;
  ++s_callback_calls;
}

static bool pump_until_callback(int target_calls) {
  for (int i = 0; i < 100 && s_callback_calls < target_calls; ++i) {
    struct pollfd fds[FD_WATCH_MAX];
    const int count = fd_watch_fill(fds, FD_WATCH_MAX);
    (void)poll(fds, (nfds_t)count, 100);
    fd_watch_dispatch(fds, count);
  }
  return s_callback_calls >= target_calls;
}

//-------------------------------------------------------------------------------------------------
// Unit tests.
//-------------------------------------------------------------------------------------------------

static void test_invalid_and_empty(void) {
  TEST_CASE("Empty directory and invalid arguments") {
    setup();
    file_index_t* fi = file_index_create(s_tmpdir);
    CHECK(fi != NULL);
    CHECK(!file_index_has_snapshot(fi));
    CHECK(!file_index_is_scanning(fi));
    CHECK_EQ_INT(file_index_count(fi), 0);

    file_index_refresh_sync(fi);
    CHECK(file_index_has_snapshot(fi));
    CHECK_EQ_INT(file_index_count(fi), 0);

    int matches[4];
    CHECK_EQ_INT(file_index_count(NULL), 0);
    CHECK(file_index_rel_path(fi, 0) == NULL);
    CHECK(file_index_rel_path(fi, -1) == NULL);
    CHECK(file_index_full_path(fi, 0) == NULL);
    CHECK_EQ_INT(file_index_query(NULL, "a", matches, 4), 0);
    CHECK_EQ_INT(file_index_query(fi, NULL, matches, 4), 0);
    CHECK_EQ_INT(file_index_query(fi, "a", NULL, 4), 0);
    CHECK_EQ_INT(file_index_query(fi, "a", matches, 0), 0);
    CHECK_EQ_INT(file_index_query(fi, "a", matches, 4), 0);

    file_index_destroy(fi);
    teardown();
  }
}

static void test_hidden_symlinks_and_order(void) {
  TEST_CASE("Skips hidden files/folders and directory symlinks; sorts by depth and alpha") {
    setup();
    write_file("Zebra.md", "z\n");
    write_file("notes.txt", "n\n");
    write_file(".hidden_file", "h\n");
    write_file(".git/config", "g\n");
    write_file(".cache/deep/blob.bin", "c\n");
    write_file("Beta/a.txt", "ba\n");
    write_file("alpha/b.txt", "ab\n");
    write_file("alpha/.hidden_nested", "hn\n");
    write_file("alpha/.secret/data.txt", "s\n");
    write_file("alpha/deep/x.txt", "adx\n");

    // Symlink to regular file is included; symlink to directory (cycle) is ignored.
    char target_file[512];
    snprintf(target_file, sizeof(target_file), "%s/notes.txt", s_tmpdir);
    make_symlink(target_file, "link.txt");
    make_symlink(s_tmpdir, "alpha/loop_dir");

    file_index_t* fi = file_index_create(s_tmpdir);
    CHECK(fi != NULL);
    file_index_refresh_sync(fi);

    // Expected: depth 1 (link.txt, notes.txt, Zebra.md), depth 2 (alpha/b.txt, Beta/a.txt),
    // depth 3 (alpha/deep/x.txt).
    CHECK_EQ_INT(file_index_count(fi), 6);
    CHECK_EQ_STR(file_index_rel_path(fi, 0), "link.txt");
    CHECK_EQ_STR(file_index_rel_path(fi, 1), "notes.txt");
    CHECK_EQ_STR(file_index_rel_path(fi, 2), "Zebra.md");
    CHECK_EQ_STR(file_index_rel_path(fi, 3), "alpha/b.txt");
    CHECK_EQ_STR(file_index_rel_path(fi, 4), "Beta/a.txt");
    CHECK_EQ_STR(file_index_rel_path(fi, 5), "alpha/deep/x.txt");

    char* full = file_index_full_path(fi, 3);
    char expected[512];
    snprintf(expected, sizeof(expected), "%s/alpha/b.txt", s_tmpdir);
    CHECK(full != NULL);
    CHECK_EQ_STR(full, expected);
    free(full);

    file_index_destroy(fi);
    teardown();
  }
}

static void test_fuzzy_search(void) {
  TEST_CASE("Fuzzy search ranking, basename priority, and multi-token matching") {
    setup();
    write_file("notes.txt", "1\n");
    write_file("archive/2020/my_notes_old.txt", "2\n");
    write_file("docs/report.pdf", "3\n");
    write_file("repo/other/place.txt", "4\n");
    write_file("docs/budget.xlsx", "5\n");
    write_file("src/launcher/launcher.c", "6\n");
    write_file("local/share/chat_readme.txt", "7\n");

    file_index_t* fi = file_index_create(s_tmpdir);
    CHECK(fi != NULL);
    file_index_refresh_sync(fi);

    int matches[8];

    // Empty / whitespace query returns snapshot order.
    CHECK_EQ_INT(file_index_query(fi, "  ", matches, 3), 3);
    CHECK_EQ_STR(file_index_rel_path(fi, matches[0]), "notes.txt");

    // Exact/prefix basename beats deep/substring match.
    CHECK_EQ_INT(file_index_query(fi, "notes", matches, 8), 2);
    CHECK_EQ_STR(file_index_rel_path(fi, matches[0]), "notes.txt");
    CHECK_EQ_STR(file_index_rel_path(fi, matches[1]), "archive/2020/my_notes_old.txt");

    // Basename match beats directory+filename scatter.
    const int rep_count = file_index_query(fi, "rep", matches, 8);
    CHECK(rep_count >= 2);
    CHECK_EQ_STR(file_index_rel_path(fi, matches[0]), "docs/report.pdf");

    // Fuzzy subsequence inside basename.
    const int lchr_count = file_index_query(fi, "lchr", matches, 8);
    CHECK(lchr_count >= 1);
    CHECK_EQ_STR(file_index_rel_path(fi, matches[0]), "src/launcher/launcher.c");

    // Fuzzy subsequence across path + filename.
    CHECK_EQ_INT(file_index_query(fi, "src/lchr", matches, 8), 1);
    CHECK_EQ_STR(file_index_rel_path(fi, matches[0]), "src/launcher/launcher.c");

    // Multi-token AND query across path + filename.
    CHECK_EQ_INT(file_index_query(fi, "doc rep", matches, 8), 1);
    CHECK_EQ_STR(file_index_rel_path(fi, matches[0]), "docs/report.pdf");

    // No matches.
    CHECK_EQ_INT(file_index_query(fi, "zzzz_nonexistent", matches, 8), 0);

    file_index_destroy(fi);
    teardown();
  }
}

static void test_async_and_singleton(void) {
  TEST_CASE("Asynchronous background scan and singleton lifecycle") {
    setup();
    write_file("hello.txt", "hi\n");
    setenv("HOME", s_tmpdir, 1);

    s_callback_calls = 0;
    file_index_t* a = file_index_acquire();
    file_index_t* b = file_index_acquire();
    CHECK(a != NULL);
    CHECK(a == b);

    file_index_set_callback(a, on_scan_done, NULL);
    file_index_ensure_fresh(a);
    CHECK(pump_until_callback(1));
    CHECK(file_index_has_snapshot(a));
    CHECK(!file_index_is_scanning(a));
    CHECK_EQ_INT(file_index_count(a), 1);
    CHECK_EQ_STR(file_index_rel_path(a, 0), "hello.txt");

    file_index_set_callback(a, NULL, NULL);
    file_index_release(b);
    file_index_release(a);

    job_shutdown();
    teardown();
  }
}

TEST_MAIN("file index") {
  test_invalid_and_empty();
  test_hidden_symlinks_and_order();
  test_fuzzy_search();
  test_async_and_singleton();
}
