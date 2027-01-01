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

#include <dirent.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include <base/hash_map.h>
#include <base/string_utils.h>
#include <desktop/desktop_entry.h>
#include <system/sys_utils.h>

#define DESKTOP_SUFFIX ".desktop"
// Directory traversal is capped so that a pathological (or, on filesystems without d_type, a
// self-referencing) directory tree cannot recurse without bound.
#define MAX_DIRECTORY_DEPTH 64

// Scoring for desktop_database_query(): every token that matches an entry contributes a score of
// "field tier + match quality + specificity". Tiers are spaced 1000 apart while quality +
// specificity never exceeds 999, so the tier of the best matching field always decides how good
// the match is, and the minimum score of a real match is QUERY_TIER_COMMENT + 300 > 0, which
// makes zero an unambiguous "no match" sentinel.
#define QUERY_MAX_TOKENS 32
#define QUERY_TIER_NAME 4000
#define QUERY_TIER_GENERIC_NAME 3000
#define QUERY_TIER_KEYWORDS 2000
#define QUERY_TIER_COMMENT 1000
#define QUERY_QUALITY_EXACT 900
#define QUERY_QUALITY_PREFIX 700
#define QUERY_QUALITY_WORD_START 500
#define QUERY_QUALITY_SUBSTRING 300
#define QUERY_NO_MATCH 0

//-------------------------------------------------------------------------------------------------
// Private.
//-------------------------------------------------------------------------------------------------

struct desktop_database_s {
  desktop_entry_t** entries;
  hash_map_t* ids;
  int capacity;
  int size;
};

static void desktop_database_clear(desktop_database_t* self) {
  for (int i = 0; i < self->size; ++i) {
    desktop_entry_destroy(self->entries[i]);
    self->entries[i] = NULL;
  }
  self->size = 0;
  hash_map_clear(self->ids);
}

static bool desktop_database_append(desktop_database_t* self, desktop_entry_t* entry) {
  // Dynamically expand the desktop entry array if necessary.
  if (self->size >= self->capacity) {
    const int DEFAULT_CAPACITY = 128;
    const int new_capacity = (self->capacity > 0) ? (self->capacity * 2) : DEFAULT_CAPACITY;
    desktop_entry_t** new_entries = (desktop_entry_t**)realloc(
        (void*)self->entries, ((size_t)new_capacity) * sizeof(desktop_entry_t*));
    if (new_entries == NULL) {
      return false;
    }
    self->entries = new_entries;
    self->capacity = new_capacity;
  }

  // Append the new entry.
  self->entries[self->size] = entry;
  ++self->size;
  return true;
}

// Remove the most recently appended entry and transfer ownership of it back to the caller. Returns
// NULL if the database is empty. The caller must destroy the returned entry with
// desktop_entry_destroy().
static desktop_entry_t* desktop_database_pop_last(desktop_database_t* self) {
  if (self->size == 0) {
    return NULL;
  }

  --self->size;
  desktop_entry_t* entry = self->entries[self->size];
  self->entries[self->size] = NULL;
  return entry;
}

// Files and directories whose names start with a dot are not considered.
static bool is_hidden(const char* name) {
  return name[0] == '.';
}

static bool has_desktop_suffix(const char* name) {
  size_t name_len = strlen(name);
  size_t suffix_len = strlen(DESKTOP_SUFFIX);
  return name_len > suffix_len && strcmp(name + name_len - suffix_len, DESKTOP_SUFFIX) == 0;
}

// Desktop Entry spec, section 2.1 (Desktop File ID): the ID of a desktop file is its path
// relative to the applications directory it is installed in, with '/' turned into '-'. For
// example, root "/usr/share/applications" and path "/usr/share/applications/foo/bar.desktop"
// gives the ID "foo-bar.desktop".
// Returns a malloc()'d string, or NULL if the path is not below |root| or on allocation failure.
static char* desktop_id_from_path(const char* root, const char* path) {
  size_t root_len = strlen(root);
  // strncmp first: it cannot read past the end of |path|, and it only succeeds when |path| has at
  // least root_len characters, which makes the path[root_len] read below safe.
  if (strncmp(path, root, root_len) != 0 || path[root_len] != '/') {
    return NULL;
  }

  char* id = strdup(path + root_len + 1);
  if (id == NULL) {
    return NULL;
  }
  for (char* c = id; *c != '\0'; ++c) {
    if (*c == '/') {
      *c = '-';
    }
  }
  return id;
}

// Recursively load all .desktop files below dir into the database.
//
// Files whose desktop file ID was already seen are skipped: per the Desktop Entry spec,
// section 2.1, when several files share an ID the first loadable file in the $XDG_DATA_HOME /
// $XDG_DATA_DIRS precedence order is the one that is used, and |self->ids| is filled in exactly
// that order. A file that cannot be loaded is treated as if it did not exist: it neither enters
// the database nor shadows a lower-precedence file with the same ID. A loadable Hidden entry
// still claims its ID (display filtering is applied separately). All values stored in
// |self->ids| are non-NULL, which makes hash_map_get() usable as a presence test.
static void collect_desktop_files_in(desktop_database_t* self,
                                     const char* root,
                                     const char* dir,
                                     int depth) {
  DIR* d = opendir(dir);
  if (d == NULL) {
    return;
  }

  const struct dirent* entry;
  while ((entry = readdir(d)) != NULL) {
    if (is_hidden(entry->d_name)) {
      continue;
    }

    char* path = sys_join_path(dir, entry->d_name);
    if (path == NULL) {
      continue;
    }

    // Decide what the entry is before looking at its name: a directory called "foo.desktop" is a
    // directory, not a desktop file. Symlinks are never followed (they do not count as
    // directories even when they point at one), which keeps the traversal finite on filesystems
    // that do not report d_type as well.
    bool is_dir = false;
    if (entry->d_type == DT_DIR) {
      is_dir = true;
    } else if (entry->d_type == DT_UNKNOWN) {
      struct stat st;
      is_dir = lstat(path, &st) == 0 && S_ISDIR(st.st_mode);
    }

    if (is_dir) {
      // Subdirectories are allowed: foo/bar.desktop has the ID foo-bar.
      if (depth < MAX_DIRECTORY_DEPTH) {
        collect_desktop_files_in(self, root, path, depth + 1);
      }
    } else if (has_desktop_suffix(entry->d_name)) {
      char* id = desktop_id_from_path(root, path);
      if (id == NULL) {
        free(path);
        continue;
      }

      // Check if the ID has already been seen. Values in |self->ids| are always non-NULL, so a
      // non-NULL result reliably means that a higher-precedence file claimed this ID.
      if (hash_map_get(self->ids, id) != NULL) {
        // Skip this entry as we've already recorded it.
        free(id);
        free(path);
        continue;
      }

      // Load the desktop entry. A file we cannot load is treated as if it did not exist, so it
      // must not shadow lower-precedence files with the same ID.
      desktop_entry_t* desktop_entry = load_desktop_file(path);
      if (desktop_entry == NULL) {
        free(id);
        free(path);
        continue;
      }

      // Let the entry know its own ID (e.g. for keeping a launch history).
      desktop_entry->id = strdup(id);
      if (desktop_entry->id == NULL) {
        desktop_entry_destroy(desktop_entry);
        free(id);
        free(path);
        continue;
      }

      if (!desktop_database_append(self, desktop_entry)) {
        desktop_entry_destroy(desktop_entry);
        free(id);
        free(path);
        continue;
      }

      // Record the desktop file in our IDs map. The entry is already in the array, so a failed
      // registration has to be rolled back; the array and the ID map must never disagree.
      hash_map_insert_result_t insert_result = hash_map_insert(self->ids, id, desktop_entry);
      if (insert_result != HASH_MAP_INSERTED) {
        free(id);  // Ownership of the ID only transfers on HASH_MAP_INSERTED.
        desktop_entry_destroy(desktop_database_pop_last(self));
        free(path);
        continue;
      }
    }

    free(path);
  }

  closedir(d);
}

// XDG base directory spec: $XDG_DATA_HOME, defaulting to $HOME/.local/share.
static void collect_user_applications(desktop_database_t* self) {
  const char* data_home = getenv("XDG_DATA_HOME");
  if (data_home != NULL && data_home[0] != '\0') {
    char* dir = sys_join_path(data_home, "applications");
    if (dir != NULL) {
      collect_desktop_files_in(self, dir, dir, 0);
      free(dir);
    }
    return;
  }

  const char* home = getenv("HOME");
  if (home == NULL || home[0] == '\0') {
    return;
  }
  char* dir = sys_join_path(home, ".local/share/applications");
  if (dir != NULL) {
    collect_desktop_files_in(self, dir, dir, 0);
    free(dir);
  }
}

// XDG base directory spec: colon-separated $XDG_DATA_DIRS search path.
static void collect_system_applications(desktop_database_t* self) {
  const char* data_dirs = getenv("XDG_DATA_DIRS");
  if (data_dirs == NULL || data_dirs[0] == '\0') {
    data_dirs = "/usr/local/share:/usr/share";
  }

  char* copy = strdup(data_dirs);
  if (copy == NULL) {
    return;
  }

  char* save_ptr = NULL;
  for (char* dir = strtok_r(copy, ":", &save_ptr); dir != NULL;
       dir = strtok_r(NULL, ":", &save_ptr)) {
    if (dir[0] == '\0') {
      continue;
    }
    char* path = sys_join_path(dir, "applications");
    if (path != NULL) {
      collect_desktop_files_in(self, path, path, 0);
      free(path);
    }
  }

  free(copy);
}

// Case-insensitive (ASCII) search for |token| within the first |field_len| bytes of |field|.
// Returns the offset of the first occurrence, or -1 if the token does not occur.
static int find_token(const char* token, size_t token_len, const char* field, size_t field_len) {
  if (token_len == 0 || token_len > field_len) {
    return -1;
  }
  for (size_t i = 0; i + token_len <= field_len; ++i) {
    size_t j = 0;
    while (j < token_len && to_lower(field[i + j]) == to_lower(token[j])) {
      ++j;
    }
    if (j == token_len) {
      return (int)i;
    }
  }
  return -1;
}

// A match that starts right after one of these characters is a "word start".
static bool is_word_boundary(char c) {
  return c == ' ' || c == '\t' || c == '-' || c == '_' || c == '.' || c == '/' || c == '(' ||
         c == ')' || c == '[' || c == ']' || c == ',' || c == ':' || c == ';';
}

static bool is_lower_letter(char c) {
  return c >= 'a' && c <= 'z';
}

static bool is_upper_letter(char c) {
  return c >= 'A' && c <= 'Z';
}

static int match_quality(int position, size_t token_len, const char* field, size_t field_len) {
  if (position == 0) {
    return (token_len == field_len) ? QUERY_QUALITY_EXACT : QUERY_QUALITY_PREFIX;
  }
  // Word boundary, or the start of a CamelCase word ("PhotoEditor" matches "Editor" well).
  if (is_word_boundary(field[position - 1]) ||
      (is_lower_letter(field[position - 1]) && is_upper_letter(field[position]))) {
    return QUERY_QUALITY_WORD_START;
  }
  return QUERY_QUALITY_SUBSTRING;
}

// Scores one token against one field, or zero if the token does not match the field. |field| only
// has to be valid for |field_len| bytes, so ';' segments of Keywords can be scored directly.
static int score_field(const char* token,
                       size_t token_len,
                       const char* field,
                       size_t field_len,
                       int tier) {
  if (field == NULL || field_len == 0) {
    return QUERY_NO_MATCH;
  }
  int position = find_token(token, token_len, field, field_len);
  if (position < 0) {
    return QUERY_NO_MATCH;
  }
  // Specificity (0..99): at equal tier and quality the shorter field is the better answer.
  int specificity = (field_len < 100) ? (int)(99 - field_len) : 0;
  return tier + match_quality(position, token_len, field, field_len) + specificity;
}

// Scores one token against every searchable field of an entry; zero if it matches none of them.
static int score_token(const char* token, size_t token_len, const desktop_entry_t* entry) {
  int best = score_field(token,
                         token_len,
                         entry->name,
                         entry->name != NULL ? strlen(entry->name) : 0,
                         QUERY_TIER_NAME);
  if (best > QUERY_NO_MATCH) {
    return best;  // A name match outscored anything the other fields could produce.
  }
  best = score_field(token,
                     token_len,
                     entry->generic_name,
                     entry->generic_name != NULL ? strlen(entry->generic_name) : 0,
                     QUERY_TIER_GENERIC_NAME);
  if (best >= QUERY_TIER_GENERIC_NAME) {
    return best;  // Out of reach of the keyword and comment tiers.
  }
  if (entry->keywords != NULL) {
    const char* segment = entry->keywords;
    while (*segment != '\0') {
      const char* end = strchr(segment, ';');
      size_t segment_len = (end != NULL) ? (size_t)(end - segment) : strlen(segment);
      int score = score_field(token, token_len, segment, segment_len, QUERY_TIER_KEYWORDS);
      if (score > best) {
        best = score;
      }
      if (end == NULL) {
        break;
      }
      segment = end + 1;
    }
  }
  int comment_score = score_field(token,
                                  token_len,
                                  entry->comment,
                                  entry->comment != NULL ? strlen(entry->comment) : 0,
                                  QUERY_TIER_COMMENT);
  return (comment_score > best) ? comment_score : best;
}

// Sums the best per-token scores of an entry. AND semantics: one token without a match means the
// whole entry does not match (QUERY_NO_MATCH), no matter how good the other tokens are.
static int score_entry(const desktop_entry_t* entry,
                       const char* tokens[],
                       const size_t token_lens[],
                       int token_count) {
  int total = 0;
  for (int i = 0; i < token_count; ++i) {
    int score = score_token(tokens[i], token_lens[i], entry);
    if (score == QUERY_NO_MATCH) {
      return QUERY_NO_MATCH;
    }
    total += score;
  }
  return total;
}

static int desktop_database_query(const desktop_database_t* self,
                                  const char* query,
                                  desktop_entry_t** matches,
                                  int max_matches,
                                  bool (*filter_fun)(const desktop_entry_t* entry)) {
  // Split the query into whitespace-separated tokens. They point into this copy, which lives for
  // the duration of the query; tokens beyond QUERY_MAX_TOKENS are ignored.
  char* query_copy = strdup(query);
  if (query_copy == NULL) {
    return 0;
  }
  const char* tokens[QUERY_MAX_TOKENS];
  size_t token_lens[QUERY_MAX_TOKENS];
  int token_count = 0;
  char* save_ptr = NULL;
  for (char* token = strtok_r(query_copy, " \t\n\r", &save_ptr);
       token != NULL && token_count < QUERY_MAX_TOKENS;
       token = strtok_r(NULL, " \t\n\r", &save_ptr)) {
    tokens[token_count] = token;
    token_lens[token_count] = strlen(token);
    ++token_count;
  }
  if (token_count == 0) {
    // An empty or whitespace-only query never matches anything.
    free(query_copy);
    return 0;
  }

  // Never allocate scores for more results than the database can produce: a caller that passes a
  // huge max_matches must not turn into a huge (failing) allocation.
  const int score_count = (self->size < max_matches) ? self->size : max_matches;
  if (score_count == 0) {
    free(query_copy);
    return 0;
  }
  int* scores = (int*)malloc((size_t)score_count * sizeof(int));
  if (scores == NULL) {
    free(query_copy);
    return 0;
  }

  // Single pass over the database: keep the best |max_matches| scores with an insertion into the
  // (already sorted) result array. Entries are only displaced on a strictly greater score, so
  // equally good matches keep the database's precedence order.
  int count = 0;
  for (int i = 0; i < self->size; ++i) {
    if (!filter_fun(self->entries[i])) {
      continue;
    }
    const int score = score_entry(self->entries[i], tokens, token_lens, token_count);
    if (score == QUERY_NO_MATCH) {
      continue;
    }
    if (count == max_matches && score <= scores[count - 1]) {
      continue;  // Worse than everything already in the result.
    }

    int position = count;
    while (position > 0 && score > scores[position - 1]) {
      --position;
    }
    if (count < max_matches) {
      ++count;
    }
    for (int j = count - 1; j > position; --j) {
      matches[j] = matches[j - 1];
      scores[j] = scores[j - 1];
    }
    matches[position] = self->entries[i];
    scores[position] = score;
  }

  free(scores);
  free(query_copy);
  return count;
}

static int compare_strings_ignore_case(const char* a, const char* b) {
  while (*a != '\0' && *b != '\0') {
    const unsigned char ca = (unsigned char)to_lower(*a);
    const unsigned char cb = (unsigned char)to_lower(*b);
    if (ca != cb) {
      return (ca < cb) ? -1 : 1;
    }
    ++a;
    ++b;
  }
  if (*a != *b) {
    return (*a == '\0') ? -1 : 1;
  }
  return 0;
}

static int compare_apps_alpha(const void* a, const void* b) {
  const desktop_entry_t* entry_a = *(const desktop_entry_t* const*)a;
  const desktop_entry_t* entry_b = *(const desktop_entry_t* const*)b;

  char buf_a[256];
  char buf_b[256];
  const char* name_a = desktop_entry_display_name(entry_a, buf_a, sizeof(buf_a));
  const char* name_b = desktop_entry_display_name(entry_b, buf_b, sizeof(buf_b));

  const int cmp = compare_strings_ignore_case(name_a, name_b);
  if (cmp != 0) {
    return cmp;
  }

  const int exact = strcmp(name_a, name_b);
  if (exact != 0) {
    return exact;
  }

  if (entry_a->id != NULL && entry_b->id != NULL) {
    return strcmp(entry_a->id, entry_b->id);
  }
  if (entry_a->id != entry_b->id) {
    return entry_a->id == NULL ? -1 : 1;
  }
  return 0;
}

//-------------------------------------------------------------------------------------------------
// Public API.
//-------------------------------------------------------------------------------------------------

desktop_database_t* desktop_database_create(void) {
  desktop_database_t* self = (desktop_database_t*)malloc(sizeof(desktop_database_t));
  if (self == NULL) {
    return NULL;
  }

  *self = (desktop_database_t){
      .entries = NULL,
      .ids = hash_map_create(),
      .capacity = 0,
      .size = 0,
  };
  if (self->ids == NULL) {
    free(self);
    return NULL;
  }

  return self;
}

void desktop_database_destroy(desktop_database_t* self) {
  if (self == NULL) {
    return;
  }
  desktop_database_clear(self);
  hash_map_destroy(self->ids);
  free((void*)self->entries);
  free(self);
}

void desktop_database_refresh(desktop_database_t* self) {
  if (self == NULL) {
    return;
  }

  // Discard any previously loaded entries and re-read everything from scratch.
  desktop_database_clear(self);

  // User applications take precedence over system applications, so collect them first to preserve
  // the ordering of the resulting array. The desktop file ID set is filled in the same precedence
  // order, which makes the first file seen with an ID the one that is used (Desktop Entry spec,
  // section 2.1).
  collect_user_applications(self);
  collect_system_applications(self);
}

desktop_entry_t* desktop_database_find(const desktop_database_t* self, const char* entry_id) {
  if (self == NULL || entry_id == NULL) {
    return NULL;
  }

  desktop_entry_t* entry = (desktop_entry_t*)hash_map_get(self->ids, entry_id);
  return desktop_entry_is_application(entry) ? entry : NULL;
}

int desktop_database_query_apps(const desktop_database_t* self,
                                const char* query,
                                desktop_entry_t** matches,
                                int max_matches) {
  if (self == NULL || query == NULL || matches == NULL || max_matches <= 0) {
    return 0;
  }

  return desktop_database_query(self, query, matches, max_matches, desktop_entry_is_application);
}

int desktop_database_app_count(const desktop_database_t* self) {
  if (self == NULL) {
    return 0;
  }

  int count = 0;
  for (int i = 0; i < self->size; ++i) {
    if (desktop_entry_is_application(self->entries[i])) {
      ++count;
    }
  }
  return count;
}

int desktop_database_list_apps(const desktop_database_t* self,
                               desktop_entry_t** apps,
                               int max_apps) {
  if (self == NULL || apps == NULL || max_apps <= 0) {
    return 0;
  }

  const int total = desktop_database_app_count(self);
  if (total == 0) {
    return 0;
  }

  desktop_entry_t** buf = apps;
  if (max_apps < total) {
    buf = (desktop_entry_t**)malloc((size_t)total * sizeof(*buf));
    if (buf == NULL) {
      return 0;
    }
  }

  int count = 0;
  for (int i = 0; i < self->size; ++i) {
    if (desktop_entry_is_application(self->entries[i])) {
      buf[count++] = self->entries[i];
    }
  }

  // NOLINTNEXTLINE(bugprone-sizeof-expression): The array holds pointers, which are sorted.
  qsort((void*)buf, (size_t)count, sizeof(buf[0]), compare_apps_alpha);

  if (buf != apps) {
    memcpy((void*)apps, (const void*)buf, (size_t)max_apps * sizeof(*apps));
    free((void*)buf);
    return max_apps;
  }

  return count;
}
