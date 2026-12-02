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

#ifndef MINIBAR_GFX_IMAGE_H_
#define MINIBAR_GFX_IMAGE_H_

#include <stdbool.h>
#include <stdint.h>

/// @brief A 2D pixel buffer.
///
/// A pixel is four bytes in memory, in the order blue, green, red, alpha. The color components are
/// premultiplied by alpha. This is the layout of the Wayland ARGB8888 buffer format, so an image
/// can be drawn directly into a buffer that is shared with the compositor.
///
/// Note that this is a sequence of bytes and not a number, as opposed to a color_t.
typedef struct image_s {
  int width;              ///< Width in pixels.
  int height;             ///< Height in pixels.
  int byte_stride;        ///< Number of bytes per row.
  uint8_t* pixels;        ///< Pointer to the pixel data (see above).
  bool pixels_are_owned;  ///< Internal: whether this object owns the pixel buffer.
} image_t;

/// @brief Create an image backed by an existing memory region.
/// @param width Width in pixels.
/// @param height Height in pixels.
/// @param mem Optional pointer to the pixel memory (owned by the caller). If NULL, memory will be
/// allocated and owned by the image object.
/// @param byte_stride Number of bytes per row.
/// @returns A pointer to the new image, or NULL on failure.
image_t* image_create(int width, int height, void* mem, int byte_stride);

/// @brief Destroy an image and frees associated resources.
/// @param self The image to destroy.
void image_destroy(image_t* self);

/// @brief Get a view of a rectangular part of an image.
///
/// The view shares the pixels of the image, so drawing to the view draws to the image, clipped to
/// the rectangle and with coordinates relative to its upper left corner. The view does not own
/// anything: it must not be used after the image has been destroyed, and it must not be passed to
/// image_destroy().
///
/// @param img The image.
/// @param x The x coordinate of the upper left corner of the rectangle.
/// @param y The y coordinate of the upper left corner of the rectangle.
/// @param width The width of the rectangle.
/// @param height The height of the rectangle.
/// @returns the view. The rectangle is clipped to the image, and the view is empty (its width and
/// height are zero) if nothing remains.
image_t image_view(const image_t* img, int x, int y, int width, int height);

#endif  // MINIBAR_GFX_IMAGE_H_
