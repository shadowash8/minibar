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
#include <limits.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include <base/job.h>
#include <base/string_utils.h>
#include <base/throttle.h>
#include <base/time_utils.h>
#include <system/sys_utils.h>

#define LOG_MODULE "file_index"
#define LOG_ENABLE_DBG 0
#include <base/log.h>

#define FILE_INDEX_MAX_DEPTH 32
#define FILE_INDEX_MAX_FILES 100000
#define FILE_INDEX_REFRESH_MS 15000

#define FUZZY_MAX_TOKENS 16
#define FUZZY_MAX_TOKEN_LEN 64
#define FUZZY_NEG_INF (-1000000)

#define SCORE_MATCH 16
#define SCORE_BASENAME_CHAR 20
#define SCORE_BOUNDARY_SLASH 24
#define SCORE_BOUNDARY_WORD 18
#define SCORE_BOUNDARY_CAMEL 14
#define SCORE_CONSEC_BASE 16
#define SCORE_CONSEC_STEP 4
#define SCORE_CONSEC_MAX 8
#define SCORE_GAP_PENALTY 4
#define SCORE_LEADING_MAX 12
#define SCORE_BASENAME_MATCH 120
#define SCORE_BASENAME_EXACT 200
#define SCORE_BASENAME_PREFIX 100

typedef struct {
  uint32_t path_off;
  uint16_t name_off;
  uint16_t path_len;
  uint8_t depth;
} file_entry_t;

typedef struct {
  file_entry_t* entries;
  int count;
  int capacity;
  char* strings;
  size_t str_size;
  size_t str_capacity;
} file_snapshot_t;

struct file_index_s {
  int ref_count;
  uint64_t instance_id;
  struct file_index_s* next;
  char* root_dir;
  file_snapshot_t snapshot;
  bool has_snapshot;
  bool scanning;
  throttle_t refresh_throttle;
  file_index_callback_t callback;
  void* callback_data;
};

typedef struct {
  char* rel;
  int depth;
} dir_node_t;

typedef struct {
  file_index_t* owner;
  uint64_t owner_id;
  char* root_dir;
  file_snapshot_t snapshot;
} scan_job_t;

static file_index_t* s_singleton;
static file_index_t* s_live_head;
static uint64_t s_next_instance_id = 1;

//-------------------------------------------------------------------------------------------------
// Live instance tracking (main loop thread only).
//-------------------------------------------------------------------------------------------------

static void register_live_instance(file_index_t* self) {
  self->instance_id = s_next_instance_id++;
  self->next = s_live_head;
  s_live_head = self;
}

static void unregister_live_instance(file_index_t* self) {
  file_index_t** prev = &s_live_head;
  while (*prev != NULL) {
    if (*prev == self) {
      *prev = self->next;
      self->next = NULL;
      return;
    }
    prev = &(*prev)->next;
  }
}

static bool is_live_instance(const file_index_t* self, uint64_t id) {
  for (const file_index_t* cur = s_live_head; cur != NULL; cur = cur->next) {
    if (cur == self && cur->instance_id == id) {
      return true;
    }
  }
  return false;
}

//-------------------------------------------------------------------------------------------------
// Snapshot helpers and directory traversal.
//-------------------------------------------------------------------------------------------------

static void snapshot_destroy(file_snapshot_t* snap) {
  free((void*)snap->entries);
  free(snap->strings);
  *snap = (file_snapshot_t){0};
}

static bool snapshot_append(file_snapshot_t* snap, const char* rel_path, int depth) {
  const size_t len = strlen(rel_path);
  if (len == 0 || len > UINT16_MAX) {
    return false;
  }
  if (snap->str_size > (size_t)UINT32_MAX - len - 1) {
    return false;
  }

  const char* slash = strrchr(rel_path, '/');
  const size_t name_off = (slash != NULL) ? (size_t)((slash - rel_path) + 1) : 0;
  if (name_off > UINT16_MAX) {
    return false;
  }

  if (snap->str_size + len + 1 > snap->str_capacity) {
    size_t new_cap = snap->str_capacity > 0 ? snap->str_capacity * 2 : 4096;
    while (new_cap < snap->str_size + len + 1) {
      if (new_cap > SIZE_MAX / 2) {
        return false;
      }
      new_cap *= 2;
    }
    char* new_strings = (char*)realloc(snap->strings, new_cap);
    if (new_strings == NULL) {
      return false;
    }
    snap->strings = new_strings;
    snap->str_capacity = new_cap;
  }

  if (snap->count >= snap->capacity) {
    const int new_cap = snap->capacity > 0 ? snap->capacity * 2 : 256;
    file_entry_t* new_entries =
        (file_entry_t*)realloc((void*)snap->entries, (size_t)new_cap * sizeof(*new_entries));
    if (new_entries == NULL) {
      return false;
    }
    snap->entries = new_entries;
    snap->capacity = new_cap;
  }

  const uint32_t path_off = (uint32_t)snap->str_size;
  memcpy(snap->strings + path_off, rel_path, len + 1);
  snap->str_size += len + 1;

  snap->entries[snap->count++] = (file_entry_t){
      .path_off = path_off,
      .name_off = (uint16_t)name_off,
      .path_len = (uint16_t)len,
      .depth = (uint8_t)(depth > 255 ? 255 : depth),
  };
  return true;
}

static int compare_snapshot_entries(const char* strings,
                                    const file_entry_t* a,
                                    const file_entry_t* b) {
  if (a->depth != b->depth) {
    return a->depth < b->depth ? -1 : 1;
  }
  const char* pa = strings + a->path_off;
  const char* pb = strings + b->path_off;
  const int cmp = str_compare_ignore_case(pa, pb);
  return cmp != 0 ? cmp : strcmp(pa, pb);
}

static void sift_down(file_snapshot_t* snap, int start, int end) {
  int root = start;
  while ((2 * root) + 1 <= end) {
    int child = (2 * root) + 1;
    if (child + 1 <= end &&
        compare_snapshot_entries(snap->strings, &snap->entries[child], &snap->entries[child + 1]) <
            0) {
      ++child;
    }
    if (compare_snapshot_entries(snap->strings, &snap->entries[root], &snap->entries[child]) < 0) {
      const file_entry_t tmp = snap->entries[root];
      snap->entries[root] = snap->entries[child];
      snap->entries[child] = tmp;
      root = child;
    } else {
      return;
    }
  }
}

// In-place heapsort (thread-safe, no global comparator state, O(N log N) worst case).
static void snapshot_sort(file_snapshot_t* snap) {
  if (snap->count <= 1) {
    return;
  }
  for (int start = (snap->count - 2) / 2; start >= 0; --start) {
    sift_down(snap, start, snap->count - 1);
  }
  for (int end = snap->count - 1; end > 0; --end) {
    const file_entry_t tmp = snap->entries[0];
    snap->entries[0] = snap->entries[end];
    snap->entries[end] = tmp;
    sift_down(snap, 0, end - 1);
  }
}

// NOLINTNEXTLINE(readability-non-const-parameter): Ownership transfers to the queue entry.
static bool enqueue_dir(dir_node_t** queue, int* tail, int* capacity, char* rel_path, int depth) {
  if (*tail >= *capacity) {
    const int new_cap = (*capacity > 0) ? (*capacity * 2) : 64;
    dir_node_t* new_q = (dir_node_t*)realloc((void*)*queue, (size_t)new_cap * sizeof(*new_q));
    if (new_q == NULL) {
      return false;
    }
    *queue = new_q;
    *capacity = new_cap;
  }
  (*queue)[*tail] = (dir_node_t){.rel = rel_path, .depth = depth};
  ++(*tail);
  return true;
}

static void classify_entry(const struct dirent* ent,
                           const char* full_dir,
                           bool* out_is_dir,
                           bool* out_is_reg) {
  *out_is_dir = false;
  *out_is_reg = false;

  if (ent->d_type == DT_DIR) {
    *out_is_dir = true;
    return;
  }
  if (ent->d_type == DT_REG) {
    *out_is_reg = true;
    return;
  }
  if (ent->d_type != DT_LNK && ent->d_type != DT_UNKNOWN) {
    return;
  }

  char* full_path = sys_join_path(full_dir, ent->d_name);
  if (full_path == NULL) {
    return;
  }

  struct stat st;
  if (ent->d_type == DT_LNK) {
    // Follow symlinks to regular files, but never traverse symlinked directories.
    if (stat(full_path, &st) == 0 && S_ISREG(st.st_mode)) {
      *out_is_reg = true;
    }
  } else if (lstat(full_path, &st) == 0) {
    if (S_ISDIR(st.st_mode)) {
      *out_is_dir = true;
    } else if (S_ISLNK(st.st_mode)) {
      if (stat(full_path, &st) == 0 && S_ISREG(st.st_mode)) {
        *out_is_reg = true;
      }
    } else if (S_ISREG(st.st_mode)) {
      *out_is_reg = true;
    }
  }

  free(full_path);
}

static file_snapshot_t scan_directory_tree(const char* root_dir) {
  file_snapshot_t snap = {0};
  if (root_dir == NULL || root_dir[0] == '\0') {
    return snap;
  }

  dir_node_t* queue = NULL;
  int head = 0;
  int tail = 0;
  int queue_cap = 0;

  char* root_rel = strdup("");
  if (root_rel == NULL || !enqueue_dir(&queue, &tail, &queue_cap, root_rel, 0)) {
    free(root_rel);
    return snap;
  }

  while (head < tail && snap.count < FILE_INDEX_MAX_FILES) {
    char* rel = queue[head].rel;
    const int depth = queue[head].depth;
    ++head;

    char* full_dir = (rel[0] == '\0') ? strdup(root_dir) : sys_join_path(root_dir, rel);
    if (full_dir == NULL) {
      free(rel);
      continue;
    }

    DIR* d = opendir(full_dir);
    if (d != NULL) {
      const struct dirent* ent;
      while ((ent = readdir(d)) != NULL && snap.count < FILE_INDEX_MAX_FILES) {
        // Ignore hidden files and hidden directories (including "." and "..").
        if (ent->d_name[0] == '.') {
          continue;
        }

        bool is_dir = false;
        bool is_reg = false;
        classify_entry(ent, full_dir, &is_dir, &is_reg);
        if (!is_dir && !is_reg) {
          continue;
        }

        char* child_rel = (rel[0] == '\0') ? strdup(ent->d_name) : sys_join_path(rel, ent->d_name);
        if (child_rel == NULL) {
          continue;
        }

        if (is_dir) {
          if (depth + 1 >= FILE_INDEX_MAX_DEPTH ||
              !enqueue_dir(&queue, &tail, &queue_cap, child_rel, depth + 1)) {
            free(child_rel);
          }
        } else {
          (void)snapshot_append(&snap, child_rel, depth + 1);
          free(child_rel);
        }
      }
      closedir(d);
    }

    free(full_dir);
    free(rel);
  }

  while (head < tail) {
    free(queue[head++].rel);
  }
  free((void*)queue);

  snapshot_sort(&snap);
  return snap;
}

//-------------------------------------------------------------------------------------------------
// Background job callbacks.
//-------------------------------------------------------------------------------------------------

static void scan_job_work(void* data) {
  scan_job_t* job = (scan_job_t*)data;
  job->snapshot = scan_directory_tree(job->root_dir);
}

static void scan_job_done(void* data, bool cancelled) {
  scan_job_t* job = (scan_job_t*)data;
  if (!cancelled && is_live_instance(job->owner, job->owner_id)) {
    file_index_t* owner = job->owner;
    snapshot_destroy(&owner->snapshot);
    owner->snapshot = job->snapshot;
    job->snapshot = (file_snapshot_t){0};
    owner->has_snapshot = true;
    owner->scanning = false;
    LOG_DBG("indexed %d files in %s", owner->snapshot.count, owner->root_dir);
    if (owner->callback != NULL) {
      owner->callback(owner->callback_data);
    }
  } else {
    snapshot_destroy(&job->snapshot);
  }
  free(job->root_dir);
  free(job);
}

//-------------------------------------------------------------------------------------------------
// Fuzzy matching and scoring.
//-------------------------------------------------------------------------------------------------

static bool has_subsequence(const char* token, size_t token_len, const char* str, size_t str_len) {
  size_t ti = 0;
  for (size_t si = 0; si < str_len && ti < token_len; ++si) {
    if (to_lower(str[si]) == to_lower(token[ti])) {
      ++ti;
    }
  }
  if (ti == token_len) {
    return true;
  }
  return false;
}

static bool is_word_sep(char c) {
  switch (c) {
    case '_':
    case '-':
    case '.':
    case ' ':
    case '(':
    case ')':
      return true;
    default:
      return false;
  }
}

static int char_boundary_bonus(const char* path, size_t j, size_t name_off) {
  if (j == 0 || j == name_off || path[j - 1] == '/') {
    return SCORE_BOUNDARY_SLASH;
  }
  if (is_word_sep(path[j - 1])) {
    return SCORE_BOUNDARY_WORD;
  }
  if (path[j - 1] >= 'a' && path[j - 1] <= 'z' && path[j] >= 'A' && path[j] <= 'Z') {
    return SCORE_BOUNDARY_CAMEL;
  }
  return 0;
}

static int score_dp(const char* token,
                    size_t token_len,
                    const char* str,
                    size_t str_len,
                    size_t name_off) {
  if (token_len > FUZZY_MAX_TOKEN_LEN) {
    return 1;
  }

  int best_any[FUZZY_MAX_TOKEN_LEN];
  int end_score[FUZZY_MAX_TOKEN_LEN];
  int end_consec[FUZZY_MAX_TOKEN_LEN];
  for (size_t i = 0; i < token_len; ++i) {
    best_any[i] = FUZZY_NEG_INF;
    end_score[i] = FUZZY_NEG_INF;
    end_consec[i] = 0;
  }

  for (size_t j = 0; j < str_len; ++j) {
    const char pc = to_lower(str[j]);
    const int base_bonus = SCORE_MATCH + char_boundary_bonus(str, j, name_off) +
                           (j >= name_off ? SCORE_BASENAME_CHAR : 0);

    for (size_t i = token_len; i > 0; --i) {
      const size_t idx = i - 1;
      if (pc != to_lower(token[idx])) {
        end_score[idx] = FUZZY_NEG_INF;
        end_consec[idx] = 0;
        continue;
      }

      int best_score = FUZZY_NEG_INF;
      int best_consec = 0;

      if (idx == 0) {
        const int lead_penalty = j < SCORE_LEADING_MAX ? (int)j : SCORE_LEADING_MAX;
        best_score = base_bonus - lead_penalty;
        best_consec = 1;
      } else {
        if (end_score[idx - 1] != FUZZY_NEG_INF) {
          const int c_len = end_consec[idx - 1] + 1;
          const int c_capped = c_len < SCORE_CONSEC_MAX ? c_len : SCORE_CONSEC_MAX;
          const int ext_score =
              end_score[idx - 1] + base_bonus + SCORE_CONSEC_BASE + (c_capped * SCORE_CONSEC_STEP);
          best_score = ext_score;
          best_consec = c_len;
        }
        if (best_any[idx - 1] != FUZZY_NEG_INF) {
          const int gap_score = best_any[idx - 1] + base_bonus - SCORE_GAP_PENALTY;
          if (gap_score > best_score) {
            best_score = gap_score;
            best_consec = 1;
          }
        }
      }

      end_score[idx] = best_score;
      end_consec[idx] = best_consec;
      if (best_score > best_any[idx]) {
        best_any[idx] = best_score;
      }
    }
  }

  return best_any[token_len - 1];
}

static int score_token(const char* token,
                       size_t token_len,
                       const char* path,
                       size_t path_len,
                       size_t name_off) {
  const char* basename = path + name_off;
  const size_t name_len = path_len - name_off;

  int total = 0;
  bool matched = false;

  if (has_subsequence(token, token_len, basename, name_len)) {
    matched = true;
    total = score_dp(token, token_len, basename, name_len, 0) + SCORE_BASENAME_MATCH;
    if (name_len == token_len && str_equal_ignore_case(basename, token)) {
      total += SCORE_BASENAME_EXACT;
    } else if (name_len > token_len && str_starts_with_ignore_case(basename, token)) {
      total += SCORE_BASENAME_PREFIX;
    }
  } else if (name_off > 0 && has_subsequence(token, token_len, path, path_len)) {
    matched = true;
    total = score_dp(token, token_len, path, path_len, name_off);
  }

  if (!matched) {
    return 0;
  }
  return total > 0 ? total : 1;
}

static int score_entry(const file_entry_t* entry,
                       const char* path,
                       const char* const tokens[],
                       const size_t token_lens[],
                       int token_count) {
  int total = 0;
  for (int i = 0; i < token_count; ++i) {
    const int s = score_token(tokens[i], token_lens[i], path, entry->path_len, entry->name_off);
    if (s == 0) {
      return 0;
    }
    total += s;
  }
  const int specificity = entry->path_len < 256 ? (int)(256U - entry->path_len) : 0;
  return total + specificity;
}

//-------------------------------------------------------------------------------------------------
// Initialization helpers.
//-------------------------------------------------------------------------------------------------

static char* copy_clean_root(const char* root_dir) {
  const char* src = (root_dir != NULL && root_dir[0] != '\0') ? root_dir : getenv("HOME");
  if (src == NULL || src[0] == '\0') {
    return NULL;
  }
  char* copy = strdup(src);
  if (copy == NULL) {
    return NULL;
  }
  size_t len = strlen(copy);
  while (len > 1 && copy[len - 1] == '/') {
    copy[--len] = '\0';
  }
  return copy;
}

//-------------------------------------------------------------------------------------------------
// Public API.
//-------------------------------------------------------------------------------------------------

file_index_t* file_index_create(const char* root_dir) {
  file_index_t* self = (file_index_t*)calloc(1, sizeof(*self));
  if (self == NULL) {
    return NULL;
  }
  self->ref_count = 1;
  self->root_dir = copy_clean_root(root_dir);
  throttle_init(&self->refresh_throttle, FILE_INDEX_REFRESH_MS);
  register_live_instance(self);
  return self;
}

void file_index_destroy(file_index_t* self) {
  if (self == NULL) {
    return;
  }
  unregister_live_instance(self);
  snapshot_destroy(&self->snapshot);
  free(self->root_dir);
  free(self);
}

file_index_t* file_index_acquire(void) {
  if (s_singleton == NULL) {
    s_singleton = file_index_create(NULL);
    return s_singleton;
  }
  ++s_singleton->ref_count;
  return s_singleton;
}

void file_index_release(file_index_t* self) {
  if (self == NULL) {
    return;
  }
  if (self != s_singleton) {
    file_index_destroy(self);
    return;
  }
  --s_singleton->ref_count;
  if (s_singleton->ref_count <= 0) {
    file_index_t* inst = s_singleton;
    s_singleton = NULL;
    file_index_destroy(inst);
  }
}

void file_index_set_callback(file_index_t* self, file_index_callback_t cb, void* user_data) {
  if (self == NULL) {
    return;
  }
  self->callback = cb;
  self->callback_data = user_data;
}

void file_index_ensure_fresh(file_index_t* self) {
  if (self == NULL || self->scanning) {
    return;
  }
  if (!self->has_snapshot || throttle_ready(&self->refresh_throttle, time_now_ms())) {
    file_index_refresh(self);
  }
}

void file_index_refresh(file_index_t* self) {
  if (self == NULL || self->scanning || self->root_dir == NULL) {
    return;
  }
  scan_job_t* job = (scan_job_t*)calloc(1, sizeof(*job));
  if (job == NULL) {
    return;
  }
  job->owner = self;
  job->owner_id = self->instance_id;
  job->root_dir = strdup(self->root_dir);
  if (job->root_dir == NULL) {
    free(job);
    return;
  }
  self->scanning = job_submit(scan_job_work, scan_job_done, job);
  if (!self->scanning) {
    free(job->root_dir);
    free(job);
    return;
  }
  throttle_restart(&self->refresh_throttle, time_now_ms());
}

void file_index_refresh_sync(file_index_t* self) {
  if (self == NULL || self->root_dir == NULL) {
    return;
  }
  file_snapshot_t next = scan_directory_tree(self->root_dir);
  snapshot_destroy(&self->snapshot);
  self->snapshot = next;
  self->has_snapshot = true;
  throttle_restart(&self->refresh_throttle, time_now_ms());
}

bool file_index_is_scanning(const file_index_t* self) {
  if (self == NULL) {
    return false;
  }
  return self->scanning;
}

bool file_index_has_snapshot(const file_index_t* self) {
  if (self == NULL) {
    return false;
  }
  return self->has_snapshot;
}

int file_index_count(const file_index_t* self) {
  return self != NULL ? self->snapshot.count : 0;
}

const char* file_index_rel_path(const file_index_t* self, int index) {
  if (self == NULL || index < 0 || index >= self->snapshot.count) {
    return NULL;
  }
  return self->snapshot.strings + self->snapshot.entries[index].path_off;
}

char* file_index_full_path(const file_index_t* self, int index) {
  const char* rel = file_index_rel_path(self, index);
  if (rel == NULL || self->root_dir == NULL) {
    return NULL;
  }
  return sys_join_path(self->root_dir, rel);
}

int file_index_query(const file_index_t* self, const char* query, int* matches, int max_matches) {
  if (self == NULL || query == NULL || matches == NULL || max_matches <= 0 ||
      self->snapshot.count <= 0) {
    return 0;
  }

  char* query_copy = strdup(query);
  if (query_copy == NULL) {
    return 0;
  }
  const char* tokens[FUZZY_MAX_TOKENS];
  size_t token_lens[FUZZY_MAX_TOKENS];
  int token_count = 0;
  char* save_ptr = NULL;
  for (char* tok = strtok_r(query_copy, " \t\n\r", &save_ptr);
       tok != NULL && token_count < FUZZY_MAX_TOKENS;
       tok = strtok_r(NULL, " \t\n\r", &save_ptr)) {
    tokens[token_count] = tok;
    token_lens[token_count] = strlen(tok);
    ++token_count;
  }

  if (token_count == 0) {
    free(query_copy);
    const int n = self->snapshot.count < max_matches ? self->snapshot.count : max_matches;
    for (int i = 0; i < n; ++i) {
      matches[i] = i;
    }
    return n;
  }

  const int score_cap = self->snapshot.count < max_matches ? self->snapshot.count : max_matches;
  int* scores = (int*)malloc((size_t)score_cap * sizeof(*scores));
  if (scores == NULL) {
    free(query_copy);
    return 0;
  }

  int count = 0;
  for (int i = 0; i < self->snapshot.count; ++i) {
    const file_entry_t* entry = &self->snapshot.entries[i];
    const char* path = self->snapshot.strings + entry->path_off;
    const int score = score_entry(entry, path, tokens, token_lens, token_count);
    if (score == 0) {
      continue;
    }
    if (count == score_cap && score <= scores[count - 1]) {
      continue;
    }

    int pos = count;
    while (pos > 0 && score > scores[pos - 1]) {
      --pos;
    }
    if (count < score_cap) {
      ++count;
    }
    for (int j = count - 1; j > pos; --j) {
      matches[j] = matches[j - 1];
      scores[j] = scores[j - 1];
    }
    matches[pos] = i;
    scores[pos] = score;
  }

  free(scores);
  free(query_copy);
  return count;
}
