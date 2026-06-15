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

#ifndef MINIBAR_GFX_ICON_H_
#define MINIBAR_GFX_ICON_H_

#include <stdint.h>

/// @brief An 8-bit gray scale image with packed rows (no padding).
typedef struct {
  int width;        ///< Icon width.
  int height;       ///< Icon height.
  uint8_t* pixels;  ///< Pointer to pixel data (gray8 format).
} icon_t;

/// @brief Crate an icon object.
/// @param width Width of the icon (pixels).
/// @param height Height of the icon (pixels).
/// @returns an icon (or NULL on failure).
icon_t* icon_create(int width, int height);

/// @brief Destroy an icon object.
/// @param self The icon object.
void icon_destroy(icon_t* self);

/// @brief Initialize an icon object with caller owned memory.
///
/// Initialize an existing (but uninitialized) icon object. Both the icon object memory and the
/// pixel memory is owned by the caller. Do NOT call `icon_destroy()` for icons initialized with
/// this function.
///
/// The pixel memory must be at least `width * height` bytes, and follow the same alignment rules as
/// the `icon_create()` function (i.e. rows must be packed, without any padding).
///
/// @param self The icon object to initialize.
/// @param pixels Pointer to pixel data (gray8 format).
/// @param width Width of the icon (pixels).
/// @param height Height of the icon (pixels).
/// @returns an icon (or NULL on failure).
static inline void icon_wrap_memory(icon_t* self, uint8_t* pixels, int width, int height) {
  self->width = width;
  self->height = height;
  self->pixels = pixels;
}

#endif  // MINIBAR_GFX_ICON_H_
