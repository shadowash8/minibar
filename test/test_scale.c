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

#include <minitest.h>

TEST_MAIN("wayland scale") {
  TEST_CASE("scale normalization and conversions from integer and fixed point") {
    CHECK_EQ_INT(wayland_scale_normalize(180), 180);
    CHECK_EQ_INT(wayland_scale_normalize(0), 120);
    CHECK_EQ_INT(wayland_scale_normalize(-120), 120);

    CHECK_EQ_INT(wayland_scale_from_integer(1), 120);
    CHECK_EQ_INT(wayland_scale_from_integer(2), 240);
    CHECK_EQ_INT(wayland_scale_from_integer(0), 120);

    // Wayland 24.8 fixed point: 1.5 = 384, 1.25 = 320, 1.75 = 448, 2.0 = 512.
    CHECK_EQ_INT(wayland_scale_from_fixed(384), 180);
    CHECK_EQ_INT(wayland_scale_from_fixed(320), 150);
    CHECK_EQ_INT(wayland_scale_from_fixed(448), 210);
    CHECK_EQ_INT(wayland_scale_from_fixed(512), 240);
    CHECK_EQ_INT(wayland_scale_from_fixed(0), 120);
    CHECK_EQ_INT(wayland_scale_from_fixed(-256), 120);
  }

  TEST_CASE("logical and buffer conversion for integer and fractional scales") {
    // 1.5x scale (180/120).
    CHECK_EQ_INT(wayland_scale_to_buffer(32, 180), 48);
    CHECK_EQ_INT(wayland_scale_to_buffer(11, 180), 17);
    CHECK_EQ_INT(wayland_scale_to_buffer(-11, 180), -17);
    CHECK_EQ_INT(wayland_scale_to_logical(48, 180), 32);
    CHECK_EQ_INT(wayland_scale_to_logical(17, 180), 11);
    CHECK_EQ_INT(wayland_scale_to_logical(-17, 180), -11);

    // 2.0x scale (240/120).
    CHECK_EQ_INT(wayland_scale_to_buffer(32, 240), 64);
    CHECK_EQ_INT(wayland_scale_to_logical(64, 240), 32);

    // 1.25x scale (150/120).
    CHECK_EQ_INT(wayland_scale_to_buffer(32, 150), 40);
    CHECK_EQ_INT(wayland_scale_to_logical(40, 150), 32);
  }

  TEST_CASE("surface size alignment guarantees at least buffer_size pixels") {
    CHECK_EQ_INT(wayland_scale_surface_size_to_logical(0, 180), 0);
    CHECK_EQ_INT(wayland_scale_surface_size_to_logical(-5, 180), 0);

    const int scales[] = {120, 150, 180, 210, 240};
    const int sizes[] = {1, 2, 3, 4, 17, 300, 301, 302, 303};
    for (size_t si = 0; si < sizeof(scales) / sizeof(scales[0]); ++si) {
      const int s = scales[si];
      for (size_t wi = 0; wi < sizeof(sizes) / sizeof(sizes[0]); ++wi) {
        const int want = sizes[wi];
        const int logical = wayland_scale_surface_size_to_logical(want, s);
        CHECK(logical >= 1);
        CHECK(wayland_scale_to_buffer(logical, s) >= want);
        if (logical > 1) {
          CHECK(wayland_scale_to_buffer(logical - 1, s) < want);
        }
      }
    }
  }

  TEST_CASE("fractional pointer coordinates preserve sub-logical precision") {
    // At 2.0x, 100.5 logical maps to 201 buffer pixels.
    CHECK_EQ_INT(wayland_scale_double_to_buffer(100.5, 240), 201);
    // At 1.5x, 100.67 logical maps to 151 buffer pixels.
    CHECK_EQ_INT(wayland_scale_double_to_buffer(100.67, 180), 151);
    CHECK_EQ_INT(wayland_scale_double_to_buffer(-0.5, 240), -1);
  }
}
