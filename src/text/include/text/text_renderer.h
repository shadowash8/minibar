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

#ifndef MINIBAR_GFX_TEXT_RENDERER_H_
#define MINIBAR_GFX_TEXT_RENDERER_H_

#include <stdint.h>

#include <gfx/image.h>

typedef struct text_renderer_s text_renderer_t;

/// @brief Horizontal anchor for text rendering.
enum text_anchor_t {
  TEXT_ANCHOR_LEFT,    ///< Align text to the left of x.
  TEXT_ANCHOR_RIGHT,   ///< Align text to the right of x.
  TEXT_ANCHOR_CENTER,  ///< Center text around x.
};

/// @brief Release resources held by the text renderer factory (cached font lookups).
///
/// This may be called at any time, e.g. when the configuration is reloaded: text renderers that
/// are created afterwards search for their fonts again, so that newly installed fonts are found.
void text_renderer_deinit(void);

/// @brief Create a text renderer for the given font.
///
/// The font is specified as a prioritized list of items separated by '|', for example
/// "DejaVu Sans:bold:italic:120% | sans". Each item is a family name, a font file path or a
/// generic alias ("sans", "serif" or "monospace"), followed by optional ':' separated attributes:
/// "bold"/"italic"/"oblique", a weight name, or an integer percentage scale. Attributes are
/// case-insensitive and may be given in any order. An empty or NULL specification is equivalent to
/// "sans". See doc/config.md for the full syntax.
/// @param font_name Font specification, or NULL for the default font.
/// @param font_size Nominal font size in pixels, before per-item scaling.
/// @returns A pointer to the new text renderer, or NULL on failure.
text_renderer_t* text_renderer_create(const char* font_name, int font_size);

/// @brief Destroy a text renderer and frees all associated resources.
/// @param self The text renderer to destroy.
void text_renderer_destroy(text_renderer_t* self);

/// @brief Render a string into an image.
/// @param self The text renderer.
/// @param img The target image.
/// @param str The string to render.
/// @param x The x anchor position.
/// @param y The y baseline position.
/// @param color The text color in RGBA8888 format.
/// @param anchor Horizontal alignment relative to x.
/// @param dir Text direction (LTR or RTL).
/// @param[out] left Set to the leftmost x coordinate of the rendered text.
/// @param[out] right Set to the rightmost x coordinate of the rendered text.
void text_renderer_draw_string(text_renderer_t* self,
                               image_t* img,
                               const char* str,
                               int x,
                               int y,
                               uint32_t color,
                               enum text_anchor_t anchor,
                               int* left,
                               int* right);

/// @brief Measure the width of a string without drawing.
/// @param self The text renderer.
/// @param str The string to measure.
/// @returns The total advance width of the string in pixels.
int text_renderer_measure_string(text_renderer_t* self, const char* str);

/// @brief Return the font size of the text renderer.
/// @param self The text renderer.
/// @returns The effective (scaled) font size in pixels.
int text_renderer_font_size(text_renderer_t* self);

#endif  // MINIBAR_GFX_TEXT_RENDERER_H_
