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

#include <system/wall_clock.h>

#include <minitest.h>
#include <stdbool.h>
#include <time.h>

static uint32_t until_next(long long sec, long nsec, bool minute) {
  const struct timespec now = {.tv_sec = (time_t)sec, .tv_nsec = nsec};
  return wall_clock_ms_until_next(&now, minute);
}

TEST_MAIN("wall_clock") {
  TEST_CASE("time until the next second") {
    CHECK_EQ_UINT(until_next(100, 0, false), 1000);
    CHECK_EQ_UINT(until_next(100, 250000000L, false), 750);
    CHECK_EQ_UINT(until_next(100, 999000000L, false), 1);
    CHECK_EQ_UINT(until_next(100, 999999999L, false), 1);
  }

  TEST_CASE("the time until the next second is rounded up") {
    CHECK_EQ_UINT(until_next(100, 250000001L, false), 750);
    CHECK_EQ_UINT(until_next(100, 250999999L, false), 750);
    CHECK_EQ_UINT(until_next(100, 251000000L, false), 749);
  }

  TEST_CASE("time until the next minute") {
    CHECK_EQ_UINT(until_next(120, 0, true), 60000);
    CHECK_EQ_UINT(until_next(121, 0, true), 59000);
    CHECK_EQ_UINT(until_next(179, 500000000L, true), 500);
    CHECK_EQ_UINT(until_next(179, 999999999L, true), 1);
    CHECK_EQ_UINT(until_next(1794920000LL, 0, true), 40000);
  }

  TEST_CASE("formats without seconds") {
    CHECK_EQ_BOOL(wall_clock_format_has_seconds("%Y-%m-%d %H:%M"), false);
    CHECK_EQ_BOOL(wall_clock_format_has_seconds("%a %Y-%m-%d  %H:%M"), false);
    CHECK_EQ_BOOL(wall_clock_format_has_seconds("%R %p %Z"), false);
    CHECK_EQ_BOOL(wall_clock_format_has_seconds("Seconds: none, 100%% S"), false);
    CHECK_EQ_BOOL(wall_clock_format_has_seconds(""), false);
    CHECK_EQ_BOOL(wall_clock_format_has_seconds(NULL), false);
    CHECK_EQ_BOOL(wall_clock_format_has_seconds("%H:%M %"), false);
  }

  TEST_CASE("formats with seconds") {
    CHECK_EQ_BOOL(wall_clock_format_has_seconds("%H:%M:%S"), true);
    CHECK_EQ_BOOL(wall_clock_format_has_seconds("%T"), true);
    CHECK_EQ_BOOL(wall_clock_format_has_seconds("%c"), true);
    CHECK_EQ_BOOL(wall_clock_format_has_seconds("%X"), true);
    CHECK_EQ_BOOL(wall_clock_format_has_seconds("%r"), true);
    CHECK_EQ_BOOL(wall_clock_format_has_seconds("%s"), true);
    CHECK_EQ_BOOL(wall_clock_format_has_seconds("%H:%M:%-S"), true);
    CHECK_EQ_BOOL(wall_clock_format_has_seconds("%H:%M:%02S"), true);
    CHECK_EQ_BOOL(wall_clock_format_has_seconds("%H:%M:%OS"), true);
    CHECK_EQ_BOOL(wall_clock_format_has_seconds("%Ec"), true);
  }
}
