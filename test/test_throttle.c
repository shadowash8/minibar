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

#include <base/throttle.h>

#include <minitest.h>
#include <stdint.h>

TEST_MAIN("throttle") {
  TEST_CASE("zero-initialized throttle is due immediately") {
    throttle_t t = {0};
    CHECK_EQ_BOOL(throttle_ready(&t, 1000), true);
    CHECK_EQ_BOOL(throttle_ready(&t, 1000), true);  // Zero interval: always due.
  }

  TEST_CASE("due on first call after init") {
    throttle_t t;
    throttle_init(&t, 200);
    CHECK_EQ_BOOL(throttle_ready(&t, 5000), true);
  }

  TEST_CASE("not due before the interval has passed") {
    throttle_t t;
    throttle_init(&t, 200);
    CHECK_EQ_BOOL(throttle_ready(&t, 1000), true);
    CHECK_EQ_BOOL(throttle_ready(&t, 1000), false);
    CHECK_EQ_BOOL(throttle_ready(&t, 1199), false);
    CHECK_EQ_BOOL(throttle_ready(&t, 1200), true);
  }

  TEST_CASE("late calls do not cause catch-up bursts") {
    throttle_t t;
    throttle_init(&t, 200);
    CHECK_EQ_BOOL(throttle_ready(&t, 1000), true);
    CHECK_EQ_BOOL(throttle_ready(&t, 1600), true);  // Three intervals late.
    CHECK_EQ_BOOL(throttle_ready(&t, 1601), false);
    CHECK_EQ_BOOL(throttle_ready(&t, 1799), false);
    CHECK_EQ_BOOL(throttle_ready(&t, 1800), true);
  }

  TEST_CASE("force makes the throttle due immediately") {
    throttle_t t;
    throttle_init(&t, 200);
    CHECK_EQ_BOOL(throttle_ready(&t, 1000), true);
    CHECK_EQ_BOOL(throttle_ready(&t, 1001), false);
    throttle_force(&t);
    CHECK_EQ_BOOL(throttle_ready(&t, 1002), true);
    CHECK_EQ_BOOL(throttle_ready(&t, 1003), false);  // Re-armed again.
    CHECK_EQ_BOOL(throttle_ready(&t, 1202), true);
  }

  TEST_CASE("restart defers the next due event") {
    throttle_t t;
    throttle_init(&t, 200);
    CHECK_EQ_BOOL(throttle_ready(&t, 1000), true);
    throttle_restart(&t, 1150);
    CHECK_EQ_BOOL(throttle_ready(&t, 1200), false);
    CHECK_EQ_BOOL(throttle_ready(&t, 1349), false);
    CHECK_EQ_BOOL(throttle_ready(&t, 1350), true);
  }
}
