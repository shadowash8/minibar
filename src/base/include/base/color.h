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

#ifndef MINIBAR_BASE_COLOR_H_
#define MINIBAR_BASE_COLOR_H_

#include <stdint.h>

/// @brief A color with premultiplied alpha.
///
/// A color is a number, with the red component in bits 31..24, green in bits 23..16, blue in bits
/// 15..8 and alpha in bits 7..0 (i.e. it reads 0xRRGGBBAA). The red, green and blue components are
/// premultiplied by alpha, so they are never greater than the alpha component. For instance, white
/// at 50% opacity is 0x80808080.
///
/// This describes the value, and is the same on all machines regardless of their byte order. It
/// is not the layout of a pixel in memory (see image_t for that): use the functions below to take
/// a color apart, rather than accessing its bytes.
///
/// All colors in the application are of this kind, with one exception: the colors that the user
/// gives in the configuration file are not premultiplied, and are converted with
/// color_from_straight() when they are loaded.
typedef uint32_t color_t;

/// @brief Make a color from its components.
/// @param r The red component (0..a).
/// @param g The green component (0..a).
/// @param b The blue component (0..a).
/// @param a The alpha component (0..255).
/// @returns the color.
static inline color_t color_make(uint32_t r, uint32_t g, uint32_t b, uint32_t a) {
  return (r << 24) | (g << 16) | (b << 8) | a;
}

/// @brief Get the (premultiplied) red component of a color.
/// @param color The color.
/// @returns the red component (0..255).
static inline uint32_t color_r(color_t color) {
  return color >> 24;
}

/// @brief Get the (premultiplied) green component of a color.
/// @param color The color.
/// @returns the green component (0..255).
static inline uint32_t color_g(color_t color) {
  return (color >> 16) & 0xffU;
}

/// @brief Get the (premultiplied) blue component of a color.
/// @param color The color.
/// @returns the blue component (0..255).
static inline uint32_t color_b(color_t color) {
  return (color >> 8) & 0xffU;
}

/// @brief Get the alpha component of a color.
/// @param color The color.
/// @returns the alpha component (0..255, where 255 is opaque).
static inline uint32_t color_a(color_t color) {
  return color & 0xffU;
}

/// @brief Convert a color without premultiplied alpha ("straight" alpha) to a color.
/// @param rgba The red, green, blue and alpha components (0xRRGGBBAA), where red, green and blue
/// are not premultiplied by alpha, e.g. 0xffffff80 for white at 50% opacity.
/// @returns the color (with premultiplied alpha).
static inline color_t color_from_straight(uint32_t rgba) {
  const uint32_t a = rgba & 0xffU;
  const uint32_t r = ((((rgba >> 24) & 0xffU) * a) + 127U) / 255U;
  const uint32_t g = ((((rgba >> 16) & 0xffU) * a) + 127U) / 255U;
  const uint32_t b = ((((rgba >> 8) & 0xffU) * a) + 127U) / 255U;
  return color_make(r, g, b, a);
}

/// @brief Calculate the mean of two colors.
/// @param color1 The first color.
/// @param color2 The second color.
/// @returns the color halfway between the two colors.
static inline color_t color_mean(color_t color1, color_t color2) {
  const uint32_t lo = (((color1 & 0x00ff00ffU) + (color2 & 0x00ff00ffU)) >> 1) & 0x00ff00ffU;
  const uint32_t hi = (((color1 & 0xff00ff00U) >> 1) + ((color2 & 0xff00ff00U) >> 1)) & 0xff00ff00U;
  return hi | lo;
}

/// @brief Scale the opacity of a color.
/// @param color The color.
/// @param weight The opacity factor, in the range 0 (fully transparent) to 256 (unchanged).
/// @returns the color with all its components scaled.
static inline color_t color_fade(color_t color, uint32_t weight) {
  const uint32_t lo = (((color & 0x00ff00ffU) * weight) >> 8) & 0x00ff00ffU;
  const uint32_t hi = (((color >> 8) & 0x00ff00ffU) * weight) & 0xff00ff00U;
  return hi | lo;
}

#endif  // MINIBAR_BASE_COLOR_H_
