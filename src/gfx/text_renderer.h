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

#include "image.h"

typedef struct text_renderer_s text_renderer_t;

/// @brief Horizontal anchor for text rendering.
enum text_anchor_t {
  TEXT_ANCHOR_LEFT,    ///< Align text to the left of x.
  TEXT_ANCHOR_RIGHT,   ///< Align text to the right of x.
  TEXT_ANCHOR_CENTER,  ///< Center text around x.
};

/// @brief Text direction for rendering.
enum text_direction_t {
  TEXT_DIR_LTR,  ///< Left-to-right (e.g. Latin, CJK).
  TEXT_DIR_RTL,  ///< Right-to-left (e.g. Arabic, Hebrew).
};

/// @brief Release resources held by the text renderer factory.
void text_renderer_deinit(void);

/// @brief Create a text renderer for the given font.
/// @param font_name Font name or file path.
/// @param font_size Font size in points.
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
                               enum text_direction_t dir,
                               int* left,
                               int* right);

/// @brief Check whether a string starts with a right-to-left script character.
/// @param self The text renderer.
/// @param str The string to check.
/// @returns true if the first non-whitespace codepoint is in an RTL script range.
bool text_renderer_is_rtl(text_renderer_t* self, const char* str);

/// @brief Measure the width of a string without drawing.
/// @param self The text renderer.
/// @param str The string to measure.
/// @returns The total advance width of the string in pixels.
int text_renderer_measure_string(text_renderer_t* self, const char* str);

/// @brief Return the font size of the text renderer.
/// @param self The text renderer.
/// @returns The font size in points.
int text_renderer_font_size(text_renderer_t* self);

#endif  // MINIBAR_GFX_TEXT_RENDERER_H_
