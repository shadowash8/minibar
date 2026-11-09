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

#include <stdbool.h>
#include <stdint.h>

struct image_s;
typedef struct image_s image_t;
struct text_renderer_s;
typedef struct text_renderer_s text_renderer_t;

/// @brief The geometry of a horizontal slider: a decrement arrow cell, the track and an increment
/// arrow cell.
///
/// All coordinates are in pixels, relative to the image that the slider is drawn into.
typedef struct {
  int x;        ///< Left edge of the slider (the decrement arrow cell).
  int y;        ///< Top edge of the slider.
  int width;    ///< Total width (arrows included).
  int height;   ///< Height of the slider row.
  int arrow_w;  ///< Width of each arrow cell.
  int track_x;  ///< Left edge of the knob travel (the knob center at the minimum value).
  int track_w;  ///< Length of the knob travel (knob center at the maximum = track_x + track_w).
  int knob_w;   ///< Width of the knob.
} slider_layout_t;

/// @brief The part of a slider that the pointer is over.
enum slider_part_t {
  SLIDER_PART_NONE = 0,  ///< Outside of the slider.
  SLIDER_PART_DEC,       ///< The decrement arrow cell.
  SLIDER_PART_TRACK,     ///< The track (including the knob).
  SLIDER_PART_INC,       ///< The increment arrow cell.
};

/// @brief The colors used to draw a slider.
typedef struct {
  uint32_t fg;     ///< Color of the knob, the filled part of the track and the arrows.
  uint32_t dim;    ///< Color of the unfilled part of the track (and of a disabled slider).
  uint32_t focus;  ///< Highlight color of the hovered arrow cell.
} slider_colors_t;

/// @brief Get the minimum width of a slider (arrows included) for a given row height.
/// @param height The height of the slider row.
/// @returns the minimum width in pixels.
int slider_min_width(int height);

/// @brief Compute the geometry of a slider that fills the given rectangle.
/// @param x Left edge.
/// @param y Top edge.
/// @param width Total width (at least slider_min_width(height)).
/// @param height Row height.
/// @returns the slider layout.
slider_layout_t slider_layout(int x, int y, int width, int height);

/// @brief Map an x-coordinate to a slider value.
///
/// Positions outside of the track are clamped to the nearest end.
/// @param layout The slider layout.
/// @param x The x-coordinate (e.g. the pointer position).
/// @param min_value The value at the left end of the track.
/// @param max_value The value at the right end of the track (greater than @p min_value).
/// @returns the value nearest to @p x.
int slider_value_at(const slider_layout_t* layout, int x, int min_value, int max_value);

/// @brief Determine which part of a slider a position is over.
/// @param layout The slider layout.
/// @param x The x-coordinate.
/// @param y The y-coordinate.
/// @returns the slider part, or SLIDER_PART_NONE if the position is outside of the slider.
enum slider_part_t slider_hit_test(const slider_layout_t* layout, int x, int y);

/// @brief Draw a slider.
/// @param img The target image.
/// @param txt The text renderer (for the arrow glyphs).
/// @param layout The slider layout.
/// @param value The current value (clamped to the range).
/// @param min_value The value at the left end of the track.
/// @param max_value The value at the right end of the track.
/// @param hovered The part under the pointer (highlights the arrow cells), or SLIDER_PART_NONE.
/// @param enabled False to draw the slider dimmed (no highlight).
/// @param colors The colors to use.
void slider_draw(image_t* img,
                 text_renderer_t* txt,
                 const slider_layout_t* layout,
                 int value,
                 int min_value,
                 int max_value,
                 enum slider_part_t hovered,
                 bool enabled,
                 const slider_colors_t* colors);

#endif  // MINIBAR_SLIDER_H_
