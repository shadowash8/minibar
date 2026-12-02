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

#ifndef MINIBAR_TEXT_FIELD_H_
#define MINIBAR_TEXT_FIELD_H_

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <base/color.h>
#include <text/text_bidi.h>

struct image_s;
typedef struct image_s image_t;
struct text_renderer_s;
typedef struct text_renderer_s text_renderer_t;

/// @brief Geometry and style of a single-line text field.
typedef struct {
  int x;                 ///< Left edge of the field (including the border) in the target image.
  int y;                 ///< Top edge of the field (including the border) in the target image.
  int width;             ///< Field width (including the border).
  int height;            ///< Field height (including the border).
  int pad;               ///< Horizontal padding between the inner field edges and the text.
  color_t color;         ///< Text and caret color.
  color_t border_color;  ///< Color of the 1 pixel wide border around the field.
  color_t bg_color;      ///< Background color inside the border.
  bool show_caret;       ///< Draw the caret.
  enum text_direction_t dir;  ///< Text direction used to align the text and place the caret.
} text_field_style_t;

/// @brief Get the standard height of a single-line text field (including the border).
/// @param font_size The font size of the field text.
/// @returns the field height in pixels.
int text_field_height(int font_size);

/// @brief Get the standard horizontal text padding of a single-line text field.
/// @param font_size The font size of the field text.
/// @returns the padding in pixels (for text_field_style_t::pad).
int text_field_pad(int font_size);

/// @brief Draw a single-line text field: frame, background, text and caret.
///
/// The field is drawn with a 1 pixel wide border and a filled background. The text is clipped to
/// the area inside the border, and scrolled horizontally to keep the caret visible. The text is
/// aligned according to the text direction in the style (left or right).
///
/// @param txt The text renderer.
/// @param img The target image.
/// @param style The field geometry and style.
/// @param text The text to show.
/// @param caret The caret position (byte offset into @p text, at most 4 * TEXT_EDIT_MAX_BYTES).
/// @param[in,out] scroll The horizontal scroll offset in pixels (kept between calls).
void text_field_draw(text_renderer_t* txt,
                     image_t* img,
                     const text_field_style_t* style,
                     const char* text,
                     size_t caret,
                     int* scroll);

#endif  // MINIBAR_TEXT_FIELD_H_
