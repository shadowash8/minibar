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

#ifndef MINIBAR_SLIDE_H_
#define MINIBAR_SLIDE_H_

#include <stdbool.h>
#include <stdint.h>

/// @brief An "ease into" slide animation of a coordinate into its target position.
///
/// The slide produces an offset (in pixels) from the target position, which starts at the slide
/// distance and eases out to zero. A zero-initialized slide is inactive and has a zero offset.
typedef struct {
  uint64_t start_ms;  ///< Start time (0 if not started yet).
  int duration_ms;    ///< Duration of the slide (0 when the slide is done or inactive).
  int distance;       ///< Initial offset from the target position.
} slide_t;

/// @brief Prepare a slide. The offset is @p distance until the slide is started.
/// @param self The slide.
/// @param distance The initial offset from the target position.
/// @param duration_ms The duration of the slide in milliseconds.
void slide_init(slide_t* self, int distance, int duration_ms);

/// @brief Start a prepared slide (does nothing if it has already been started).
/// @param self The slide.
void slide_start(slide_t* self);

/// @brief Get the current offset from the target position.
/// @param self The slide.
/// @returns the offset in pixels.
int slide_offset(const slide_t* self);

/// @brief Advance a started slide.
///
/// Returns true while the slide is running, and once more when it is done (with a zero offset), so
/// that the caller can move the surface into its target position.
/// @param self The slide.
/// @param[out] offset The current offset from the target position.
/// @returns true if the caller should move the surface to @p offset.
bool slide_update(slide_t* self, int* offset);

#endif  // MINIBAR_SLIDE_H_
