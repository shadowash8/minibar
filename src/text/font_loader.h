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

#ifndef MINIBAR_TEXT_FONT_LOADER_H_
#define MINIBAR_TEXT_FONT_LOADER_H_

#include <stdbool.h>

#include <ft2build.h>
#include FT_FREETYPE_H

/// @brief A font face selected by a font specification.
typedef struct {
  FT_Face face;           ///< The opened face. Owned by the caller (release with FT_Done_Face()).
  int scale;              ///< Scale in percent, to be applied to the nominal font size.
  bool synthetic_bold;    ///< The requested weight is heavier than the face: embolden the glyphs.
  bool synthetic_italic;  ///< An italic style was requested but the face is upright.
} font_loader_font_t;

/// @brief Release resources held by the font loader (the cache of resolved font specifications).
///
/// This may be called at any time to make the next font_loader_load() search for fonts again, e.g.
/// to pick up newly installed fonts.
void font_loader_deinit(void);

/// @brief Parse a font specification, find the best matching installed font and open it.
///
/// The items of the specification are tried in priority order. If none of them can be loaded, the
/// default sans-serif fonts are tried as a last resort. See text_renderer_create() and
/// doc/config.md for the font specification syntax.
/// @param library The FreeType library to open the face with.
/// @param font_spec Font specification, or NULL for the default font.
/// @param[out] font The selected font. Only valid if the function returns true.
/// @returns true if a font face was opened, otherwise false.
bool font_loader_load(FT_Library library, const char* font_spec, font_loader_font_t* font);

#endif  // MINIBAR_TEXT_FONT_LOADER_H_
