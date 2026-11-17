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

#include <ui/slider.h>

#include <minitest.h>

TEST_MAIN("slider") {
  // A slider of height 24 has a knob radius of 6, so that a slider at x with the width w has its
  // knob center at x + 6 for the minimum value and at x + w - 7 for the maximum value.
  slider_t* slider = slider_create(24);
  CHECK(slider != NULL);

  TEST_CASE("minimum width fits the knob and the minimum travel") {
    CHECK(slider_min_width(slider) >= (5 * 24) + 13);
  }

  TEST_CASE("value mapping covers the range and clamps outside of the travel") {
    CHECK_EQ_INT(slider_value_at(slider, 10, 301, 16, 0, 150), 0);
    CHECK_EQ_INT(slider_value_at(slider, 10, 301, 304, 0, 150), 150);
    CHECK_EQ_INT(slider_value_at(slider, 10, 301, 160, 0, 150), 75);
    CHECK_EQ_INT(slider_value_at(slider, 10, 301, 10, 0, 150), 0);
    CHECK_EQ_INT(slider_value_at(slider, 10, 301, 310, 0, 150), 150);
    CHECK_EQ_INT(slider_value_at(slider, 10, 301, -1000, 0, 150), 0);
    CHECK_EQ_INT(slider_value_at(slider, 10, 301, 1000, 0, 150), 150);
    CHECK_EQ_INT(slider_value_at(slider, 10, 301, 16, 10, 20), 10);
    CHECK_EQ_INT(slider_value_at(slider, 10, 301, 304, 10, 20), 20);
  }

  TEST_CASE("value mapping is monotonic") {
    int prev = slider_value_at(slider, 0, 160, 0, 0, 100);
    CHECK_EQ_INT(prev, 0);
    for (int x = 1; x < 160; ++x) {
      const int v = slider_value_at(slider, 0, 160, x, 0, 100);
      CHECK(v >= prev);
      prev = v;
    }
    CHECK_EQ_INT(prev, 100);
  }

  TEST_CASE("degenerate range maps to the minimum") {
    CHECK_EQ_INT(slider_value_at(slider, 0, 160, 50, 7, 7), 7);
  }

  TEST_CASE("a too narrow slider is handled") {
    CHECK_EQ_INT(slider_value_at(slider, 0, 0, -100, 0, 100), 0);
    CHECK_EQ_INT(slider_value_at(slider, 0, 0, 100, 0, 100), 100);
  }

  TEST_CASE("a missing slider object is handled") {
    CHECK_EQ_INT(slider_min_width(NULL), 0);
    CHECK_EQ_INT(slider_value_at(NULL, 0, 160, 80, 5, 100), 5);
    slider_draw(NULL, NULL, 0, 0, 160, 50, 0, 100, 0, 0);
  }

  slider_destroy(slider);
}
