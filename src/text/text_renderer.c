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

#include <text/text_renderer.h>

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
#include FT_SYNTHESIS_H
#include FT_TRUETYPE_TABLES_H

#if defined(__SSE2__)
#include <emmintrin.h>
#endif

#include <base/string_utils.h>
#include <gfx/gfx.h>
#include <gfx/image.h>
#include <gfx/mask.h>
#include <text/text_bidi.h>
#include <text/text_shaper.h>

#define LOG_MODULE "text"
#define LOG_ENABLE_DBG 0
#include <base/log.h>

#define GLYPH_CACHE_SIZE 64

typedef struct {
  uint32_t codepoint;
  int advance;
  int bitmap_left;
  int bitmap_top;
  int width;
  int height;
  uint8_t* pixels;  // compact grayscale (1 bpp, stride = width), or NULL for whitespace glyphs
} glyph_cache_entry_t;

struct text_renderer_s {
  FT_Library library;
  FT_Face face;
  glyph_cache_entry_t glyph_cache[GLYPH_CACHE_SIZE];
  int glyph_cache_count;
  int font_size;  // Effective (scaled) pixel size.
  bool synthetic_bold;
  bool synthetic_italic;
};

//-------------------------------------------------------------------------------------------------
// Glyph cache.
//-------------------------------------------------------------------------------------------------

// Load and rasterize a glyph. Synthetic styles are applied to the outline before rendering.
static bool load_glyph(text_renderer_t* txt, uint32_t cp) {
  const bool synthesize = txt->synthetic_bold || txt->synthetic_italic;
  if (FT_Load_Char(txt->face, cp, synthesize ? FT_LOAD_DEFAULT : FT_LOAD_RENDER)) {
    return false;
  }
  if (!synthesize) {
    return true;
  }

  FT_GlyphSlot slot = txt->face->glyph;
  if (slot->format != FT_GLYPH_FORMAT_OUTLINE) {
    // Bitmap-only fonts are used as-is.
    return true;
  }

  if (txt->synthetic_bold) {
    FT_GlyphSlot_Embolden(slot);
  }
  if (txt->synthetic_italic) {
    FT_GlyphSlot_Oblique(slot);
  }
  return FT_Render_Glyph(slot, FT_RENDER_MODE_NORMAL) == 0;
}

static glyph_cache_entry_t* glyph_cache_get(text_renderer_t* txt, uint32_t cp) {
  // Search MRU-first for a cache hit.
  for (int i = 0; i < txt->glyph_cache_count; ++i) {
    if (txt->glyph_cache[i].codepoint == cp) {
      if (i > 0) {
        glyph_cache_entry_t tmp = txt->glyph_cache[i];
        memmove(
            &txt->glyph_cache[1], &txt->glyph_cache[0], (size_t)i * sizeof(glyph_cache_entry_t));
        txt->glyph_cache[0] = tmp;
      }
      return &txt->glyph_cache[0];
    }
  }

  // Cache miss: render the glyph and insert it.
  if (!load_glyph(txt, cp)) {
    return NULL;
  }

  FT_GlyphSlot slot = txt->face->glyph;
  FT_Bitmap* bm = &slot->bitmap;

  glyph_cache_entry_t entry = {
      .codepoint = cp,
      .advance = (int)(slot->advance.x >> 6),
      .bitmap_left = slot->bitmap_left,
      .bitmap_top = slot->bitmap_top,
      .width = (int)bm->width,
      .height = (int)bm->rows,
      .pixels = NULL,
  };

  if (bm->buffer != NULL && bm->rows > 0 && bm->width > 0) {
    entry.pixels = malloc((size_t)bm->width * (size_t)bm->rows);
    if (entry.pixels != NULL) {
      for (unsigned int row = 0; row < bm->rows; ++row) {
        memcpy(&entry.pixels[(size_t)row * bm->width],
               &bm->buffer[(size_t)row * (unsigned int)bm->pitch],
               bm->width);
      }
    }
  }

  // Evict the LRU entry (last slot) if the cache is full.
  int shift_count;
  if (txt->glyph_cache_count < GLYPH_CACHE_SIZE) {
    shift_count = txt->glyph_cache_count;
    ++txt->glyph_cache_count;
  } else {
    shift_count = GLYPH_CACHE_SIZE - 1;
    free(txt->glyph_cache[GLYPH_CACHE_SIZE - 1].pixels);
  }

  memmove(&txt->glyph_cache[1],
          &txt->glyph_cache[0],
          (size_t)shift_count * sizeof(glyph_cache_entry_t));
  txt->glyph_cache[0] = entry;
  return &txt->glyph_cache[0];
}

//-------------------------------------------------------------------------------------------------
// Font specification.
//
// A font specification is a list of font items, separated by '|'. Each item is a source (a family
// name, a font file path or a generic alias) followed by optional ':' separated attributes, for
// example "DejaVu Sans:bold:italic:120% | sans".
//-------------------------------------------------------------------------------------------------

#define FONT_WEIGHT_REGULAR 400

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
// Font path cache.
// This reduces the number of times we need to traverse the file system looking for fonts.
//-------------------------------------------------------------------------------------------------

typedef struct {
  char* name;
  int weight;
  bool italic;
  char* path;
  int face_index;
} font_path_cache_entry_t;

#define FONT_PATH_CACHE_SIZE 8

static font_path_cache_entry_t s_font_path_cache[FONT_PATH_CACHE_SIZE];

static char* font_path_cache_lookup(const char* name, int weight, bool italic, int* face_index) {
  for (int i = 0; i < FONT_PATH_CACHE_SIZE; ++i) {
    font_path_cache_entry_t* e = &s_font_path_cache[i];
    if ((e->name != NULL) && (e->weight == weight) && (e->italic == italic) &&
        (strcmp(e->name, name) == 0)) {
      *face_index = e->face_index;
      return strdup(e->path);
    }
  }
  return NULL;
}

static void font_path_cache_add(const char* name,
                                int weight,
                                bool italic,
                                const char* path,
                                int face_index) {
  free(s_font_path_cache[FONT_PATH_CACHE_SIZE - 1].name);
  free(s_font_path_cache[FONT_PATH_CACHE_SIZE - 1].path);

  for (int i = FONT_PATH_CACHE_SIZE - 1; i > 0; --i) {
    s_font_path_cache[i] = s_font_path_cache[i - 1];
  }

  s_font_path_cache[0].name = strdup(name);
  s_font_path_cache[0].weight = weight;
  s_font_path_cache[0].italic = italic;
  s_font_path_cache[0].path = strdup(path);
  s_font_path_cache[0].face_index = face_index;
}

static void font_path_cache_clear(void) {
  for (int i = FONT_PATH_CACHE_SIZE - 1; i >= 0; --i) {
    free(s_font_path_cache[i].name);
    s_font_path_cache[i].name = NULL;
    free(s_font_path_cache[i].path);
    s_font_path_cache[i].path = NULL;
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

typedef struct {
  char* path;
  int score;
  int face_index;
} found_font_t;

typedef struct {
  char* path;
  int face_index;
} resolved_font_t;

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

static int calculate_face_score(FT_Face face, int weight, bool italic) {
  const face_style_t style = get_face_style(face);

  int score = 0;
  if (style.italic != italic) {
    score += ITALIC_MISMATCH_PENALTY;
  }
  score += abs(style.weight - weight) * 10;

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

static found_font_t find_font_in_dir(const char* dir,
                                     const char* name,
                                     int weight,
                                     bool italic,
                                     FT_Library lib,
                                     int depth) {
  found_font_t result = (found_font_t){
      .path = NULL,
      .score = INT_MAX,
      .face_index = 0,
  };

  if (depth > 8) {
    return result;
  }

  DIR* d = opendir(dir);
  if (d == NULL) {
    return result;
  }

  struct dirent* entry;

  while ((entry = readdir(d)) != NULL) {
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
    if (stat(path, &st) != 0) {
      free(path);
      continue;
    }

    if (S_ISDIR(st.st_mode)) {
      found_font_t sub_result = find_font_in_dir(path, name, weight, italic, lib, depth + 1);
      if (sub_result.path != NULL && sub_result.score < result.score) {
        free(result.path);
        result = sub_result;
      } else {
        free(sub_result.path);
      }
    } else if (S_ISREG(st.st_mode) && has_font_ext(path)) {
      // Iterate all faces, so that faces in a .ttc collection are considered too.
      for (int face_index = 0;; ++face_index) {
        FT_Face face = NULL;
        if (FT_New_Face(lib, path, face_index, &face) != 0) {
          break;
        }
        if (face->family_name != NULL && strcmp(face->family_name, name) == 0) {
          const int score = calculate_face_score(face, weight, italic);
          if (score < result.score) {
            free(result.path);
            result.path = strdup(path);
            result.score = score;
            result.face_index = face_index;
          }
        }
        FT_Done_Face(face);
      }
    }

    free(path);
  }

  closedir(d);
  return result;
}

static resolved_font_t find_font(const char* name, int weight, bool italic, FT_Library lib) {
  resolved_font_t result = (resolved_font_t){
      .path = NULL,
      .face_index = 0,
  };

  int face_index = 0;
  char* cached = font_path_cache_lookup(name, weight, italic, &face_index);
  if (cached != NULL) {
    result.path = cached;
    result.face_index = face_index;
    return result;
  }

  found_font_t best = (found_font_t){
      .path = NULL,
      .score = INT_MAX,
      .face_index = 0,
  };
  for (int i = 0; FONT_DIRS[i] != NULL; ++i) {
    found_font_t found = find_font_in_dir(FONT_DIRS[i], name, weight, italic, lib, 0);
    if (found.path != NULL && found.score < best.score) {
      free(best.path);
      best = found;
    } else {
      free(found.path);
    }
  }

  if (best.path != NULL) {
    font_path_cache_add(name, weight, italic, best.path, best.face_index);
    result.path = best.path;
    result.face_index = best.face_index;
  }

  return result;
}

// Try to open a face for a source (family name, generic alias or font file path).
static bool load_font_source(text_renderer_t* self, const char* source, int weight, bool italic) {
  if (strchr(source, '/') != NULL) {
    self->face = NULL;
    if (FT_New_Face(self->library, source, 0, &self->face) == 0) {
      LOG_INFO("loading font file: %s", source);
      return true;
    }
    LOG_WARN("failed to load font file: %s", source);
    return false;
  }

  const char* const* families = font_alias_families(source);
  if (families != NULL) {
    for (int i = 0; families[i] != NULL; ++i) {
      resolved_font_t font = find_font(families[i], weight, italic, self->library);
      if (font.path == NULL) {
        continue;
      }

      self->face = NULL;
      if (FT_New_Face(self->library, font.path, font.face_index, &self->face) == 0) {
        LOG_INFO("loading font: %s (%s, face %d)", families[i], font.path, font.face_index);
        free(font.path);
        return true;
      }
      LOG_WARN("failed to load font: %s (%s, face %d)", families[i], font.path, font.face_index);
      free(font.path);
    }
    return false;
  }

  resolved_font_t font = find_font(source, weight, italic, self->library);
  if (font.path == NULL) {
    return false;
  }

  self->face = NULL;
  if (FT_New_Face(self->library, font.path, font.face_index, &self->face) == 0) {
    LOG_INFO("loading font: %s (%s, face %d)", source, font.path, font.face_index);
    free(font.path);
    return true;
  }
  LOG_WARN("failed to load font: %s (%s, face %d)", source, font.path, font.face_index);
  free(font.path);
  return false;
}

//-------------------------------------------------------------------------------------------------
// Public API.
//-------------------------------------------------------------------------------------------------

void text_renderer_deinit(void) {
  font_path_cache_clear();
}

text_renderer_t* text_renderer_create(const char* font_name, int font_size) {
  if (font_size < 4) {
    LOG_ERR("invalid font size");
    return NULL;
  }

  font_spec_t spec;
  font_spec_parse(font_name, &spec);
  if (spec.count == 0 || spec.items[0].source == NULL) {
    LOG_ERR("failed to parse font specification");
    font_spec_free(&spec);
    return NULL;
  }

  text_renderer_t* self = (text_renderer_t*)malloc(sizeof(text_renderer_t));
  if (self == NULL) {
    goto err;
  }
  *self = (text_renderer_t){
      .font_size = font_size,
  };

  if (FT_Init_FreeType(&self->library)) {
    LOG_ERR("failed to initialize FreeType");
    goto err;
  }

  // Resolve the items in priority order.
  const font_spec_item_t* selected = NULL;
  bool loaded = false;
  for (int i = 0; i < spec.count && !loaded; ++i) {
    const font_spec_item_t* item = &spec.items[i];
    if (load_font_source(self, item->source, item->weight, item->italic)) {
      selected = item;
      loaded = true;
    }
  }

  // Last resort: try the sans list, so the bar always gets a font.
  for (int i = 0; SANS_FONTS[i] != NULL && !loaded; ++i) {
    loaded = load_font_source(self, SANS_FONTS[i], FONT_WEIGHT_REGULAR, false);
  }

  if (!loaded) {
    LOG_ERR("failed to find a font");
    goto err;
  }

  // Apply the scale of the selected item to the nominal font size.
  const int weight = selected != NULL ? selected->weight : FONT_WEIGHT_REGULAR;
  const bool italic = selected != NULL && selected->italic;
  const int scale = selected != NULL ? selected->scale : 100;
  int effective_size = (int)((((int64_t)font_size * (int64_t)scale) + 50) / 100);
  if (effective_size < 4) {
    effective_size = 4;
  } else if (effective_size > 300) {
    effective_size = 300;
  }
  self->font_size = effective_size;

  // Synthesize styles that the selected face does not provide.
  const face_style_t style = get_face_style(self->face);
  self->synthetic_italic = italic && !style.italic;
  self->synthetic_bold = weight > style.weight;

  if (FT_Set_Pixel_Sizes(self->face, 0, (FT_UInt)effective_size)) {
    LOG_ERR("failed to set pixel size %d", effective_size);
    goto err;
  }

  font_spec_free(&spec);

  return self;

err:
  font_spec_free(&spec);
  if (self != NULL) {
    if (self->face != NULL) {
      FT_Done_Face(self->face);
    }
    if (self->library != NULL) {
      FT_Done_FreeType(self->library);
    }
    free(self);
  }
  return NULL;
}

void text_renderer_destroy(text_renderer_t* self) {
  if (self == NULL) {
    return;
  }
  for (int i = 0; i < self->glyph_cache_count; ++i) {
    free(self->glyph_cache[i].pixels);
  }
  if (self->face != NULL) {
    FT_Done_Face(self->face);
  }
  if (self->library != NULL) {
    FT_Done_FreeType(self->library);
  }
  free(self);
}

int text_renderer_measure_string(text_renderer_t* self, const char* str) {
  if (self == NULL || str == NULL || *str == 0) {
    return 0;
  }

  // Decode to codepoints and Arabic-shape in-place.
  const size_t max_cp = strlen(str);
  uint32_t cp_buf[max_cp];
  const char* s = str;
  size_t n = 0;
  while (*s != 0 && n < max_cp) {
    cp_buf[n++] = utf8_decode(&s);
  }
  n = text_shaper_shape(cp_buf, n, cp_buf);

  int total_width = 0;
  for (size_t i = 0; i < n; i++) {
    glyph_cache_entry_t* e = glyph_cache_get(self, cp_buf[i]);
    if (e != NULL) {
      total_width += e->advance;
    }
  }
  return total_width;
}

void text_renderer_draw_string(text_renderer_t* self,
                               image_t* img,
                               const char* str,
                               int x,
                               int y,
                               uint32_t color,
                               enum text_anchor_t anchor,
                               int* left,
                               int* right) {
  // If the function fails, the left and right outputs should still be defined.
  if (left != NULL) {
    *left = x;
  }
  if (right != NULL) {
    *right = x;
  }

  if (self == NULL || img == NULL || str == NULL || *str == 0) {
    return;
  }

  // Decode UTF-8 to a codepoint buffer.
  const size_t max_cp = strlen(str);
  uint32_t cp_buf[max_cp];
  const char* s = str;
  size_t n = 0;
  while (*s != 0 && n < max_cp) {
    cp_buf[n++] = utf8_decode(&s);
  }

  // Apply Arabic shaping.
  n = text_shaper_shape(cp_buf, n, cp_buf);

  // Apply bidi.
  if (!bidi_reorder(cp_buf, n, cp_buf)) {
    LOG_WARN("bidi failed for string \"%s\"", str);
    return;
  }

  // First pass: Measure the total width of the shaped string.
  int total_width = 0;
  for (size_t i = 0; i < n; i++) {
    glyph_cache_entry_t* e = glyph_cache_get(self, cp_buf[i]);
    if (e != NULL) {
      total_width += e->advance;
    }
  }

  // Compute the anchor-adjusted x coordinate.
  int adjusted_x;
  switch (anchor) {
    case TEXT_ANCHOR_CENTER:
      adjusted_x = x - (total_width / 2);
      break;
    case TEXT_ANCHOR_RIGHT:
      adjusted_x = x - total_width;
      break;
    case TEXT_ANCHOR_LEFT:
    default:
      adjusted_x = x;
      break;
  }

  // Return the actual left/right coordinates if requested.
  if (left != NULL) {
    *left = adjusted_x;
  }
  if (right != NULL) {
    *right = adjusted_x + total_width;
  }

  // Second pass: Render the shaped string.
  int pen_x = adjusted_x;
  for (size_t i = 0; i < n; i++) {
    glyph_cache_entry_t* e = glyph_cache_get(self, cp_buf[i]);
    if (e != NULL) {
      mask_t mask;
      mask_wrap_memory(&mask, e->pixels, e->width, e->height);

      const int glyph_x = pen_x + e->bitmap_left;
      const int glyph_y = y - e->bitmap_top;
      gfx_draw_mask(img, glyph_x, glyph_y, &mask, color);

      pen_x += e->advance;
    }
  }
}

int text_renderer_font_size(text_renderer_t* self) {
  if (self == NULL) {
    return 0;
  }

  return self->font_size;
}
