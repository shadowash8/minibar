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

#ifndef MINIBAR_GFX_BOX_SHADOW_H_
#define MINIBAR_GFX_BOX_SHADOW_H_

#include <stdbool.h>
#include <stdint.h>

#include <gfx/image.h>

/// @brief A box shadow drawer.
///
/// Holds the shadow parameters (size, corner radius and color), so that all the users of the same
/// kind of shadow can share one instance (and the state that is derived from the parameters).
typedef struct box_shadow_s box_shadow_t;

/// @brief Create a box shadow drawer.
///
/// The shadow size is zero (i.e. there is no shadow) until box_shadow_configure() is called.
///
/// @return A new box shadow drawer, or NULL on failure.
box_shadow_t* box_shadow_create(void);

/// @brief Destroy a box shadow drawer.
/// @param self The box shadow drawer (may be NULL).
void box_shadow_destroy(box_shadow_t* self);

/// @brief Set the shadow parameters.
///
/// This is cheap when the parameters have not changed.
///
/// @param self The box shadow drawer.
/// @param size The shadow size in pixels. Negative values are treated as zero.
/// @param corner_radius The corner radius of the content in pixels. Negative values are treated as
/// zero. When drawing, it is clamped to half the content width and height.
/// @param color The shadow color (in RGBA8888 format, not premultiplied).
void box_shadow_configure(box_shadow_t* self, int size, int corner_radius, uint32_t color);

/// @brief Get the corner radius of the content.
/// @param self The box shadow drawer (may be NULL).
/// @returns The corner radius in pixels, as set by box_shadow_configure(), or zero if @p self is
/// NULL.
int box_shadow_corner_radius(const box_shadow_t* self);

/// @brief Get the number of pixels needed around a rectangle for its box shadow.
///
/// The left and right sides always get the shadow size. The top side gets the shadow size only if
/// its corners are rounded, and the bottom side gets the shadow size only if its corners are
/// rounded. This lets a popup that attaches to the bar omit the shadow on that edge.
///
/// All extents are zero if @p self is NULL.
///
/// @param self The box shadow drawer.
/// @param corners The rounded corners of the rectangle (a combination of `gfx_corner_t` flags).
/// @param left Output for the extent on the left side.
/// @param right Output for the extent on the right side.
/// @param top Output for the extent on the top side.
/// @param bottom Output for the extent on the bottom side.
void box_shadow_extents(const box_shadow_t* self,
                        unsigned corners,
                        int* left,
                        int* right,
                        int* top,
                        int* bottom);

/// @brief Draw a box shadow around the content of an image.
///
/// The image must be sized to contain the content and its shadow, as described by
/// box_shadow_extents(). The content rectangle is derived from the image size, @p corners and
/// the shadow size. Use image_view() to draw a shadow around a sub-rectangle of a larger image.
///
/// The shadow falls off with the distance from the edge of the content, following its rounded
/// corners: from the shadow color for the pixels next to the edge, to fully transparent one pixel
/// beyond the outer edge of the shadow.
///
/// Call this after drawing the content and rounding its corners (see gfx_round_corners()). The
/// pixels outside of the content rectangle are replaced by the shadow. The shadow is never drawn
/// behind the content (which may be semi-transparent): inside the content rectangle, the shadow is
/// only added to the part of the pixels that gfx_round_corners() cut off, i.e. to the pixels
/// outside of the rounded corners and to their anti-aliased edge pixels.
///
/// @param self The box shadow drawer.
/// @param img The target image.
/// @param corners The rounded corners of the content (a combination of `gfx_corner_t` flags).
void box_shadow_draw(box_shadow_t* self, image_t* img, unsigned corners);

/// @brief Draw the shadow that a straight edge casts, e.g. the edge of the bar.
///
/// Every row of the image is filled with the shadow at the distance of that row from the edge,
/// with the same falloff as box_shadow_draw(). The image is typically as high as the shadow size,
/// and may be as narrow as one pixel (and be stretched to its full width when shown). The corner
/// radius is not used.
///
/// @param self The box shadow drawer.
/// @param img The target image (all of its pixels are replaced).
/// @param down true if the edge is above the image (the shadow fades out downwards), false if the
/// edge is below the image (the shadow fades out upwards).
void box_shadow_draw_edge(const box_shadow_t* self, image_t* img, bool down);

#endif  // MINIBAR_GFX_BOX_SHADOW_H_
