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
#include <string.h>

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

bool str_copy(char* dst, const char* src, const size_t size) {
  if (size == 0) {
    return src[0] == 0;
  }
  const size_t len = strnlen(src, size);
  const size_t copy_len = len < size ? len : size - 1;
  memcpy(dst, src, copy_len);
  dst[copy_len] = 0;
  return copy_len == len;
}

void str_trim(char* str) {
  size_t len = strlen(str);
  while (len > 0 && is_whitespace(str[len - 1])) {
    --len;
  }
  size_t start = 0;
  while (start < len && is_whitespace(str[start])) {
    ++start;
  }
  memmove(str, &str[start], len - start);
  str[len - start] = 0;
}

void str_collapse_whitespace(char* str) {
  char* dst = str;
  for (const char* src = str; *src != 0; ++src) {
    if (!is_whitespace(*src)) {
      *dst++ = *src;
    } else if (dst != str && dst[-1] != ' ') {
      *dst++ = ' ';
    }
  }
  if (dst != str && dst[-1] == ' ') {
    --dst;
  }
  *dst = 0;
}

bool str_strip_suffix(char* str, const char* suffix) {
  const size_t len = strlen(str);
  const size_t suffix_len = strlen(suffix);
  if (len < suffix_len || strcmp(&str[len - suffix_len], suffix) != 0) {
    return false;
  }
  str[len - suffix_len] = 0;
  return true;
}

void str_remove_all(char* str, const char* sub) {
  const size_t sub_len = strlen(sub);
  if (sub_len == 0) {
    return;
  }
  char* pos = str;
  while ((pos = strstr(pos, sub)) != NULL) {
    memmove(pos, pos + sub_len, strlen(pos + sub_len) + 1);
  }
}

void str_replace_char(char* str, const char from, const char to) {
  for (; *str != 0; ++str) {
    if (*str == from) {
      *str = to;
    }
  }
}

void str_to_upper(char* str) {
  for (; *str != 0; ++str) {
    *str = to_upper(*str);
  }
}

int str_compare_ignore_case(const char* a, const char* b) {
  while (*a != '\0' && *b != '\0') {
    const unsigned char ca = (unsigned char)to_lower(*a);
    const unsigned char cb = (unsigned char)to_lower(*b);
    if (ca != cb) {
      return (ca < cb) ? -1 : 1;
    }
    ++a;
    ++b;
  }
  if (*a != *b) {
    return (*a == '\0') ? -1 : 1;
  }
  return 0;
}

char* str_next_list_item(char** cursor, char separator) {
  if (cursor == NULL) {
    return NULL;
  }
  char* item = *cursor;
  if (item == NULL) {
    return NULL;
  }

  char* end = strchr(item, separator);
  if (end != NULL) {
    *cursor = end + 1;
  } else {
    *cursor = NULL;
    end = item + strlen(item);
  }

  while (is_whitespace(*item)) {
    ++item;
  }
  while (end > item && is_whitespace(end[-1])) {
    --end;
  }
  *end = 0;

  return item;
}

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

bool string_to_int64(const char* str, int64_t* value, char** endptr) {
  if (value == NULL) {
    return false;
  }
  *value = 0;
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

  // Accumulate as a negative number, since the negative range is one larger than the positive.
  // On overflow the result sticks at INT64_MIN, while the remaining digits are consumed.
  int64_t result = 0;
  int num_digits = 0;
  for (; is_digit(*p); ++p) {
    const int64_t digit = (int64_t)(*p - '0');
    if (result < (INT64_MIN + digit) / 10) {
      result = INT64_MIN;
    } else {
      result = (result * 10) - digit;
    }
    ++num_digits;
  }
  if (num_digits == 0) {
    return false;
  }

  if (negative) {
    *value = result;
  } else {
    *value = (result == INT64_MIN) ? INT64_MAX : -result;
  }
  if (endptr != NULL) {
    *endptr = (char*)p;
  }
  return true;
}

bool string_to_int32(const char* str, int32_t* value, char** endptr) {
  if (value == NULL) {
    return false;
  }
  int64_t value64 = 0;
  const bool ok = string_to_int64(str, &value64, endptr);
  if (value64 < INT32_MIN) {
    value64 = INT32_MIN;
  } else if (value64 > INT32_MAX) {
    value64 = INT32_MAX;
  }
  *value = (int32_t)value64;
  return ok;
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
