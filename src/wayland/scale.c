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

#include <wayland/scale.h>

#include <stdint.h>

int wayland_scale_normalize(int scale_120) {
  return scale_120 > 0 ? scale_120 : WAYLAND_SCALE_UNIT;
}

int wayland_scale_from_integer(int factor) {
  return factor > 0 ? factor * WAYLAND_SCALE_UNIT : WAYLAND_SCALE_UNIT;
}

int wayland_scale_from_fixed(int32_t fixed_scale) {
  if (fixed_scale <= 0) {
    return WAYLAND_SCALE_UNIT;
  }
  const int64_t scaled = (((int64_t)fixed_scale * WAYLAND_SCALE_UNIT) + 128) / 256;
  return scaled > 0 ? (int)scaled : WAYLAND_SCALE_UNIT;
}

int wayland_scale_to_buffer(int logical, int scale_120) {
  const int s = wayland_scale_normalize(scale_120);
  const int64_t scaled = (int64_t)logical * s;
  if (scaled >= 0) {
    return (int)((scaled + (WAYLAND_SCALE_UNIT / 2)) / WAYLAND_SCALE_UNIT);
  }
  return -(int)((-scaled + (WAYLAND_SCALE_UNIT / 2)) / WAYLAND_SCALE_UNIT);
}

int wayland_scale_to_logical(int buffer, int scale_120) {
  const int s = wayland_scale_normalize(scale_120);
  const int64_t scaled = (int64_t)buffer * WAYLAND_SCALE_UNIT;
  if (scaled >= 0) {
    return (int)((scaled + (s / 2)) / s);
  }
  return -(int)((-scaled + (s / 2)) / s);
}

int wayland_scale_surface_size_to_logical(int buffer_size, int scale_120) {
  if (buffer_size <= 0) {
    return 0;
  }
  const int s = wayland_scale_normalize(scale_120);
  const int64_t num =
      ((int64_t)buffer_size * WAYLAND_SCALE_UNIT) - (WAYLAND_SCALE_UNIT / 2) + s - 1;
  if (num <= 0) {
    return 1;
  }
  const int logical = (int)(num / s);
  return logical > 1 ? logical : 1;
}

int wayland_scale_double_to_buffer(double logical, int scale_120) {
  const int s = wayland_scale_normalize(scale_120);
  const double scaled = logical * ((double)s / (double)WAYLAND_SCALE_UNIT);
  if (scaled >= 0.0) {
    return (int)(scaled + 0.5);
  }
  return -(int)(-scaled + 0.5);
}
