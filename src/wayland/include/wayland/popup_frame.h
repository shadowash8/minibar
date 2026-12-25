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

#ifndef MINIBAR_WAYLAND_POPUP_FRAME_H_
#define MINIBAR_WAYLAND_POPUP_FRAME_H_

#include <stdbool.h>

#include <gfx/image.h>

struct box_shadow_s;
typedef struct box_shadow_s box_shadow_t;
struct wl_compositor;
struct wl_surface;

/// @brief The geometry of a popup surface: the popup content and the box shadow around it.
///
/// The surface (and its buffers) holds the content, surrounded by the shadow. A popup embeds a
/// frame, sets the content size (or the surface size, when the compositor decides it), draws its
/// content into popup_frame_content() and finishes the buffer with popup_frame_finish().
typedef struct {
  box_shadow_t* shadow;  ///< Shared box shadow drawer (not owned), or NULL for no shadow.
  unsigned corners;      ///< The rounded corners of the content (`gfx_corner_t` flags).
  int left;              ///< Shadow extent on the left side of the content.
  int top;               ///< Shadow extent above the content.
  int right;             ///< Shadow extent on the right side of the content.
  int bottom;            ///< Shadow extent below the content.
  int width;             ///< Content width.
  int height;            ///< Content height.
  int surface_width;     ///< Surface width (content and shadow).
  int surface_height;    ///< Surface height (content and shadow).
  int scale_120;         ///< Surface scale factor in 1/120th units (120 = 1.0x).
} popup_frame_t;

/// @brief Initialize a popup frame with an empty content.
/// @param self The frame.
/// @param shadow Shared box shadow drawer (owned by the caller, must remain valid for the lifetime
/// of the frame). May be NULL, in which case there is no shadow and no rounded corners.
/// @param corners The rounded corners of the content (a combination of `gfx_corner_t` flags).
/// The edges between two sharp corners get no shadow.
void popup_frame_init(popup_frame_t* self, box_shadow_t* shadow, unsigned corners);

/// @brief Set the surface scale factor used when mapping between buffer and logical coordinates.
/// @param self The frame.
/// @param scale_120 Scale factor in 1/120th units (120 = 1.0x).
void popup_frame_set_scale(popup_frame_t* self, int scale_120);

/// @brief Set the content size, and derive the surface size from it.
///
/// The shadow extents are updated from the current shadow configuration.
///
/// @param self The frame.
/// @param width The content width.
/// @param height The content height.
/// @returns true if the content size or the surface size changed.
bool popup_frame_set_content_size(popup_frame_t* self, int width, int height);

/// @brief Set the minimum content size in buffer pixels, aligned to an integer logical surface
/// size.
///
/// Chooses the smallest logical surface size whose scaled buffer size fits @p width and @p height
/// plus the shadow extents, and sets the frame's surface and content buffer dimensions to match it.
///
/// @param self The frame.
/// @param width Desired minimum content width in buffer pixels.
/// @param height Desired minimum content height in buffer pixels.
/// @param logical_width Receives the resulting logical surface width (may be NULL).
/// @param logical_height Receives the resulting logical surface height (may be NULL).
/// @returns true if the content size, surface size, or shadow extents changed.
bool popup_frame_set_content_size_aligned(popup_frame_t* self,
                                          int width,
                                          int height,
                                          int* logical_width,
                                          int* logical_height);

/// @brief Set the surface size (e.g. as configured by the compositor), and derive the content
/// size from it.
///
/// The shadow extents are kept. The content size is never negative.
///
/// @param self The frame.
/// @param width The surface width.
/// @param height The surface height.
void popup_frame_set_surface_size(popup_frame_t* self, int width, int height);

/// @brief Set the logical surface size (as configured by the compositor), scaling it to buffer
/// pixels and deriving the content buffer size from it.
/// @param self The frame.
/// @param logical_width The surface width in logical (surface-local) pixels.
/// @param logical_height The surface height in logical (surface-local) pixels.
void popup_frame_set_logical_surface_size(popup_frame_t* self,
                                          int logical_width,
                                          int logical_height);

/// @brief Get a view of the content area of a surface image.
/// @param self The frame.
/// @param img The surface image (sized surface_width x surface_height).
/// @returns An image that shares the pixels of the content area of @p img.
image_t popup_frame_content(const popup_frame_t* self, image_t* img);

/// @brief Finish a surface image: round the corners of the content and draw the shadow.
///
/// Call this after drawing the content. The corner radius is the one of the shadow drawer.
///
/// @param self The frame.
/// @param img The surface image (sized surface_width x surface_height).
void popup_frame_finish(const popup_frame_t* self, image_t* img);

/// @brief Set the input region of a surface to the content area (not the shadow), or to nothing.
/// @param self The frame.
/// @param compositor The compositor.
/// @param surface The surface of the popup.
/// @param accept true to take pointer input over the content, false to take no pointer input.
void popup_frame_set_input_region(const popup_frame_t* self,
                                  struct wl_compositor* compositor,
                                  struct wl_surface* surface,
                                  bool accept);

/// @brief Convert surface coordinates to content coordinates.
/// @param self The frame.
/// @param x The x coordinate, converted in place.
/// @param y The y coordinate, converted in place.
void popup_frame_to_content(const popup_frame_t* self, int* x, int* y);

#endif  // MINIBAR_WAYLAND_POPUP_FRAME_H_
