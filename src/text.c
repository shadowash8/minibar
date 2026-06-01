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

#include "text.h"

#include <dirent.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include <ft2build.h>
#include FT_FREETYPE_H

#define LOG_MODULE "text"
#define LOG_ENABLE_DBG 0
#include "log.h"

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

struct text_t {
  FT_Library library;
  FT_Face face;
  glyph_cache_entry_t glyph_cache[GLYPH_CACHE_SIZE];
  int glyph_cache_count;
};

//-------------------------------------------------------------------------------------------------
// Glyph cache.
//-------------------------------------------------------------------------------------------------

static glyph_cache_entry_t* glyph_cache_get(text_t* txt, uint32_t cp) {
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

  for (int row = 0; row < e->height; ++row) {
    int py = glyph_y + row;
    if (py < 0 || py >= img->height) {
      continue;
    }

    for (int col = 0; col < e->width; ++col) {
      int px = glyph_x + col;
      if (px < 0 || px >= img->width) {
        continue;
      }

      // Get the glyph intensity value for this pixel.
      uint32_t w = e->pixels[row * e->width + col];
      if (w == 0U) {
        continue;
      }
      w += w >> 7;  // Adjust range to 0 - 256

      // Modulate the pixel value with the color alpha value.
      w = (w * (a + (a >> 7))) >> 8;

      // Blend the glyph pixel value with the pixel value in the image.
      uint8_t* pixel = &img->pixels[py * img->byte_stride + px * 4];
      uint32_t inv_w = 256U - w;
      pixel[0] = (uint8_t)(((uint32_t)pixel[0] * inv_w + r * w) >> 8);
      pixel[1] = (uint8_t)(((uint32_t)pixel[1] * inv_w + g * w) >> 8);
      pixel[2] = (uint8_t)(((uint32_t)pixel[2] * inv_w + b * w) >> 8);
      pixel[3] = 255U;
    }
  }
}

//-------------------------------------------------------------------------------------------------
// Font discovery logic.
//-------------------------------------------------------------------------------------------------

static const char* const s_font_dirs[] = {
    "/usr/share/fonts",
    "/usr/local/share/fonts",
    NULL,
};

static const char* const s_fallback_fonts[] = {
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
  for (int i = 0; s_font_dirs[i] != NULL; ++i) {
    char* path = find_font_in_dir(s_font_dirs[i], name, lib, 0);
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

text_t* text_create(const char* font_name, int font_size) {
  if (font_size < 4) {
    LOG_ERR("invalid font size");
    return NULL;
  }

  // Use a default font name if none was given.
  if (font_name == NULL) {
    font_name = s_fallback_fonts[0];
  }

  char* resolved_path = NULL;
  text_t* txt = calloc(1, sizeof(text_t));
  if (txt == NULL) {
    goto err;
  }

  if (FT_Init_FreeType(&txt->library)) {
    LOG_ERR("failed to initialize FreeType");
    goto err;
  }

  // Resolve font name to a file path.
  if (strchr(font_name, '/') != NULL) {
    resolved_path = strdup(font_name);
  } else {
    resolved_path = find_font(font_name, txt->library);

    // Fallback: try known sans-serif fonts.
    if (resolved_path == NULL) {
      for (int i = 0; s_fallback_fonts[i] != NULL; ++i) {
        resolved_path = find_font(s_fallback_fonts[i], txt->library);
        if (resolved_path != NULL) {
          LOG_WARN("font \"%s\" not found, falling back to \"%s\"", font_name, s_fallback_fonts[i]);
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
  if (FT_New_Face(txt->library, resolved_path, 0, &txt->face)) {
    LOG_ERR("failed to load font: %s (%s)", font_name, resolved_path);
    goto err;
  }

  if (FT_Set_Pixel_Sizes(txt->face, 0, font_size)) {
    LOG_ERR("failed to set pixel size %d for font: %s", font_size, font_name);
    goto err;
  }

  free(resolved_path);

  return txt;

err:
  free(resolved_path);
  if (txt != NULL) {
    if (txt->face != NULL) {
      FT_Done_Face(txt->face);
    }
    if (txt->library != NULL) {
      FT_Done_FreeType(txt->library);
    }
    free(txt);
  }
  return NULL;
}

void text_destroy(text_t* txt) {
  if (txt == NULL) {
    return;
  }
  for (int i = 0; i < txt->glyph_cache_count; ++i) {
    free(txt->glyph_cache[i].pixels);
  }
  if (txt->face != NULL) {
    FT_Done_Face(txt->face);
  }
  if (txt->library != NULL) {
    FT_Done_FreeType(txt->library);
  }
  free(txt);
}

void text_draw_string(text_t* txt,
                      image_t* img,
                      const char* str,
                      int x,
                      int y,
                      uint32_t color,
                      enum text_anchor anchor,
                      int* left,
                      int* right) {
  if (txt == NULL || img == NULL || str == NULL) {
    if (left != NULL) {
      *left = x;
    }
    if (right != NULL) {
      *right = x;
    }
    return;
  }

  // First pass: measure the total width of the string.
  const char* s = str;
  int total_width = 0;
  while (*s != '\0') {
    uint32_t cp = utf8_decode(&s);
    glyph_cache_entry_t* e = glyph_cache_get(txt, cp);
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

  // Second pass: render the string.
  uint32_t a = (color >> 0) & 255U;
  uint32_t r = (color >> 8) & 255U;
  uint32_t g = (color >> 16) & 255U;
  uint32_t b = (color >> 24) & 255U;
  int pen_x = adjusted_x;
  while (*str != '\0') {
    uint32_t cp = utf8_decode(&str);
    glyph_cache_entry_t* e = glyph_cache_get(txt, cp);
    if (e != NULL) {
      paint_glyph(img, e, pen_x, y, r, g, b, a);
      pen_x += e->advance;
    }
  }
}
