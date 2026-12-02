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

#ifndef MINIBAR_GFX_IMAGE_RESAMPLE_H_
#define MINIBAR_GFX_IMAGE_RESAMPLE_H_

#include <gfx/image.h>

/// @brief Resample the image to a new size using suitable filtering.
///
/// The source and result use premultiplied pixels (see image_t). The source is scaled to fit inside
/// the requested box while preserving the aspect ratio. The result is centered in the box and
/// padded with transparent pixels.
///
/// @param self The image to resample.
/// @param target_width The new width.
/// @param target_height The new height.
/// @returns a new image of the requested size.
image_t* image_resample(const image_t* self, int target_width, int target_height);

#endif  // MINIBAR_GFX_IMAGE_RESAMPLE_H_
