//-------------------------------------------------------------------------------------------------
// Copyright (c) 2020-2025 Daniel Eklöf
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

#ifndef MINIBAR_APP_BAR_SHADOW_H_
#define MINIBAR_APP_BAR_SHADOW_H_

#include <stdint.h>

#include <base/color.h>
#include <config/config.h>

struct wl_compositor;
struct wl_output;
struct wl_shm;
struct wl_surface;
struct wp_viewporter;
struct zwlr_layer_shell_v1;

/// @brief The shadow that the bar casts on the desktop.
///
/// A layer surface in the bottom layer (below all windows, but above the wallpaper) along the inner
/// edge of the bar. It reserves no space, so the compositor places it next to the exclusive zone
/// of the bar. It takes no input, and is only redrawn when its parameters change.
typedef struct bar_shadow_s bar_shadow_t;

/// @brief Create a bar shadow.
///
/// Nothing is shown until bar_shadow_update() is called.
///
/// @param compositor The compositor.
/// @param layer_shell The layer shell.
/// @param viewporter The viewporter (the shadow is drawn as a one pixel wide buffer that is
/// stretched to the width of the output).
/// @param shm The shared memory interface.
/// @param output The output of the bar.
/// @returns A new bar shadow, or NULL on failure.
bar_shadow_t* bar_shadow_create(struct wl_compositor* compositor,
                                struct zwlr_layer_shell_v1* layer_shell,
                                struct wp_viewporter* viewporter,
                                struct wl_shm* shm,
                                struct wl_output* output);

/// @brief Destroy a bar shadow.
/// @param self The bar shadow (may be NULL).
void bar_shadow_destroy(bar_shadow_t* self);

/// @brief Set the shadow parameters.
///
/// This is cheap when the parameters have not changed, so it can be called on every iteration of
/// the main loop.
///
/// @param self The bar shadow.
/// @param position The edge of the output that the bar is placed at.
/// @param size The shadow size in logical pixels (> 0).
/// @param scale_120 Output scale factor in 1/120th units (120 = 1.0x).
/// @param color The shadow color.
void bar_shadow_update(bar_shadow_t* self,
                       enum bar_position_t position,
                       int size,
                       int scale_120,
                       color_t color);

#endif  // MINIBAR_APP_BAR_SHADOW_H_
