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

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_SYNTHESIS_H

#if defined(__SSE2__)
#include <emmintrin.h>
#endif

#include <base/color.h>
#include <base/string_utils.h>
#include <gfx/gfx.h>
#include <gfx/image.h>
#include <gfx/mask.h>
#include <text/text_bidi.h>
#include <text/text_shaper.h>

#include "font_loader.h"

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
// Public API.
//-------------------------------------------------------------------------------------------------

void text_renderer_deinit(void) {
  font_loader_deinit();
}

text_renderer_t* text_renderer_create(const char* font_name, int font_size) {
  if (font_size < 4) {
    LOG_ERR("invalid font size");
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

  font_loader_font_t font;
  if (!font_loader_load(self->library, font_name, &font)) {
    goto err;
  }
  self->face = font.face;
  self->synthetic_bold = font.synthetic_bold;
  self->synthetic_italic = font.synthetic_italic;

  // Apply the scale of the selected font to the nominal font size.
  int effective_size = (int)((((int64_t)font_size * (int64_t)font.scale) + 50) / 100);
  if (effective_size < 4) {
    effective_size = 4;
  } else if (effective_size > 300) {
    effective_size = 300;
  }
  self->font_size = effective_size;

  if (FT_Set_Pixel_Sizes(self->face, 0, (FT_UInt)effective_size)) {
    LOG_ERR("failed to set pixel size %d", effective_size);
    goto err;
  }

  return self;

err:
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
                               color_t color,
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
