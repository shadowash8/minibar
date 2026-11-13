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

#include "font_loader.h"

#include <dirent.h>
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_MULTIPLE_MASTERS_H
#include FT_TRUETYPE_TABLES_H

#include <base/string_utils.h>

#define LOG_MODULE "text"
#define LOG_ENABLE_DBG 0
#include <base/log.h>

//-------------------------------------------------------------------------------------------------
// Font specification.
//
// A font specification is a list of font items, separated by '|'. Each item is a source (a family
// name, a font file path or a generic alias) followed by optional ':' separated attributes, for
// example "DejaVu Sans:bold:italic:120% | sans".
//-------------------------------------------------------------------------------------------------

#define FONT_WEIGHT_REGULAR 400
#define FONT_WEIGHT_MEDIUM 500
#define FONT_WEIGHT_SEMIBOLD 600

typedef struct {
  char* source;  // Family name, font file path or generic alias.
  int weight;    // Desired weight (100-900, 400 is regular).
  bool italic;   // Desired italic/oblique style.
  int scale;     // Scale in percent, applied to the nominal font size.
} font_spec_item_t;

typedef struct {
  font_spec_item_t* items;
  int count;
  int capacity;
} font_spec_t;

static int font_weight_from_name(const char* name) {
  static const struct {
    const char* name;
    int weight;
  } WEIGHTS[] = {
      {"thin", 100},
      {"extralight", 200},
      {"ultralight", 200},
      {"light", 300},
      {"regular", 400},
      {"normal", 400},
      {"medium", 500},
      {"semibold", 600},
      {"demibold", 600},
      {"bold", 700},
      {"extrabold", 800},
      {"ultrabold", 800},
      {"black", 900},
      {"heavy", 900},
  };

  for (size_t i = 0; i < sizeof(WEIGHTS) / sizeof(WEIGHTS[0]); ++i) {
    if (str_equal_ignore_case(name, WEIGHTS[i].name)) {
      return WEIGHTS[i].weight;
    }
  }
  return -1;
}

// Parse an "NNN%" scale. Returns false if the string is not a scale.
static bool font_scale_from_string(const char* str, int* scale) {
  int32_t value;
  char* p;
  if (!string_to_int32(str, &value, &p)) {
    return false;
  }
  if (*p != '%' || p[1] != 0) {
    return false;
  }

  *scale = (int)value;
  return true;
}

static font_spec_item_t* font_spec_add_item(font_spec_t* spec) {
  if (spec->count >= spec->capacity) {
    const int new_capacity = spec->capacity > 0 ? spec->capacity * 2 : 4;
    font_spec_item_t* new_items =
        (font_spec_item_t*)realloc(spec->items, (size_t)new_capacity * sizeof(font_spec_item_t));
    if (new_items == NULL) {
      return NULL;
    }
    spec->items = new_items;
    spec->capacity = new_capacity;
  }

  font_spec_item_t* item = &spec->items[spec->count];
  *item = (font_spec_item_t){
      .source = NULL,
      .weight = FONT_WEIGHT_REGULAR,
      .italic = false,
      .scale = 100,
  };
  ++spec->count;
  return item;
}

static void font_spec_remove_last_item(font_spec_t* spec) {
  if (spec->count > 0) {
    --spec->count;
  }
}

static void font_spec_free(font_spec_t* spec) {
  for (int i = 0; i < spec->count; ++i) {
    free(spec->items[i].source);
  }
  free(spec->items);
  *spec = (font_spec_t){.items = NULL, .count = 0, .capacity = 0};
}

// Parse a font specification into a list of items. An empty or NULL specification is equivalent to
// "sans".
static void font_spec_parse(const char* str, font_spec_t* spec) {
  *spec = (font_spec_t){.items = NULL, .count = 0, .capacity = 0};

  char* copy = strdup(str != NULL ? str : "");
  if (copy == NULL) {
    return;
  }

  char* cursor = copy;
  for (char* item_str = str_next_list_item(&cursor, '|'); item_str != NULL;
       item_str = str_next_list_item(&cursor, '|')) {
    // Empty items are ignored.
    if (item_str[0] == 0) {
      continue;
    }

    char* attr_cursor = item_str;
    char* source = str_next_list_item(&attr_cursor, ':');
    if (source[0] == 0) {
      LOG_WARN("ignoring font item without a family or path");
      continue;
    }

    font_spec_item_t* item = font_spec_add_item(spec);
    if (item == NULL) {
      break;
    }
    item->source = strdup(source);
    if (item->source == NULL) {
      font_spec_remove_last_item(spec);
      break;
    }

    for (char* attr = str_next_list_item(&attr_cursor, ':'); attr != NULL;
         attr = str_next_list_item(&attr_cursor, ':')) {
      if (attr[0] == 0) {
        continue;
      }

      const int weight = font_weight_from_name(attr);
      if (weight > 0) {
        item->weight = weight;
      } else if (str_equal_ignore_case(attr, "italic") || str_equal_ignore_case(attr, "oblique")) {
        item->italic = true;
      } else if (!font_scale_from_string(attr, &item->scale)) {
        LOG_WARN("ignoring unknown font attribute: \"%s\"", attr);
      }
    }
  }

  free(copy);

  // An empty specification behaves like "sans".
  if (spec->count == 0) {
    font_spec_item_t* item = font_spec_add_item(spec);
    if (item != NULL) {
      item->source = strdup("sans");
    }
  }
}

//-------------------------------------------------------------------------------------------------
// Font cache.
// Remembers the font file that a font specification was resolved to, so that the file system is
// only traversed once per specification.
//-------------------------------------------------------------------------------------------------

typedef struct {
  char* spec;      // The font specification string (the cache key), NULL for an unused entry.
  char* path;      // The resolved font file.
  int face_index;  // The resolved face within the font file.
  int weight;      // Weight requested by the selected item.
  bool italic;     // Italic style requested by the selected item.
  int scale;       // Scale requested by the selected item.
} font_cache_entry_t;

#define FONT_CACHE_SIZE 4

static font_cache_entry_t s_font_cache[FONT_CACHE_SIZE];

static void font_cache_entry_clear(font_cache_entry_t* e) {
  free(e->spec);
  e->spec = NULL;
  free(e->path);
  e->path = NULL;
}

static font_cache_entry_t* font_cache_lookup(const char* spec) {
  for (int i = 0; i < FONT_CACHE_SIZE; ++i) {
    font_cache_entry_t* e = &s_font_cache[i];
    if ((e->spec != NULL) && (strcmp(e->spec, spec) == 0)) {
      return e;
    }
  }
  return NULL;
}

static void font_cache_add(const font_cache_entry_t* entry) {
  font_cache_entry_t e = *entry;
  e.spec = strdup(entry->spec);
  e.path = strdup(entry->path);
  if (e.spec == NULL || e.path == NULL) {
    font_cache_entry_clear(&e);
    return;
  }

  // The new entry is added first, and the oldest (last) entry is dropped.
  font_cache_entry_clear(&s_font_cache[FONT_CACHE_SIZE - 1]);
  for (int i = FONT_CACHE_SIZE - 1; i > 0; --i) {
    s_font_cache[i] = s_font_cache[i - 1];
  }
  s_font_cache[0] = e;
}

static void font_cache_clear(void) {
  for (int i = 0; i < FONT_CACHE_SIZE; ++i) {
    font_cache_entry_clear(&s_font_cache[i]);
  }
}

//-------------------------------------------------------------------------------------------------
// Font discovery logic.
//-------------------------------------------------------------------------------------------------

static const char* const FONT_DIRS[] = {
    "/usr/share/fonts",
    "/usr/local/share/fonts",
    NULL,
};

static const char* const SANS_FONTS[] = {
    "Noto Sans",
    "DejaVu Sans",
    "Liberation Sans",
    "Ubuntu Sans",
    "FreeSans",
    "Droid Sans",
    NULL,
};

static const char* const SERIF_FONTS[] = {
    "Noto Serif",
    "DejaVu Serif",
    "Liberation Serif",
    "FreeSerif",
    NULL,
};

static const char* const MONO_FONTS[] = {
    "Noto Sans Mono",
    "Noto Mono",
    "DejaVu Sans Mono",
    "Liberation Mono",
    "Ubuntu Mono",
    "FreeMono",
    NULL,
};

// Expand a generic alias to its concrete family list, or return NULL if the name is not an alias.
static const char* const* font_alias_families(const char* name) {
  if (str_equal_ignore_case(name, "sans") || str_equal_ignore_case(name, "sans-serif")) {
    return SANS_FONTS;
  }
  if (str_equal_ignore_case(name, "serif")) {
    return SERIF_FONTS;
  }
  if (str_equal_ignore_case(name, "monospace") || str_equal_ignore_case(name, "mono")) {
    return MONO_FONTS;
  }
  return NULL;
}

// A font that may satisfy a font specification. The candidates of a specification are kept in
// priority order, and all family candidates are matched in a single file system traversal.
typedef struct {
  const char* source;  // Family name or font file path (not owned).
  bool is_path;        // The source is a font file path.
  bool last_resort;    // Not part of the specification: one of the default fonts.
  int weight;          // Desired weight.
  bool italic;         // Desired italic/oblique style.
  int scale;           // Scale in percent.
  char* path;          // Best matching font file so far (family candidates only).
  int score;           // Score of the best match (lower is better).
  int face_index;      // Face index of the best match.
} font_candidate_t;

typedef struct {
  font_candidate_t* items;
  int count;
  int capacity;
  int first_family;  // Index of the highest priority family candidate.
  bool done;         // The traversal can stop: the best possible match has been found.
} font_candidates_t;

typedef struct {
  int weight;
  bool italic;
} face_style_t;

static bool has_font_ext(const char* path) {
  const char* dot = strrchr(path, '.');
  if (dot == NULL) {
    return false;
  }
  const char* ext = dot + 1;
  return strcasecmp(ext, "ttf") == 0 || strcasecmp(ext, "otf") == 0 || strcasecmp(ext, "ttc") == 0;
}

// A face with an italic mismatch is worse than a face with any weight mismatch.
#define ITALIC_MISMATCH_PENALTY 100000

static face_style_t get_face_style(FT_Face face) {
  int weight = FONT_WEIGHT_REGULAR;
  bool italic = (face->style_flags & FT_STYLE_FLAG_ITALIC) != 0;

  TT_OS2* os2 = (TT_OS2*)FT_Get_Sfnt_Table(face, FT_SFNT_OS2);
  if (os2 != NULL) {
    if (os2->usWeightClass >= 100 && os2->usWeightClass <= 900) {
      weight = (int)os2->usWeightClass;
    }
    // fsSelection bit 0 is the ITALIC bit.
    if ((os2->fsSelection & 0x01) != 0) {
      italic = true;
    }
  } else if ((face->style_flags & FT_STYLE_FLAG_BOLD) != 0) {
    weight = 700;
  }

  return (face_style_t){.weight = weight, .italic = italic};
}

// The weight axis of a variable font.
typedef struct {
  FT_UInt index;     // Index of the axis.
  FT_UInt num_axes;  // Total number of axes of the face.
  int min;           // Minimum weight.
  int max;           // Maximum weight.
} weight_axis_t;

// Get the weight axis of a face. Returns false if the face is not a variable font with a weight
// axis.
static bool get_weight_axis(FT_Face face, weight_axis_t* axis) {
  if (!FT_HAS_MULTIPLE_MASTERS(face)) {
    return false;
  }
  FT_MM_Var* mm_var = NULL;
  if (FT_Get_MM_Var(face, &mm_var) != 0) {
    return false;
  }

  bool found = false;
  for (FT_UInt i = 0; i < mm_var->num_axis && !found; ++i) {
    const FT_Var_Axis* var_axis = &mm_var->axis[i];
    if (var_axis->tag == FT_MAKE_TAG('w', 'g', 'h', 't')) {
      // The axis coordinates are 16.16 fixed point numbers.
      *axis = (weight_axis_t){
          .index = i,
          .num_axes = mm_var->num_axis,
          .min = (int)(var_axis->minimum >> 16),
          .max = (int)(var_axis->maximum >> 16),
      };
      found = true;
    }
  }

  FT_Done_MM_Var(face->glyph->library, mm_var);
  return found;
}

static int clamp_weight_to_axis(const weight_axis_t* axis, int weight) {
  if (weight < axis->min) {
    return axis->min;
  }
  if (weight > axis->max) {
    return axis->max;
  }
  return weight;
}

// Get the weight that a face provides for a requested weight: a variable font provides any weight
// in the range of its weight axis, other fonts have a fixed weight.
static int face_weight_for_request(FT_Face face, int weight) {
  weight_axis_t axis;
  if (get_weight_axis(face, &axis)) {
    return clamp_weight_to_axis(&axis, weight);
  }
  return get_face_style(face).weight;
}

// Set the weight axis of a variable font to the weight that it provides for the requested weight.
// Other axes keep their current (default) coordinates. Fonts without a weight axis are left as is.
static void apply_face_weight(FT_Face face, int weight) {
  weight_axis_t axis;
  if (!get_weight_axis(face, &axis)) {
    return;
  }

  FT_Fixed* coords = (FT_Fixed*)calloc(axis.num_axes, sizeof(FT_Fixed));
  if (coords == NULL) {
    return;
  }
  bool ok = FT_Get_Var_Design_Coordinates(face, axis.num_axes, coords) == 0;
  if (ok) {
    coords[axis.index] = (FT_Fixed)clamp_weight_to_axis(&axis, weight) * 65536;
    ok = FT_Set_Var_Design_Coordinates(face, axis.num_axes, coords) == 0;
  }
  if (!ok) {
    LOG_WARN("failed to set the font weight to %d", weight);
  }
  free(coords);
}

static int calculate_face_score(FT_Face face, int weight, bool italic) {
  const face_style_t style = get_face_style(face);

  int score = 0;
  if (style.italic != italic) {
    score += ITALIC_MISMATCH_PENALTY;
  }
  score += abs(face_weight_for_request(face, weight) - weight) * 10;

  TT_OS2* os2 = (TT_OS2*)FT_Get_Sfnt_Table(face, FT_SFNT_OS2);
  if (os2 != NULL) {
    // Penalty for non-normal width (5 = Normal/Medium).
    const int width = (int)os2->usWidthClass;
    if (width != 5) {
      score += abs(width - 5) * 100;  // SemiCondensed (4) → +100
    }
  } else {
    // No OS/2 table — moderate penalty (better than a style mismatch, worse than a
    // non-ideal weight).
    score += 50000;
  }

  return score;
}

static void font_candidates_add(font_candidates_t* list, const font_candidate_t* candidate) {
  if (list->count >= list->capacity) {
    const int new_capacity = list->capacity > 0 ? list->capacity * 2 : 16;
    font_candidate_t* new_items =
        (font_candidate_t*)realloc(list->items, (size_t)new_capacity * sizeof(font_candidate_t));
    if (new_items == NULL) {
      return;
    }
    list->items = new_items;
    list->capacity = new_capacity;
  }

  list->items[list->count] = *candidate;
  list->items[list->count].path = NULL;
  list->items[list->count].score = INT_MAX;
  list->items[list->count].face_index = 0;
  ++list->count;
}

static void font_candidates_add_families(font_candidates_t* list,
                                         const char* const* families,
                                         font_candidate_t candidate) {
  for (int i = 0; families[i] != NULL; ++i) {
    candidate.source = families[i];
    font_candidates_add(list, &candidate);
  }
}

// Expand a font specification to its candidates, followed by the last resort candidates (the sans
// list), so that the bar always gets a font.
static void font_candidates_init(font_candidates_t* list, const font_spec_t* spec) {
  *list = (font_candidates_t){.items = NULL, .count = 0, .capacity = 0, .first_family = -1};

  for (int i = 0; i < spec->count; ++i) {
    const font_spec_item_t* item = &spec->items[i];
    const font_candidate_t candidate = {
        .source = item->source,
        .is_path = strchr(item->source, '/') != NULL,
        .weight = item->weight,
        .italic = item->italic,
        .scale = item->scale,
    };
    const char* const* families = candidate.is_path ? NULL : font_alias_families(item->source);
    if (families != NULL) {
      font_candidates_add_families(list, families, candidate);
    } else {
      font_candidates_add(list, &candidate);
    }
  }

  const font_candidate_t last_resort = {
      .last_resort = true,
      .weight = FONT_WEIGHT_REGULAR,
      .italic = false,
      .scale = 100,
  };
  font_candidates_add_families(list, SANS_FONTS, last_resort);
}

static void font_candidates_free(font_candidates_t* list) {
  for (int i = 0; i < list->count; ++i) {
    free(list->items[i].path);
  }
  free(list->items);
  *list = (font_candidates_t){.items = NULL, .count = 0, .capacity = 0, .first_family = -1};
}

// Match all the faces of a font file (e.g. a .ttc collection has several) against the family
// candidates.
static void match_font_file(const char* path, font_candidates_t* list, FT_Library lib) {
  FT_Long num_faces = 1;
  for (FT_Long face_index = 0; face_index < num_faces && !list->done; ++face_index) {
    FT_Face face = NULL;
    if (FT_New_Face(lib, path, face_index, &face) != 0) {
      break;
    }
    num_faces = face->num_faces;

    for (int i = 0; face->family_name != NULL && i < list->count; ++i) {
      font_candidate_t* candidate = &list->items[i];
      if (candidate->is_path || strcmp(face->family_name, candidate->source) != 0) {
        continue;
      }
      const int score = calculate_face_score(face, candidate->weight, candidate->italic);
      if (score >= candidate->score) {
        continue;
      }
      char* path_copy = strdup(path);
      if (path_copy == NULL) {
        continue;
      }
      free(candidate->path);
      candidate->path = path_copy;
      candidate->score = score;
      candidate->face_index = (int)face_index;

      // A perfect match for the highest priority candidate can not be improved upon.
      if (score == 0 && i == list->first_family) {
        list->done = true;
      }
    }

    FT_Done_Face(face);
  }
}

static void find_fonts_in_dir(const char* dir, font_candidates_t* list, FT_Library lib, int depth) {
  if (depth > 8) {
    return;
  }

  DIR* d = opendir(dir);
  if (d == NULL) {
    return;
  }

  struct dirent* entry;
  while (!list->done && (entry = readdir(d)) != NULL) {
    if (entry->d_name[0] == '.') {
      continue;
    }

    size_t path_len = strlen(dir) + 1 + strlen(entry->d_name) + 1;
    char* path = malloc(path_len);
    if (path == NULL) {
      continue;
    }
    snprintf(path, path_len, "%s/%s", dir, entry->d_name);

    struct stat st;
    if (stat(path, &st) == 0) {
      if (S_ISDIR(st.st_mode)) {
        find_fonts_in_dir(path, list, lib, depth + 1);
      } else if (S_ISREG(st.st_mode) && has_font_ext(path)) {
        match_font_file(path, list, lib);
      }
    }

    free(path);
  }

  closedir(d);
}

// Open the first candidate, in priority order, that can be loaded. The file system is traversed
// at most once, and only if a family candidate is reached.
static FT_Face load_first_candidate(FT_Library library,
                                    font_candidates_t* list,
                                    const char* spec_str,
                                    font_cache_entry_t* result) {
  for (int i = 0; i < list->count; ++i) {
    const font_candidate_t* candidate = &list->items[i];
    if (candidate->last_resort && (i == 0 || !list->items[i - 1].last_resort)) {
      LOG_WARN("no font found for \"%s\", falling back to the default fonts", spec_str);
    }

    const char* path = candidate->source;
    if (!candidate->is_path) {
      if (list->first_family < 0) {
        list->first_family = i;
        for (int k = 0; FONT_DIRS[k] != NULL; ++k) {
          find_fonts_in_dir(FONT_DIRS[k], list, library, 0);
        }
      }
      path = candidate->path;
      if (path == NULL) {
        continue;
      }
    }

    FT_Face face = NULL;
    if (FT_New_Face(library, path, candidate->face_index, &face) != 0) {
      LOG_WARN("failed to load font: %s (face %d)", path, candidate->face_index);
      continue;
    }
    if (candidate->is_path) {
      LOG_INFO("loading font file: %s", path);
    } else {
      LOG_INFO("loading font: %s (%s, face %d)", candidate->source, path, candidate->face_index);
    }

    *result = (font_cache_entry_t){
        .spec = (char*)spec_str,
        .path = (char*)path,
        .face_index = candidate->face_index,
        .weight = candidate->weight,
        .italic = candidate->italic,
        .scale = candidate->scale,
    };
    font_cache_add(result);
    return face;
  }

  return NULL;
}

// Resolve a font specification by searching for its fonts.
static FT_Face resolve_font(FT_Library library, const char* spec_str, font_cache_entry_t* result) {
  font_spec_t spec;
  font_spec_parse(spec_str, &spec);
  if (spec.count == 0 || spec.items[0].source == NULL) {
    LOG_ERR("failed to parse font specification");
    font_spec_free(&spec);
    return NULL;
  }

  font_candidates_t candidates;
  font_candidates_init(&candidates, &spec);
  FT_Face face = load_first_candidate(library, &candidates, spec_str, result);
  if (face == NULL) {
    LOG_ERR("failed to find a font");
  }

  // Note: The result is only used for its style and scale from here on (its strings are owned by
  // the specification and the candidates).
  result->spec = NULL;
  result->path = NULL;
  font_candidates_free(&candidates);
  font_spec_free(&spec);
  return face;
}

//-------------------------------------------------------------------------------------------------
// Public API.
//-------------------------------------------------------------------------------------------------

void font_loader_deinit(void) {
  font_cache_clear();
}

bool font_loader_load(FT_Library library, const char* font_spec, font_loader_font_t* font) {
  if (font_spec == NULL) {
    font_spec = "";
  }

  // Use the cached font file if this specification has been resolved before.
  FT_Face face = NULL;
  font_cache_entry_t selected = {.weight = FONT_WEIGHT_REGULAR, .italic = false, .scale = 100};
  font_cache_entry_t* cached = font_cache_lookup(font_spec);
  if (cached != NULL) {
    if (FT_New_Face(library, cached->path, cached->face_index, &face) == 0) {
      selected = *cached;
    } else {
      face = NULL;
      font_cache_entry_clear(cached);
    }
  }

  if (face == NULL) {
    face = resolve_font(library, font_spec, &selected);
    if (face == NULL) {
      return false;
    }
  }

  // A variable font is set to the requested weight (as far as its weight axis allows).
  const int face_weight = face_weight_for_request(face, selected.weight);
  apply_face_weight(face, selected.weight);

  // Synthesize styles that the selected face does not provide. Bold is only synthesized when a
  // heavy weight was requested and the face is clearly lighter, so that e.g. a light face is not
  // emboldened by a regular (default) request.
  const face_style_t style = get_face_style(face);
  *font = (font_loader_font_t){
      .face = face,
      .scale = selected.scale,
      .synthetic_bold =
          selected.weight >= FONT_WEIGHT_SEMIBOLD && face_weight <= FONT_WEIGHT_MEDIUM,
      .synthetic_italic = selected.italic && !style.italic,
  };
  return true;
}
