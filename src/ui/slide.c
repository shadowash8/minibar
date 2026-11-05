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

#include <ui/slide.h>

#include <base/time_utils.h>

//-------------------------------------------------------------------------------------------------
// Private.
//-------------------------------------------------------------------------------------------------

// Get the slide progress (0..1).
static float slide_progress(const slide_t* self) {
  if (self->duration_ms <= 0) {
    return 1.0F;
  }
  if (self->start_ms == 0) {
    return 0.0F;
  }
  const uint64_t elapsed = time_now_ms() - self->start_ms;
  return elapsed >= (uint64_t)self->duration_ms ? 1.0F : (float)elapsed / (float)self->duration_ms;
}

//-------------------------------------------------------------------------------------------------
// Public.
//-------------------------------------------------------------------------------------------------

void slide_init(slide_t* self, int distance, int duration_ms) {
  *self = (slide_t){.distance = distance, .duration_ms = duration_ms};
}

void slide_start(slide_t* self) {
  if (self->start_ms == 0 && self->duration_ms > 0) {
    self->start_ms = time_now_ms();
  }
}

int slide_offset(const slide_t* self) {
  // Ease out (cubic).
  const float rest = 1.0F - slide_progress(self);
  return (int)(((float)self->distance * rest * rest * rest) + 0.5F);
}

bool slide_update(slide_t* self, int* offset) {
  if (self->duration_ms <= 0 || self->start_ms == 0) {
    *offset = slide_offset(self);
    return false;
  }
  *offset = slide_offset(self);
  if (*offset == 0) {
    self->duration_ms = 0;
  }
  return true;
}
