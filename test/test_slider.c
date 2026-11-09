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
  TEST_CASE("layout fills the rectangle and keeps the knob clear of the arrows") {
    const slider_layout_t l = slider_layout(10, 20, 200, 24);
    CHECK_EQ_INT(l.x, 10);
    CHECK_EQ_INT(l.y, 20);
    CHECK_EQ_INT(l.width, 200);
    CHECK_EQ_INT(l.height, 24);
    CHECK_EQ_INT(l.arrow_w, 24);
    CHECK(l.knob_w >= 3);
    CHECK(l.track_x - (l.knob_w / 2) >= l.x + l.arrow_w);
    CHECK(l.track_x + l.track_w + (l.knob_w / 2) <= l.x + l.width - l.arrow_w);
  }

  TEST_CASE("minimum width fits the layout") {
    const int min_w = slider_min_width(24);
    const slider_layout_t l = slider_layout(0, 0, min_w, 24);
    CHECK(l.track_w >= 5 * 24);
  }

  TEST_CASE("value mapping covers the range and clamps outside of the track") {
    const slider_layout_t l = slider_layout(0, 0, 300, 24);
    CHECK_EQ_INT(slider_value_at(&l, l.track_x, 0, 150), 0);
    CHECK_EQ_INT(slider_value_at(&l, l.track_x + l.track_w, 0, 150), 150);
    CHECK_EQ_INT(slider_value_at(&l, l.track_x + (l.track_w / 2), 0, 150), 75);
    CHECK_EQ_INT(slider_value_at(&l, -1000, 0, 150), 0);
    CHECK_EQ_INT(slider_value_at(&l, 1000, 0, 150), 150);
    CHECK_EQ_INT(slider_value_at(&l, l.track_x, 10, 20), 10);
    CHECK_EQ_INT(slider_value_at(&l, l.track_x + l.track_w, 10, 20), 20);
  }

  TEST_CASE("value mapping is monotonic") {
    const slider_layout_t l = slider_layout(0, 0, 160, 24);
    int prev = slider_value_at(&l, l.track_x, 0, 100);
    for (int x = l.track_x + 1; x <= l.track_x + l.track_w; ++x) {
      const int v = slider_value_at(&l, x, 0, 100);
      CHECK(v >= prev);
      prev = v;
    }
  }

  TEST_CASE("degenerate range maps to the minimum") {
    const slider_layout_t l = slider_layout(0, 0, 160, 24);
    CHECK_EQ_INT(slider_value_at(&l, l.track_x + 50, 7, 7), 7);
  }

  TEST_CASE("hit testing finds the arrows, the track and the outside") {
    const slider_layout_t l = slider_layout(10, 20, 200, 24);
    CHECK_EQ_INT(slider_hit_test(&l, 10, 20), SLIDER_PART_DEC);
    CHECK_EQ_INT(slider_hit_test(&l, 33, 43), SLIDER_PART_DEC);
    CHECK_EQ_INT(slider_hit_test(&l, 34, 20), SLIDER_PART_TRACK);
    CHECK_EQ_INT(slider_hit_test(&l, 185, 30), SLIDER_PART_TRACK);
    CHECK_EQ_INT(slider_hit_test(&l, 186, 30), SLIDER_PART_INC);
    CHECK_EQ_INT(slider_hit_test(&l, 209, 43), SLIDER_PART_INC);
    CHECK_EQ_INT(slider_hit_test(&l, 210, 30), SLIDER_PART_NONE);
    CHECK_EQ_INT(slider_hit_test(&l, 9, 30), SLIDER_PART_NONE);
    CHECK_EQ_INT(slider_hit_test(&l, 100, 19), SLIDER_PART_NONE);
    CHECK_EQ_INT(slider_hit_test(&l, 100, 44), SLIDER_PART_NONE);
    CHECK_EQ_INT(slider_hit_test(NULL, 100, 30), SLIDER_PART_NONE);
  }
}
