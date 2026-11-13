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

#include <errno.h>
#include <fcntl.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include <base/string_utils.h>
#include <system/sys_utils.h>

#define LOG_MODULE "launch_history"
#define LOG_ENABLE_DBG 0
#include <base/log.h>

// The first line of the file is a manifest: the prefix followed by the format version.
#define MANIFEST_PREFIX "minibar-launch-history/"
#define FORMAT_VERSION 1

// Every launch first ages all items by SCORE_DECAY_NUM / SCORE_DECAY_DEN (the half-life is ~22
// launches) and then adds SCORE_INCREMENT to the launched item. An item that is launched every
// time converges to SCORE_INCREMENT * SCORE_DECAY_DEN.
#define SCORE_INCREMENT 100
#define SCORE_DECAY_NUM 31
#define SCORE_DECAY_DEN 32

// Scores read from file are clamped to this value, which keeps the arithmetic far from overflow.
#define MAX_SCORE 1000000

#define DIR_MODE 0700

typedef struct {
  char* id;
  int score;
} history_item_t;

struct launch_history_s {
  // One spare slot, so that a new item can be added before truncating.
  history_item_t items[LAUNCH_HISTORY_MAX_ITEMS + 1];
  int count;
  bool is_newer;  // True if the file was written by a newer version (must not be overwritten).
};

//-------------------------------------------------------------------------------------------------
// Private.
//-------------------------------------------------------------------------------------------------

static void strip_newline(char* line) {
  size_t len = strlen(line);
  while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r')) {
    line[--len] = 0;
  }
}

static int find_item(const launch_history_t* self, const char* id) {
  for (int i = 0; i < self->count; ++i) {
    if (strcmp(self->items[i].id, id) == 0) {
      return i;
    }
  }
  return -1;
}

// Stable insertion sort, best score first. Equal scores keep their relative order.
static void sort_items(launch_history_t* self) {
  for (int i = 1; i < self->count; ++i) {
    const history_item_t item = self->items[i];
    int j = i;
    while (j > 0 && self->items[j - 1].score < item.score) {
      self->items[j] = self->items[j - 1];
      --j;
    }
    self->items[j] = item;
  }
}

// Remove items with a zero score, and the worst items beyond the maximum item count. The items must
// be sorted.
static void prune_items(launch_history_t* self) {
  int new_count = 0;
  for (int i = 0; i < self->count; ++i) {
    if (self->items[i].score > 0 && new_count < LAUNCH_HISTORY_MAX_ITEMS) {
      self->items[new_count++] = self->items[i];
    } else {
      free(self->items[i].id);
    }
  }
  self->count = new_count;
}

// Parse the manifest line. Returns the format version, or 0 if the line is not a valid manifest.
static int parse_manifest(const char* line) {
  const size_t prefix_len = strlen(MANIFEST_PREFIX);
  if (strncmp(line, MANIFEST_PREFIX, prefix_len) != 0) {
    return 0;
  }
  char* end = NULL;
  int32_t version = 0;
  if (!string_to_int32(line + prefix_len, &version, &end) || *end != 0 || version <= 0 ||
      version > 0xffff) {
    return 0;
  }
  return (int)version;
}

// Parse an item line ("<desktop-id>,<score>") and add it to the history. The line is split at the
// last comma, so that the ID may contain commas. Invalid lines and duplicate IDs are ignored.
static void parse_item(launch_history_t* self, char* line) {
  if (self->count >= LAUNCH_HISTORY_MAX_ITEMS) {
    return;
  }

  char* comma = strrchr(line, ',');
  if (comma == NULL || comma == line) {
    return;
  }
  char* end = NULL;
  int64_t score = 0;
  if (!string_to_int64(comma + 1, &score, &end) || *end != 0 || score <= 0) {
    return;
  }
  *comma = 0;
  if (find_item(self, line) >= 0) {
    return;
  }

  char* id = strdup(line);
  if (id == NULL) {
    return;
  }
  self->items[self->count++] = (history_item_t){
      .id = id,
      .score = score > MAX_SCORE ? MAX_SCORE : (int)score,
  };
}

static void read_history(launch_history_t* self, FILE* f) {
  char* line = NULL;
  size_t line_size = 0;

  if (getline(&line, &line_size, f) < 0) {
    free(line);
    return;
  }
  strip_newline(line);
  const int version = parse_manifest(line);
  if (version != FORMAT_VERSION) {
    // An older (or unknown) format is ignored and overwritten, but a newer one is kept intact.
    self->is_newer = version > FORMAT_VERSION;
    LOG_DBG("ignoring launch history with version %d", version);
    free(line);
    return;
  }

  while (getline(&line, &line_size, f) >= 0) {
    strip_newline(line);
    parse_item(self, line);
  }
  free(line);

  sort_items(self);
}

// Create the parent directories of path (like "mkdir -p $(dirname path)").
static bool create_parent_dirs(const char* path) {
  char* dir = strdup(path);
  if (dir == NULL) {
    return false;
  }
  char* last_slash = strrchr(dir, '/');
  if (last_slash == NULL || last_slash == dir) {
    free(dir);
    return true;
  }
  *last_slash = 0;

  bool success = true;
  for (char* c = dir + 1; success; ++c) {
    if (*c == '/' || *c == 0) {
      const char saved = *c;
      *c = 0;
      if (mkdir(dir, DIR_MODE) != 0 && errno != EEXIST) {
        success = false;
      }
      *c = saved;
      if (saved == 0) {
        break;
      }
    }
  }
  free(dir);
  return success;
}

static bool write_items(const launch_history_t* self, FILE* f) {
  if (fprintf(f, "%s%d\n", MANIFEST_PREFIX, FORMAT_VERSION) < 0) {
    return false;
  }
  for (int i = 0; i < self->count; ++i) {
    if (fprintf(f, "%s,%d\n", self->items[i].id, self->items[i].score) < 0) {
      return false;
    }
  }
  return true;
}

// Write the history to a temporary file and atomically replace the history file with it.
static bool write_history(const launch_history_t* self, const char* path) {
  if (!create_parent_dirs(path)) {
    return false;
  }

  // A unique temporary file keeps concurrent minibar sessions apart, even when they run on
  // different machines (or in different PID namespaces) that share the file.
  const size_t tmp_size = strlen(path) + 8;
  char* tmp_path = (char*)malloc(tmp_size);
  if (tmp_path == NULL) {
    return false;
  }
  snprintf(tmp_path, tmp_size, "%s.XXXXXX", path);

  const int fd = mkostemp(tmp_path, O_CLOEXEC);
  if (fd < 0) {
    free(tmp_path);
    return false;
  }
  FILE* f = fdopen(fd, "w");
  if (f == NULL) {
    close(fd);
    unlink(tmp_path);
    free(tmp_path);
    return false;
  }
  const bool written = write_items(self, f);
  const bool closed = fclose(f) == 0;
  const bool success = written && closed && rename(tmp_path, path) == 0;
  if (!success) {
    unlink(tmp_path);
  }
  free(tmp_path);
  return success;
}

//-------------------------------------------------------------------------------------------------
// Public API.
//-------------------------------------------------------------------------------------------------

char* launch_history_default_path(void) {
  const char* state_home = getenv("XDG_STATE_HOME");
  if (state_home != NULL && state_home[0] == '/') {
    return sys_join_path(state_home, "minibar/launch_history");
  }
  const char* home = getenv("HOME");
  if (home != NULL && home[0] != 0) {
    return sys_join_path(home, ".local/state/minibar/launch_history");
  }
  return NULL;
}

launch_history_t* launch_history_load(const char* path) {
  launch_history_t* self = (launch_history_t*)calloc(1, sizeof(*self));
  if (self == NULL) {
    return NULL;
  }

  FILE* f = path != NULL ? fopen(path, "re") : NULL;
  if (f != NULL) {
    read_history(self, f);
    fclose(f);
  }

  return self;
}

void launch_history_destroy(launch_history_t* self) {
  if (self == NULL) {
    return;
  }
  for (int i = 0; i < self->count; ++i) {
    free(self->items[i].id);
  }
  free(self);
}

int launch_history_count(const launch_history_t* self) {
  return self != NULL ? self->count : 0;
}

const char* launch_history_id(const launch_history_t* self, int index) {
  if (self == NULL || index < 0 || index >= self->count) {
    return NULL;
  }
  return self->items[index].id;
}

void launch_history_record(const char* path, const char* id) {
  if (path == NULL || id == NULL || id[0] == 0 || strchr(id, '\n') != NULL) {
    return;
  }

  // Always start from the current file contents, which may have been updated by another session.
  launch_history_t* self = launch_history_load(path);
  if (self == NULL) {
    return;
  }
  if (self->is_newer) {
    launch_history_destroy(self);
    return;
  }

  // Age all items.
  for (int i = 0; i < self->count; ++i) {
    self->items[i].score = (self->items[i].score * SCORE_DECAY_NUM) / SCORE_DECAY_DEN;
  }

  // Bump the launched item (the spare slot guarantees room for a new item).
  int index = find_item(self, id);
  if (index < 0) {
    char* id_copy = strdup(id);
    if (id_copy == NULL) {
      launch_history_destroy(self);
      return;
    }
    index = self->count++;
    self->items[index] = (history_item_t){.id = id_copy, .score = 0};
  }
  self->items[index].score += SCORE_INCREMENT;

  sort_items(self);
  prune_items(self);

  if (!write_history(self, path)) {
    LOG_DBG("unable to write the launch history to %s", path);
  }

  launch_history_destroy(self);
}
