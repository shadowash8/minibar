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

#include "text_renderer.h"

#include <dirent.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include <ft2build.h>
#include FT_FREETYPE_H

#if defined(__SSE2__)
#include <emmintrin.h>
#endif

#define LOG_MODULE "text"
#define LOG_ENABLE_DBG 0
#include "../log.h"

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
      .advance = slot->advance.x >> 6,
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
        memcpy(
            &entry.pixels[row * bm->width], &bm->buffer[row * (unsigned int)bm->pitch], bm->width);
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

static void paint_glyph(image_t* img,
                        const glyph_cache_entry_t* e,
                        int x,
                        int y,
                        uint32_t r,
                        uint32_t g,
                        uint32_t b,
                        uint32_t a) {
  if (e->pixels == NULL || e->width == 0 || e->height == 0) {
    // Empty glyph (e.g. whitespace).
    return;
  }

  int glyph_x = x + e->bitmap_left;
  int glyph_y = y - e->bitmap_top;

  // Clip the glyph bounding box to the image rectangle so that the inner loops
  // need no per-pixel bounds checks.
  int row_start = glyph_y < 0 ? -glyph_y : 0;
  int row_end = glyph_y + e->height > img->height ? img->height - glyph_y : e->height;
  int col_start = glyph_x < 0 ? -glyph_x : 0;
  int col_end = glyph_x + e->width > img->width ? img->width - glyph_x : e->width;
  if (row_start >= row_end || col_start >= col_end) {
    return;
  }

#if defined(__SSE2__)
  // SSE2 fast path: used when the glyph is not horizontally clipped, allowing
  // us to process all e->width pixels per row with 4-pixel SIMD vectors.
  if (col_start == 0 && col_end == e->width) {
    // [b, g, r, a, b, g, r, a] as uint16 — broadcast color to two pixel slots.
    const __m128i color_v = _mm_set_epi16(
        (short)a, (short)r, (short)g, (short)b, (short)a, (short)r, (short)g, (short)b);
    const __m128i zero = _mm_setzero_si128();
    const __m128i c255 = _mm_set1_epi16(255);
    const int vec_end = e->width & ~3;  // largest multiple of 4 ≤ e->width

    for (int row = row_start; row < row_end; ++row) {
      const uint8_t* src = &e->pixels[row * e->width];
      uint8_t* dst = &img->pixels[(glyph_y + row) * img->byte_stride + glyph_x * 4];

      // 4-pixel SIMD loop.
      for (int col = 0; col < vec_end; col += 4) {
        // Load 4 glyph alpha bytes.
        uint32_t alpha4;
        memcpy(&alpha4, src + col, sizeof(alpha4));
        __m128i src4 = _mm_cvtsi32_si128((int32_t)alpha4);

        // Expand bytes to uint16: [w0, w1, w2, w3, 0, 0, 0, 0].
        __m128i w8 = _mm_unpacklo_epi8(src4, zero);

        // Replicate each weight across 4 channels (RGBA).
        // [w0,w0,w1,w1, w2,w2,w3,w3] → [w0×4, w1×4] and [w2×4, w3×4].
        __m128i wp = _mm_unpacklo_epi16(w8, w8);
        __m128i w_lo = _mm_unpacklo_epi32(wp, wp);  // [w0,w0,w0,w0, w1,w1,w1,w1]
        __m128i w_hi = _mm_unpackhi_epi32(wp, wp);  // [w2,w2,w2,w2, w3,w3,w3,w3]
        __m128i iw_lo = _mm_sub_epi16(c255, w_lo);
        __m128i iw_hi = _mm_sub_epi16(c255, w_hi);

        // Load 4 destination pixels and expand to uint16.
        __m128i dst4 = _mm_loadu_si128((const __m128i*)(dst + col * 4));
        __m128i d_lo = _mm_unpacklo_epi8(dst4, zero);  // pixels 0,1
        __m128i d_hi = _mm_unpackhi_epi8(dst4, zero);  // pixels 2,3

        // Blend: (d * inv_w + color * w) >> 8.
        // The sum fits in uint16 because inv_w + w = 255, so
        // d*inv_w + color*w ≤ 255*255 = 65025 < 65536.
        __m128i out_lo = _mm_srli_epi16(
            _mm_add_epi16(_mm_mullo_epi16(d_lo, iw_lo), _mm_mullo_epi16(color_v, w_lo)), 8);
        __m128i out_hi = _mm_srli_epi16(
            _mm_add_epi16(_mm_mullo_epi16(d_hi, iw_hi), _mm_mullo_epi16(color_v, w_hi)), 8);

        _mm_storeu_si128((__m128i*)(dst + col * 4), _mm_packus_epi16(out_lo, out_hi));
      }

      // Scalar tail for the remaining 0–3 pixels.
      dst += vec_end * 4;
      for (int col = vec_end; col < e->width; ++col) {
        uint32_t w = (uint32_t)src[col];
        uint32_t inv_w = 255U - w;
        dst[0] = (uint8_t)(((uint32_t)dst[0] * inv_w + b * w) >> 8);
        dst[1] = (uint8_t)(((uint32_t)dst[1] * inv_w + g * w) >> 8);
        dst[2] = (uint8_t)(((uint32_t)dst[2] * inv_w + r * w) >> 8);
        dst[3] = (uint8_t)(((uint32_t)dst[3] * inv_w + a * w) >> 8);
        dst += 4;
      }
    }
    return;
  }
#endif  // __SSE2__

  // Scalar fallback (also handles horizontally-clipped glyphs).
  for (int row = row_start; row < row_end; ++row) {
    const uint8_t* src = &e->pixels[row * e->width];
    uint8_t* dst = &img->pixels[(glyph_y + row) * img->byte_stride + (glyph_x + col_start) * 4];
    for (int col = col_start; col < col_end; ++col) {
      uint32_t w = (uint32_t)src[col];
      uint32_t inv_w = 255U - w;
      dst[0] = (uint8_t)(((uint32_t)dst[0] * inv_w + b * w) >> 8);
      dst[1] = (uint8_t)(((uint32_t)dst[1] * inv_w + g * w) >> 8);
      dst[2] = (uint8_t)(((uint32_t)dst[2] * inv_w + r * w) >> 8);
      dst[3] = (uint8_t)(((uint32_t)dst[3] * inv_w + a * w) >> 8);
      dst += 4;
    }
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
    "DejaVu Sans",
    "Noto Sans",
    "Liberation Sans",
    "FreeSans",
    "Droid Sans",
    NULL,
};

static bool has_font_ext(const char* path) {
  const char* dot = strrchr(path, '.');
  if (dot == NULL) {
    return false;
  }
  const char* ext = dot + 1;
  return strcasecmp(ext, "ttf") == 0 || strcasecmp(ext, "otf") == 0 || strcasecmp(ext, "ttc") == 0;
}

static bool is_regular_face(FT_Face face) {
  return (face->style_flags & (FT_STYLE_FLAG_ITALIC | FT_STYLE_FLAG_BOLD)) == 0;
}

static char* find_font_in_dir(const char* dir, const char* name, FT_Library lib, int depth) {
  if (depth > 8) {
    return NULL;
  }

  DIR* d = opendir(dir);
  if (d == NULL) {
    return NULL;
  }

  char* result = NULL;
  struct dirent* entry;

  while ((entry = readdir(d)) != NULL && result == NULL) {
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
      result = find_font_in_dir(path, name, lib, depth + 1);
      free(path);
    } else if (S_ISREG(st.st_mode) && has_font_ext(path)) {
      FT_Face face;
      if (FT_New_Face(lib, path, 0, &face) == 0) {
        if (strcmp(face->family_name, name) == 0 && is_regular_face(face)) {
          result = strdup(path);
        }
        FT_Done_Face(face);
      }
      free(path);
    } else {
      free(path);
    }
  }

  closedir(d);
  return result;
}

static char* find_font(const char* name, FT_Library lib) {
  for (int i = 0; FONT_DIRS[i] != NULL; ++i) {
    char* path = find_font_in_dir(FONT_DIRS[i], name, lib, 0);
    if (path != NULL) {
      return path;
    }
  }
  return NULL;
}

//-------------------------------------------------------------------------------------------------
// Unicode helpers.
//-------------------------------------------------------------------------------------------------

static uint32_t utf8_decode(const char** s) {
  uint8_t c0 = (uint8_t)(*s)[0];

  if (c0 < 0x80) {
    *s += 1;
    return c0;
  }

  if (c0 < 0xC0) {
    *s += 1;
    return 0xFFFD;
  }

  if (c0 < 0xE0) {
    if (((uint8_t)(*s)[1] & 0xC0) != 0x80) {
      *s += 1;
      return 0xFFFD;
    }
    uint32_t cp = ((uint32_t)(c0 & 0x1F) << 6) | (uint32_t)((*s)[1] & 0x3F);
    *s += 2;
    return cp;
  }

  if (c0 < 0xF0) {
    if (((uint8_t)(*s)[1] & 0xC0) != 0x80 || ((uint8_t)(*s)[2] & 0xC0) != 0x80) {
      *s += 1;
      return 0xFFFD;
    }
    uint32_t cp = ((uint32_t)(c0 & 0x0F) << 12) | ((uint32_t)((*s)[1] & 0x3F) << 6) |
                  (uint32_t)((*s)[2] & 0x3F);
    *s += 3;
    return cp;
  }

  if (c0 < 0xF8) {
    if (((uint8_t)(*s)[1] & 0xC0) != 0x80 || ((uint8_t)(*s)[2] & 0xC0) != 0x80 ||
        ((uint8_t)(*s)[3] & 0xC0) != 0x80) {
      *s += 1;
      return 0xFFFD;
    }
    uint32_t cp = ((uint32_t)(c0 & 0x07) << 18) | ((uint32_t)((*s)[1] & 0x3F) << 12) |
                  ((uint32_t)((*s)[2] & 0x3F) << 6) | (uint32_t)((*s)[3] & 0x3F);
    *s += 4;
    return cp;
  }

  *s += 1;
  return 0xFFFD;
}

//-------------------------------------------------------------------------------------------------
// Public API.
//-------------------------------------------------------------------------------------------------

text_renderer_t* text_renderer_create(const char* font_name, int font_size) {
  if (font_size < 4) {
    LOG_ERR("invalid font size");
    return NULL;
  }

  // Use a default font name if none was given.
  if (font_name == NULL) {
    font_name = FALLBACK_FONTS[0];
  }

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
  if (strchr(font_name, '/') != NULL) {
    resolved_path = strdup(font_name);
  } else {
    resolved_path = find_font(font_name, self->library);

    // Fallback: Try known sans-serif fonts.
    if (resolved_path == NULL) {
      for (int i = 0; FALLBACK_FONTS[i] != NULL; ++i) {
        resolved_path = find_font(FALLBACK_FONTS[i], self->library);
        if (resolved_path != NULL) {
          LOG_WARN("font \"%s\" not found, falling back to \"%s\"", font_name, FALLBACK_FONTS[i]);
          break;
        }
      }
    }
  }

  if (resolved_path == NULL) {
    LOG_ERR("failed to find font: %s", font_name);
    goto err;
  }

  LOG_INFO("loading font: %s (%s)", font_name, resolved_path);
  if (FT_New_Face(self->library, resolved_path, 0, &self->face)) {
    LOG_ERR("failed to load font: %s (%s)", font_name, resolved_path);
    goto err;
  }

  if (FT_Set_Pixel_Sizes(self->face, 0, font_size)) {
    LOG_ERR("failed to set pixel size %d for font: %s", font_size, font_name);
    goto err;
  }

  free(resolved_path);

  return self;

err:
  free(resolved_path);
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

void text_renderer_draw_string(text_renderer_t* self,
                               image_t* img,
                               const char* str,
                               int x,
                               int y,
                               uint32_t color,
                               enum text_anchor anchor,
                               int* left,
                               int* right) {
  if (self == NULL || img == NULL || str == NULL) {
    if (left != NULL) {
      *left = x;
    }
    if (right != NULL) {
      *right = x;
    }
    return;
  }

  // First pass: Measure the total width of the string.
  const char* s = str;
  int total_width = 0;
  while (*s != '\0') {
    uint32_t cp = utf8_decode(&s);
    glyph_cache_entry_t* e = glyph_cache_get(self, cp);
    if (e != NULL) {
      total_width += e->advance;
    }
  }

  // Compute the anchor-adjusted x coordinate.
  int adjusted_x = x;
  switch (anchor) {
    case TEXT_ANCHOR_CENTER:
      adjusted_x = x - total_width / 2;
      break;
    case TEXT_ANCHOR_RIGHT:
      adjusted_x = x - total_width;
      break;
    case TEXT_ANCHOR_LEFT:
    default:
      break;
  }

  // Return the actual left/right coordinates if requested.
  if (left != NULL) {
    *left = adjusted_x;
  }
  if (right != NULL) {
    *right = adjusted_x + total_width;
  }

  // Second pass: Render the string.
  const uint32_t r = (color >> 24) & 255U;
  const uint32_t g = (color >> 16) & 255U;
  const uint32_t b = (color >> 8) & 255U;
  const uint32_t a = (color >> 0) & 255U;
  int pen_x = adjusted_x;
  while (*str != '\0') {
    uint32_t cp = utf8_decode(&str);
    glyph_cache_entry_t* e = glyph_cache_get(self, cp);
    if (e != NULL) {
      paint_glyph(img, e, pen_x, y, r, g, b, a);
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
