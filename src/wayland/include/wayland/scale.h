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

#ifndef MINIBAR_WAYLAND_SCALE_H_
#define MINIBAR_WAYLAND_SCALE_H_

#include <stdint.h>

/// @brief Scale factor denominator used by wp_fractional_scale_v1 (120 = 1.0x).
#define WAYLAND_SCALE_UNIT 120

/// @brief Normalize a scale factor in 1/120th units (falls back to 1.0x if non-positive).
/// @param scale_120 Scale factor in 1/120th units.
/// @returns Normalized positive scale factor in 1/120th units.
int wayland_scale_normalize(int scale_120);

/// @brief Convert an integer Wayland output scale factor to 1/120th units.
/// @param factor Integer scale factor (e.g. from wl_output::scale).
/// @returns Scale factor in 1/120th units (1.0x if @p factor <= 0).
int wayland_scale_from_integer(int factor);

/// @brief Convert a Wayland fixed-point scale (24.8, e.g. from zwlr_output_head_v1::scale) to
/// 1/120th units.
/// @param fixed_scale Wayland 24.8 fixed-point scale value.
/// @returns Scale factor in 1/120th units (1.0x if @p fixed_scale <= 0).
int wayland_scale_from_fixed(int32_t fixed_scale);

/// @brief Convert a logical (surface-local) coordinate or size to buffer pixels.
///
/// Rounds halfway away from zero to match the wp_fractional_scale_v1 specification.
/// @param logical Coordinate or size in surface-local pixels.
/// @param scale_120 Scale factor in 1/120th units.
/// @returns Coordinate or size in buffer pixels.
int wayland_scale_to_buffer(int logical, int scale_120);

/// @brief Convert a buffer pixel coordinate or size to logical (surface-local) pixels.
/// @param buffer Coordinate or size in buffer pixels.
/// @param scale_120 Scale factor in 1/120th units.
/// @returns Coordinate or size in surface-local pixels (rounded to nearest).
int wayland_scale_to_logical(int buffer, int scale_120);

/// @brief Choose the smallest logical surface dimension whose scaled buffer size is at least
/// @p buffer_size pixels.
/// @param buffer_size Desired size in buffer pixels.
/// @param scale_120 Scale factor in 1/120th units.
/// @returns Logical surface size (>= 1 when @p buffer_size > 0, or 0 when @p buffer_size <= 0).
int wayland_scale_surface_size_to_logical(int buffer_size, int scale_120);

/// @brief Convert a fractional logical (surface-local) coordinate to buffer pixels.
/// @param logical Coordinate in surface-local pixels (e.g. from wl_fixed_to_double).
/// @param scale_120 Scale factor in 1/120th units.
/// @returns Coordinate in buffer pixels (rounded to nearest).
int wayland_scale_double_to_buffer(double logical, int scale_120);

#endif  // MINIBAR_WAYLAND_SCALE_H_
