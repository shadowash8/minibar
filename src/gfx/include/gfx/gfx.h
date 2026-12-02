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

#ifndef MINIBAR_GFX_GFX_H_
#define MINIBAR_GFX_GFX_H_

#include <stdint.h>

#include <base/color.h>
#include <gfx/image.h>
#include <gfx/mask.h>

/// @brief Image corners, used as bit flags.
enum gfx_corner_t {
  GFX_CORNER_TOP_LEFT = 1,                                                ///< Upper left corner.
  GFX_CORNER_TOP_RIGHT = 2,                                               ///< Upper right corner.
  GFX_CORNER_BOTTOM_LEFT = 4,                                             ///< Lower left corner.
  GFX_CORNER_BOTTOM_RIGHT = 8,                                            ///< Lower right corner.
  GFX_CORNERS_TOP = GFX_CORNER_TOP_LEFT | GFX_CORNER_TOP_RIGHT,           ///< Both upper corners.
  GFX_CORNERS_BOTTOM = GFX_CORNER_BOTTOM_LEFT | GFX_CORNER_BOTTOM_RIGHT,  ///< Both lower corners.
  GFX_CORNERS_ALL = GFX_CORNERS_TOP | GFX_CORNERS_BOTTOM,                 ///< All four corners.
};

/// @brief Fill an image with a vertical gradient from top to bottom.
///
/// The pixels of the image are replaced (the colors are not blended with the image).
///
/// @param img The target image.
/// @param color1 Top color.
/// @param color2 Bottom color.
void gfx_fill_vertical_gradient(image_t* img, color_t color1, color_t color2);

/// @brief Draw a rectangle (one pixel wide border).
///
/// The color is blended with the image, as by gfx_blend_rect().
///
/// @param img The target image.
/// @param x The x coordinate of the upper left corner.
/// @param y The y coordinate of the upper left corner.
/// @param width The width of the rectangle.
/// @param height The height of the rectangle.
/// @param color The color.
void gfx_draw_rect(image_t* img, int x, int y, int width, int height, color_t color);

/// @brief Fill a rectangle with a solid color, replacing what was there.
///
/// The pixels of the rectangle are set to the color, also when the color is translucent (the
/// rectangle then becomes translucent). Use this for clearing an area, and gfx_blend_rect() for
/// drawing on top of something.
///
/// @param img The target image.
/// @param x The x coordinate of the upper left corner.
/// @param y The y coordinate of the upper left corner.
/// @param width The width of the rectangle.
/// @param height The height of the rectangle.
/// @param color The color.
void gfx_fill_rect(image_t* img, int x, int y, int width, int height, color_t color);

/// @brief Draw a filled rectangle on top of an image.
///
/// The color is composited using the "over" operator: dst = color + dst * (1 - color_alpha). An
/// opaque color covers what was there, and a translucent color lets it shine through.
///
/// @param img The target image.
/// @param x The x coordinate of the upper left corner.
/// @param y The y coordinate of the upper left corner.
/// @param width The width of the rectangle.
/// @param height The height of the rectangle.
/// @param color The color.
void gfx_blend_rect(image_t* img, int x, int y, int width, int height, color_t color);

/// @brief Draw a mask onto an image.
///
/// The color is composited on top of the image where the mask covers it: an opaque color covers
/// what was there (in proportion to the mask), and a translucent color lets it shine through.
///
/// @param img The target image.
/// @param x The x coordinate of the upper left corner.
/// @param y The y coordinate of the upper left corner.
/// @param mask The mask to draw.
/// @param color The color.
void gfx_draw_mask(image_t* img, int x, int y, const mask_t* mask, color_t color);

/// @brief Draw an image onto another image, using per-pixel alpha blending.
///
/// The source image is composited using the "over" operator: dst = src + dst * (1 - src_alpha).
/// It is drawn at its natural size; callers that need a different size should scale the image
/// once beforehand.
///
/// @param img The target image.
/// @param x The x coordinate of the upper left corner.
/// @param y The y coordinate of the upper left corner.
/// @param src The source image.
void gfx_draw_image(image_t* img, int x, int y, const image_t* src);

/// @brief Round the corners of an image by making the pixels outside of the rounded corners
/// transparent.
///
/// The edge of each rounded corner is anti-aliased. All four channels of the affected pixels are
/// scaled by the coverage, which is correct for images with premultiplied alpha. Call this after
/// all other drawing operations.
///
/// @param img The target image.
/// @param radius The corner radius in pixels. It is clamped to half the image width and height.
/// A radius less than one leaves the image unchanged.
/// @param corners The corners to round (a combination of `gfx_corner_t` flags).
void gfx_round_corners(image_t* img, int radius, unsigned corners);

#endif  // MINIBAR_GFX_GFX_H_
