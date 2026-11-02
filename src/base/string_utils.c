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

#include <base/string_utils.h>

#include <stddef.h>
#include <stdint.h>

//-------------------------------------------------------------------------------------------------
// Public API.
//-------------------------------------------------------------------------------------------------

uint32_t utf8_decode(const char** s) {
  if (s == NULL || *s == NULL) {
    return 0U;
  }

  uint8_t c0 = (uint8_t)(*s)[0];

  if (c0 < 0x80U) {
    *s += 1;
    return c0;
  }

  if (c0 < 0xC0U) {
    *s += 1;
    return CP_REPLACEMENT_CHARACTER;
  }

  if (c0 < 0xE0U) {
    if (((uint8_t)(*s)[1] & 0xC0U) != 0x80U) {
      *s += 1;
      return CP_REPLACEMENT_CHARACTER;
    }
    uint32_t cp = ((uint32_t)(c0 & 0x1FU) << 6) | (uint32_t)((unsigned char)(*s)[1] & 0x3FU);
    *s += 2;
    return cp;
  }

  if (c0 < 0xF0U) {
    if (((uint8_t)(*s)[1] & 0xC0U) != 0x80U || ((uint8_t)(*s)[2] & 0xC0U) != 0x80U) {
      *s += 1;
      return CP_REPLACEMENT_CHARACTER;
    }
    uint32_t cp = ((uint32_t)(c0 & 0x0FU) << 12) |
                  ((uint32_t)((unsigned char)(*s)[1] & 0x3FU) << 6) |
                  (uint32_t)((unsigned char)(*s)[2] & 0x3FU);
    *s += 3;
    return cp;
  }

  if (c0 < 0xF8U) {
    if (((uint8_t)(*s)[1] & 0xC0U) != 0x80U || ((uint8_t)(*s)[2] & 0xC0U) != 0x80U ||
        ((uint8_t)(*s)[3] & 0xC0U) != 0x80U) {
      *s += 1;
      return CP_REPLACEMENT_CHARACTER;
    }
    uint32_t cp = ((uint32_t)(c0 & 0x07U) << 18) |
                  ((uint32_t)((unsigned char)(*s)[1] & 0x3FU) << 12) |
                  ((uint32_t)((unsigned char)(*s)[2] & 0x3FU) << 6) |
                  (uint32_t)((unsigned char)(*s)[3] & 0x3FU);
    *s += 4;
    return cp;
  }

  *s += 1;
  return CP_REPLACEMENT_CHARACTER;
}
