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

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// Maximum number of significant digits accumulated in a uint64_t mantissa (10^19 < 2^64).
#define MAX_MANTISSA_DIGITS 19

// Exponent magnitude cap (avoids int overflow for absurdly long exponents).
#define MAX_EXP10 100000

// Largest power of ten that is exactly representable as a double.
#define MAX_POW10 22

static const double s_pow10[MAX_POW10 + 1] = {
    1e0,  1e1,  1e2,  1e3,  1e4,  1e5,  1e6,  1e7,  1e8,  1e9,  1e10, 1e11,
    1e12, 1e13, 1e14, 1e15, 1e16, 1e17, 1e18, 1e19, 1e20, 1e21, 1e22,
};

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

bool string_to_double(const char* str, double* value, char** endptr) {
  if (value == NULL) {
    return false;
  }
  *value = 0.0;
  if (endptr != NULL) {
    *endptr = (char*)str;
  }
  if (str == NULL) {
    return false;
  }

  const char* p = str;
  while (is_whitespace(*p)) {
    ++p;
  }

  bool negative = false;
  if (*p == '-' || *p == '+') {
    negative = (*p == '-');
    ++p;
  }

  // Accumulate up to MAX_MANTISSA_DIGITS significant digits (fits in a uint64_t). Further digits
  // are dropped and only affect the decimal exponent.
  uint64_t mantissa = 0U;
  int exp10 = 0;
  int num_digits = 0;
  int num_mantissa_digits = 0;
  for (; is_digit(*p); ++p) {
    if (num_mantissa_digits < MAX_MANTISSA_DIGITS) {
      mantissa = (mantissa * 10U) + (uint64_t)(*p - '0');
      ++num_mantissa_digits;
    } else {
      ++exp10;
    }
    ++num_digits;
  }
  if (*p == '.') {
    for (++p; is_digit(*p); ++p) {
      if (num_mantissa_digits < MAX_MANTISSA_DIGITS) {
        mantissa = (mantissa * 10U) + (uint64_t)(*p - '0');
        ++num_mantissa_digits;
        --exp10;
      }
      ++num_digits;
    }
  }
  if (num_digits == 0) {
    return false;
  }

  // Optional exponent. It is only consumed if at least one digit follows the "e"/"E".
  if (*p == 'e' || *p == 'E') {
    const char* q = p + 1;
    bool exp_negative = false;
    if (*q == '-' || *q == '+') {
      exp_negative = (*q == '-');
      ++q;
    }
    if (is_digit(*q)) {
      int e = 0;
      for (; is_digit(*q); ++q) {
        if (e < MAX_EXP10) {
          e = (e * 10) + (*q - '0');
        }
      }
      exp10 += exp_negative ? -e : e;
      p = q;
    }
  }

  // Scale the mantissa. Powers of ten up to 1e22 are exactly representable as doubles, so the
  // result is correctly rounded whenever |exp10| <= MAX_POW10 (which covers realistic inputs).
  // Larger magnitudes saturate to +/-inf, smaller magnitudes underflow to 0.0.
  double result = (double)mantissa;
  while (exp10 > MAX_POW10) {
    result *= s_pow10[MAX_POW10];
    exp10 -= MAX_POW10;
  }
  while (exp10 < -MAX_POW10) {
    result /= s_pow10[MAX_POW10];
    exp10 += MAX_POW10;
  }
  result = (exp10 >= 0) ? (result * s_pow10[exp10]) : (result / s_pow10[-exp10]);

  *value = negative ? -result : result;
  if (endptr != NULL) {
    *endptr = (char*)p;
  }
  return true;
}
