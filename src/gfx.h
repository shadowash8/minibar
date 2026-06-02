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

#ifndef MINIBAR_GFX_H_
#define MINIBAR_GFX_H_

#include <stdint.h>

#include "image.h"

/// @brief Fill an image with a vertical gradient from top to bottom.
/// @param img The target image.
/// @param color1 Top color in RGBA8888 format.
/// @param color2 Bottom color in RGBA8888 format.
void gfx_fill_vertical_gradient(image_t* img, uint32_t color1, uint32_t color2);

/// @brief Draw a rectangle (one pixel wide border).
/// @param x The x coordinate of the upper left corner.
/// @param y The y coordinate of the upper left corner.
/// @param width The width of the rectangle.
/// @param height The height of the rectangle.
/// @param color The color in RGBA8888 format.
void gfx_draw_rect(image_t* img, int x, int y, int width, int height, uint32_t color);

/// @brief Fill a rectangle with a solid color.
/// @param x The x coordinate of the upper left corner.
/// @param y The y coordinate of the upper left corner.
/// @param width The width of the rectangle.
/// @param height The height of the rectangle.
/// @param color The color in RGBA8888 format.
void gfx_fill_rect(image_t* img, int x, int y, int width, int height, uint32_t color);

#endif  // MINIBAR_GFX_H_
