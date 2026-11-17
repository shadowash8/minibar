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
#include <stdbool.h>

static bool s_requested;
static uint64_t s_deadline_ms;

void wake_at(uint64_t deadline_ms) {
  if (!s_requested || deadline_ms < s_deadline_ms) {
    s_deadline_ms = deadline_ms;
    s_requested = true;
  }
}

int wake_take_timeout_ms(uint64_t now_ms) {
  if (!s_requested) {
    return -1;
  }
  s_requested = false;

  if (s_deadline_ms <= now_ms) {
    return 0;
  }
  const uint64_t timeout_ms = s_deadline_ms - now_ms;
  return timeout_ms < (uint64_t)INT_MAX ? (int)timeout_ms : INT_MAX;
}
