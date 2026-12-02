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
// THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING
// BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND
// NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM,
// DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
// OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
//-------------------------------------------------------------------------------------------------

#ifndef MINIBAR_GFX_IMAGE_LOADER_H_
#define MINIBAR_GFX_IMAGE_LOADER_H_

#include <stddef.h>

#include <gfx/image.h>

/// @brief Load an image file and scale it to fit a target box.
///
/// PNG files are decoded with stb_image, converted to premultiplied pixels (see image_t), and
/// scaled once to fit inside @p target_width by @p target_height while preserving the aspect ratio.
/// The result is centered in the target box and padded with transparent pixels.
///
/// SVG files are supported when minibar is built with SVG support (meson option `svg`). They are
/// rendered directly at the target size with nanosvg, which handles shapes, paths, gradients and
/// strokes, but ignores filters, masks, clip paths, text and embedded images.
///
/// Files larger than the loader's safety limits are rejected before decoding.
///
/// @param path Path to a PNG or SVG file.
/// @param target_width Width of the returned image in pixels.
/// @param target_height Height of the returned image in pixels.
/// @returns A newly created image that the caller must destroy with image_destroy(), or NULL if
/// the file cannot be read, is not a valid image in a supported format, or exceeds the safety
/// limits.
image_t* image_load_file(const char* path, int target_width, int target_height);

#endif  // MINIBAR_GFX_IMAGE_LOADER_H_
