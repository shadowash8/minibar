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

#include <gfx/image.h>
#include <gfx/mask.h>

/// @brief Calculate the mean of two colors.
/// @param color1 The first color.
/// @param color2 The second color.
/// @returns the component wise mean value of the two colors.
static inline uint32_t gfx_mean_color(uint32_t color1, uint32_t color2) {
  uint32_t lo = (((color1 & 0x00ff00ffU) + (color2 & 0x00ff00ffU)) >> 1) & 0x00ff00ffU;
  uint32_t hi = (((color1 & 0xff00ff00U) >> 1) + ((color2 & 0xff00ff00U) >> 1)) & 0xff00ff00U;
  return hi | lo;
}

/// @brief Calculate the product of two colors.
/// @param color1 The first color.
/// @param color2 The second color.
/// @returns the component wise multiplication of the two colors.
static inline uint32_t gfx_mult_colors(uint32_t color1, uint32_t color2) {
  uint32_t c1 = (((color1 & 0x000000ffU) * (color2 & 0x000000ffU)) >> 8) & 0x000000ffU;
  uint32_t c2 = (((color1 & 0x0000ff00U) * (color2 & 0x0000ff00U)) >> 16) & 0x0000ff00U;
  uint32_t c3 = (((color1 & 0x00ff0000U) >> 16) * ((color2 & 0x00ff0000U) >> 8)) & 0x00ff0000U;
  uint32_t c4 = (((color1 & 0xff000000U) >> 24) * ((color2 & 0xff000000U) >> 8)) & 0xff000000U;
  return c1 | c2 | c3 | c4;
}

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
/// @param img The target image.
/// @param color1 Top color (in RGBA8888 format).
/// @param color2 Bottom color (in RGBA8888 format).
void gfx_fill_vertical_gradient(image_t* img, uint32_t color1, uint32_t color2);

/// @brief Draw a rectangle (one pixel wide border).
/// @param img The target image.
/// @param x The x coordinate of the upper left corner.
/// @param y The y coordinate of the upper left corner.
/// @param width The width of the rectangle.
/// @param height The height of the rectangle.
/// @param color The color (in RGBA8888 format).
void gfx_draw_rect(image_t* img, int x, int y, int width, int height, uint32_t color);

/// @brief Fill a rectangle with a solid color.
/// @param img The target image.
/// @param x The x coordinate of the upper left corner.
/// @param y The y coordinate of the upper left corner.
/// @param width The width of the rectangle.
/// @param height The height of the rectangle.
/// @param color The color (in RGBA8888 format).
void gfx_fill_rect(image_t* img, int x, int y, int width, int height, uint32_t color);

/// @brief Draw a mask onto an image.
/// @param img The target image.
/// @param x The x coordinate of the upper left corner.
/// @param y The y coordinate of the upper left corner.
/// @param mask The mask to draw.
/// @param color The color (in RGBA8888 format).
void gfx_draw_mask(image_t* img, int x, int y, const mask_t* mask, uint32_t color);

/// @brief Draw an image onto another image, using per-pixel alpha blending.
///
/// Both images use B8G8R8A8 pixel memory, and the source image must use premultiplied alpha (as
/// produced by the image loader and the image resampler). The source is composited using the
/// "over" operator: dst = src + dst * (1 - src_alpha). The source image is drawn at its natural
/// size; callers that need a different size should scale the image once beforehand.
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
