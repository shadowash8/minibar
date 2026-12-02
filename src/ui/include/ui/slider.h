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

#ifndef MINIBAR_SLIDER_H_
#define MINIBAR_SLIDER_H_

#include <stdint.h>

#include <base/color.h>

struct image_s;
typedef struct image_s image_t;

/// @brief The appearance of horizontal sliders (a track with a round knob) of a given height.
///
/// The object holds no slider position or value, so a single instance can be used to measure,
/// hit test and draw any number of sliders of the same height. The placement and the value of a
/// slider are passed to each call.
typedef struct slider_s slider_t;

/// @brief Create a slider object.
/// @param height The height of the sliders (pixels).
/// @returns a slider object (or NULL on failure).
slider_t* slider_create(int height);

/// @brief Destroy a slider object.
/// @param self The slider object.
void slider_destroy(slider_t* self);

/// @brief Get the minimum width of a slider.
/// @param self The slider object.
/// @returns the minimum width in pixels.
int slider_min_width(const slider_t* self);

/// @brief Map an x-coordinate to a slider value.
///
/// Positions outside of the knob travel are clamped to the nearest end.
/// @param self The slider object.
/// @param x Left edge of the slider.
/// @param width Width of the slider (at least slider_min_width()).
/// @param pointer_x The x-coordinate to map (e.g. the pointer position).
/// @param min_value The value at the left end of the slider.
/// @param max_value The value at the right end of the slider (greater than @p min_value).
/// @returns the value nearest to @p pointer_x.
int slider_value_at(const slider_t* self,
                    int x,
                    int width,
                    int pointer_x,
                    int min_value,
                    int max_value);

/// @brief Draw a slider.
/// @param self The slider object.
/// @param img The target image.
/// @param x Left edge of the slider.
/// @param y Top edge of the slider.
/// @param width Width of the slider (at least slider_min_width()).
/// @param value The current value (clamped to the range).
/// @param min_value The value at the left end of the slider.
/// @param max_value The value at the right end of the slider.
/// @param knob_color Color of the knob and the filled part of the track.
/// @param track_color Color of the unfilled part of the track.
void slider_draw(const slider_t* self,
                 image_t* img,
                 int x,
                 int y,
                 int width,
                 int value,
                 int min_value,
                 int max_value,
                 color_t knob_color,
                 color_t track_color);

#endif  // MINIBAR_SLIDER_H_
