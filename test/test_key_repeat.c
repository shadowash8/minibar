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

#include <input/key_repeat.h>

#include <minitest.h>
#include <poll.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// Wait for the timer fd to become readable.
static bool wait_readable(key_repeat_t* repeat, int timeout_ms) {
  struct pollfd pfd = {.fd = key_repeat_get_fd(repeat), .events = POLLIN};
  return poll(&pfd, 1, timeout_ms) == 1 && (pfd.revents & POLLIN) != 0;
}

TEST_MAIN("key repeat") {
  TEST_CASE("idle timer does not fire") {
    key_repeat_t* repeat = key_repeat_create();
    CHECK(repeat != NULL);
    CHECK(key_repeat_get_fd(repeat) >= 0);
    CHECK_EQ_BOOL(wait_readable(repeat, 20), false);
    uint32_t keycode = 0;
    CHECK_EQ_BOOL(key_repeat_dispatch(repeat, &keycode), false);
    key_repeat_destroy(repeat);
  }

  TEST_CASE("held key repeats after the delay") {
    key_repeat_t* repeat = key_repeat_create();
    key_repeat_set_info(repeat, 100, 5);
    key_repeat_start(repeat, 14);

    uint32_t keycode = 0;
    CHECK_EQ_BOOL(wait_readable(repeat, 1000), true);
    CHECK_EQ_BOOL(key_repeat_dispatch(repeat, &keycode), true);
    CHECK_EQ_UINT(keycode, 14);

    // The timer keeps firing at the repeat rate.
    keycode = 0;
    CHECK_EQ_BOOL(wait_readable(repeat, 1000), true);
    CHECK_EQ_BOOL(key_repeat_dispatch(repeat, &keycode), true);
    CHECK_EQ_UINT(keycode, 14);

    key_repeat_destroy(repeat);
  }

  TEST_CASE("zero delay still arms the timer") {
    key_repeat_t* repeat = key_repeat_create();
    key_repeat_set_info(repeat, 100, 0);
    key_repeat_start(repeat, 14);
    uint32_t keycode = 0;
    CHECK_EQ_BOOL(wait_readable(repeat, 1000), true);
    CHECK_EQ_BOOL(key_repeat_dispatch(repeat, &keycode), true);
    key_repeat_destroy(repeat);
  }

  TEST_CASE("releasing the repeating key stops the repeat") {
    key_repeat_t* repeat = key_repeat_create();
    key_repeat_set_info(repeat, 100, 5);
    key_repeat_start(repeat, 14);
    CHECK_EQ_BOOL(wait_readable(repeat, 1000), true);

    // Pending expirations are discarded.
    key_repeat_release(repeat, 14);
    uint32_t keycode = 0;
    CHECK_EQ_BOOL(key_repeat_dispatch(repeat, &keycode), false);
    CHECK_EQ_BOOL(wait_readable(repeat, 30), false);
    key_repeat_destroy(repeat);
  }

  TEST_CASE("releasing another key does not stop the repeat") {
    key_repeat_t* repeat = key_repeat_create();
    key_repeat_set_info(repeat, 100, 5);
    key_repeat_start(repeat, 14);
    key_repeat_release(repeat, 42);
    uint32_t keycode = 0;
    CHECK_EQ_BOOL(wait_readable(repeat, 1000), true);
    CHECK_EQ_BOOL(key_repeat_dispatch(repeat, &keycode), true);
    CHECK_EQ_UINT(keycode, 14);
    key_repeat_destroy(repeat);
  }

  TEST_CASE("starting a new key replaces the repeating key") {
    key_repeat_t* repeat = key_repeat_create();
    key_repeat_set_info(repeat, 100, 5);
    key_repeat_start(repeat, 14);
    key_repeat_start(repeat, 105);
    uint32_t keycode = 0;
    CHECK_EQ_BOOL(wait_readable(repeat, 1000), true);
    CHECK_EQ_BOOL(key_repeat_dispatch(repeat, &keycode), true);
    CHECK_EQ_UINT(keycode, 105);
    key_repeat_destroy(repeat);
  }

  TEST_CASE("zero rate disables repeats") {
    key_repeat_t* repeat = key_repeat_create();
    key_repeat_set_info(repeat, 0, 5);
    key_repeat_start(repeat, 14);
    CHECK_EQ_BOOL(wait_readable(repeat, 30), false);
    key_repeat_destroy(repeat);
  }

  TEST_CASE("changing the repeat info cancels a pending repeat") {
    key_repeat_t* repeat = key_repeat_create();
    key_repeat_set_info(repeat, 100, 5);
    key_repeat_start(repeat, 14);
    key_repeat_set_info(repeat, 50, 5);
    CHECK_EQ_BOOL(wait_readable(repeat, 30), false);
    key_repeat_destroy(repeat);
  }
}
