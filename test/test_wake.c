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

#include <base/wake.h>

#include <limits.h>
#include <minitest.h>
#include <stdint.h>

TEST_MAIN("wake") {
  TEST_CASE("no request means no timeout") {
    CHECK_EQ_INT(wake_take_timeout_ms(1000), -1);
  }

  TEST_CASE("the timeout is the time until the deadline") {
    wake_at(1250);
    CHECK_EQ_INT(wake_take_timeout_ms(1000), 250);
  }

  TEST_CASE("requests are forgotten when the timeout is taken") {
    wake_at(1250);
    CHECK_EQ_INT(wake_take_timeout_ms(1000), 250);
    CHECK_EQ_INT(wake_take_timeout_ms(1000), -1);
  }

  TEST_CASE("the earliest deadline wins") {
    wake_at(5000);
    wake_at(1100);
    wake_at(3000);
    CHECK_EQ_INT(wake_take_timeout_ms(1000), 100);

    // A later deadline does not linger after the earlier one has been taken.
    CHECK_EQ_INT(wake_take_timeout_ms(1000), -1);
  }

  TEST_CASE("a deadline that has passed gives a zero timeout") {
    wake_at(900);
    CHECK_EQ_INT(wake_take_timeout_ms(1000), 0);
    wake_at(1000);
    CHECK_EQ_INT(wake_take_timeout_ms(1000), 0);
    wake_at(0);
    CHECK_EQ_INT(wake_take_timeout_ms(1000), 0);
  }

  TEST_CASE("a far away deadline is clamped") {
    wake_at(UINT64_MAX);
    CHECK_EQ_INT(wake_take_timeout_ms(1000), INT_MAX);
  }
}
