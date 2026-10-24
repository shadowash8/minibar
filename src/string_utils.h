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

#ifndef MINIBAR_STRING_UTILS_H_
#define MINIBAR_STRING_UTILS_H_

#include <stdbool.h>

static inline bool is_whitespace(const char c) {
  int ci = (unsigned char)c;
  return (ci > 0) && (ci <= 32);
}

static inline char to_lower(const char c) {
  int ci = (unsigned char)c;
  if ((ci >= 'A') && (ci <= 'Z')) {
    return (char)(ci - 'A' + 'a');
  }
  return c;
}

static inline bool str_equal_ignore_case(const char* a, const char* b) {
  int k;
  for (k = 0; a[k] != 0; ++k) {
    if (to_lower(a[k]) != to_lower(b[k])) {
      return false;
    }
  }
  return b[k] == 0;
}

#endif  // MINIBAR_STRING_UTILS_H_
