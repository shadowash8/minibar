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

#ifndef MINIBAR_BAR_H_
#define MINIBAR_BAR_H_

#include <stdbool.h>

#include "config.h"
#include "gfx/image.h"

enum mouse_button_t {
  MOUSE_BTN_LEFT = 0,
  MOUSE_BTN_RIGHT = 1,
  MOUSE_BTN_MIDDLE = 2,
  MOUSE_BTN_OTHER = 3,
};

struct bar_s;
typedef struct bar_s bar_t;

/// @brief Create a new bar instance from the given configuration.
/// @param cfg Application configuration.
/// @returns A pointer to the new bar, or NULL on failure.
bar_t* bar_create(const config_t* cfg);

/// @brief Destroy a bar instance and frees all associated resources.
/// @param self The bar to destroy.
void bar_destroy(bar_t* self);

/// @brief Return the unscaled height of the bar in pixels.
/// @param self The bar instance.
/// @returns The bar height in pixels, before output scaling is applied.
int bar_unscaled_height(bar_t* self);

/// @brief Check if we're animating/focused.
///
/// The purpose of this method is to prevent frame rate throttling so that interactive and animated
/// UI elements are responsive.
/// @returns true if the bar may need to be repainted at full frame rate.
bool bar_is_animating(bar_t* self);

/// @brief Check whether any widget state has changed and a redraw is needed.
///
/// Updates internal widget state and detects dimension/scale changes.
///
/// @param self The bar instance.
/// @param width Current output width in pixels.
/// @param height Current output height in pixels.
/// @param scale Current output scale factor.
/// @returns true if a redraw is needed.
bool bar_check_dirty(bar_t* self, int width, int height, int scale);

/// @brief Draw the bar into an image. Only call after bar_check_dirty() returned true.
/// @param self The bar instance.
/// @param img The target image to draw into.
void bar_draw(bar_t* self, image_t* img);

/// @brief Called when the pointer enters the bar surface.
/// @param self The bar instance.
void bar_pointer_enter(bar_t* self);

/// @brief Called when the pointer leaves the bar surface.
/// @param self The bar instance.
void bar_pointer_leave(bar_t* self);

/// @brief Called when the pointer moves over the bar surface.
/// @param self The bar instance.
/// @param x Pointer x-coordinate relative to the surface.
/// @param y Pointer y-coordinate relative to the surface.
void bar_pointer_move(bar_t* self, int x, int y);

/// @brief Called when a mouse button is pressed or released on the bar surface.
/// @param self The bar instance.
/// @param button The mouse button id.
/// @param press true for press, false for release.
void bar_pointer_click(bar_t* self, enum mouse_button_t button, bool press);

#endif  // MINIBAR_BAR_H_
