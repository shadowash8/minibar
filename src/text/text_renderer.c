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
  int font_size;
};

//-------------------------------------------------------------------------------------------------
// Glyph cache.
//-------------------------------------------------------------------------------------------------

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
  if (FT_Load_Char(txt->face, cp, FT_LOAD_RENDER)) {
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
  char* path;
} font_path_cache_entry_t;

#define FONT_PATH_CACHE_SIZE 4

static font_path_cache_entry_t s_font_path_cache[FONT_PATH_CACHE_SIZE];

static char* font_path_cache_lookup(const char* name) {
  for (int i = 0; i < FONT_PATH_CACHE_SIZE; ++i) {
    font_path_cache_entry_t* e = &s_font_path_cache[i];
    if ((e->name != NULL) && (strcmp(e->name, name) == 0)) {
      return strdup(e->path);
    }
  }
  return NULL;
}

static void font_path_cache_add(const char* name, char* path) {
  free(s_font_path_cache[FONT_PATH_CACHE_SIZE - 1].name);
  free(s_font_path_cache[FONT_PATH_CACHE_SIZE - 1].path);

  for (int i = FONT_PATH_CACHE_SIZE - 1; i > 0; --i) {
    s_font_path_cache[i] = s_font_path_cache[i - 1];
  }

  s_font_path_cache[0].name = strdup(name);
  s_font_path_cache[0].path = strdup(path);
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

static const char* const FALLBACK_FONTS[] = {
    "Noto Sans",
    "DejaVu Sans",
    "Liberation Sans",
    "Ubuntu Sans",
    "FreeSans",
    "Droid Sans",
    NULL,
};

typedef struct {
  char* path;
  int score;
} found_font_t;

static bool has_font_ext(const char* path) {
  const char* dot = strrchr(path, '.');
  if (dot == NULL) {
    return false;
  }
  const char* ext = dot + 1;
  return strcasecmp(ext, "ttf") == 0 || strcasecmp(ext, "otf") == 0 || strcasecmp(ext, "ttc") == 0;
}

static int calculate_face_score(FT_Face face) {
  // Heavy penalty for bold/italic — strongly prefer the regular variant.
  if (face->style_flags & (FT_STYLE_FLAG_ITALIC | FT_STYLE_FLAG_BOLD)) {
    return 100000;
  }

  int score = 0;

  TT_OS2* os2 = (TT_OS2*)FT_Get_Sfnt_Table(face, FT_SFNT_OS2);
  if (os2 != NULL) {
    // Penalty for non-normal weight (400 = Normal/Regular).
    int weight = (int)os2->usWeightClass;
    if (weight < 400) {
      score += (400 - weight) * 10;  // Thin (100) → +3000
    } else if (weight > 500) {
      score += (weight - 500) * 10;  // Bold (700) → +2000
    }

    // Penalty for non-normal width (5 = Normal/Medium).
    int width = (int)os2->usWidthClass;
    if (width != 5) {
      score += abs(width - 5) * 100;  // SemiCondensed (4) → +100
    }
  } else {
    // No OS/2 table — moderate penalty (better than bold, worse than a non-ideal weight).
    score += 50000;
  }

  return score;
}

static found_font_t find_font_in_dir(const char* dir, const char* name, FT_Library lib, int depth) {
  found_font_t result = (found_font_t){
      .path = NULL,
      .score = INT_MAX,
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
      found_font_t sub_result = find_font_in_dir(path, name, lib, depth + 1);
      if (sub_result.path != NULL && sub_result.score < result.score) {
        free(result.path);
        result = sub_result;
      }
    } else if (S_ISREG(st.st_mode) && has_font_ext(path)) {
      FT_Face face;
      if (FT_New_Face(lib, path, 0, &face) == 0) {
        if (strcmp(face->family_name, name) == 0) {
          int score = calculate_face_score(face);
          if (score < result.score) {
            free(result.path);
            result.path = strdup(path);
            result.score = score;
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

static char* find_font(const char* name, FT_Library lib) {
  char* path = font_path_cache_lookup(name);
  if (path != NULL) {
    return path;
  }

  for (int i = 0; FONT_DIRS[i] != NULL; ++i) {
    found_font_t found_font = find_font_in_dir(FONT_DIRS[i], name, lib, 0);
    if (found_font.path != NULL) {
      path = found_font.path;
    }
  }

  if (path != NULL) {
    font_path_cache_add(name, path);
  }

  return path;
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

  // TODO: Use the style and scale of the selected item.
  const char* source = spec.items[0].source;
  char* resolved_path = NULL;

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

  // Resolve font name to a file path.
  if (strchr(source, '/') != NULL) {
    resolved_path = strdup(source);
  } else {
    resolved_path = find_font(source, self->library);

    // Fallback: Try known sans-serif fonts.
    if (resolved_path == NULL) {
      for (int i = 0; FALLBACK_FONTS[i] != NULL; ++i) {
        resolved_path = find_font(FALLBACK_FONTS[i], self->library);
        if (resolved_path != NULL) {
          LOG_WARN("font \"%s\" not found, falling back to \"%s\"", source, FALLBACK_FONTS[i]);
          break;
        }
      }
    }
  }

  if (resolved_path == NULL) {
    LOG_ERR("failed to find font: %s", source);
    goto err;
  }

  LOG_INFO("loading font: %s (%s)", source, resolved_path);
  if (FT_New_Face(self->library, resolved_path, 0, &self->face)) {
    LOG_ERR("failed to load font: %s (%s)", source, resolved_path);
    goto err;
  }

  if (FT_Set_Pixel_Sizes(self->face, 0, (FT_UInt)font_size)) {
    LOG_ERR("failed to set pixel size %d for font: %s", font_size, source);
    goto err;
  }

  free(resolved_path);
  font_spec_free(&spec);

  return self;

err:
  free(resolved_path);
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
