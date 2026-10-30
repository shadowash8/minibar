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
#include <stdint.h>

/// @brief Unicode Replacement Character "�" code point (U+FFFD), used for bad UTF-8 sequences.
#define CP_REPLACEMENT_CHARACTER 0xFFFD

/// @brief Check if a character is whitespace.
///
/// Any non-NUL character in the range 0x01-0x20 (i.e. ASCII control characters and space) is
/// considered whitespace.
/// @param c The character to check.
/// @returns true if @p c is whitespace, otherwise false.
static inline bool is_whitespace(const char c) {
  int ci = (unsigned char)c;
  return (ci > 0) && (ci <= 32);
}

/// @brief Convert an ASCII character to lower case.
/// @param c The character to convert.
/// @returns the lower case version of @p c if it is in the range A-Z, otherwise @p c unchanged.
static inline char to_lower(const char c) {
  int ci = (unsigned char)c;
  if ((ci >= 'A') && (ci <= 'Z')) {
    return (char)(ci - 'A' + 'a');
  }
  return c;
}

/// @brief Compare two NUL-terminated strings, ignoring ASCII case.
/// @param a The first string (must not be NULL).
/// @param b The second string (must not be NULL).
/// @returns true if the strings are equal (ignoring case for A-Z), otherwise false.
static inline bool str_equal_ignore_case(const char* a, const char* b) {
  int k;
  for (k = 0; a[k] != 0; ++k) {
    if (to_lower(a[k]) != to_lower(b[k])) {
      return false;
    }
  }
  return b[k] == 0;
}

/// @brief Check if a Unicode codepoint is a control character.
///
/// Control characters are the C0 controls (U+0000-U+001F), DEL (U+007F) and the C1 controls
/// (U+0080-U+009F).
/// @param cp The Unicode codepoint.
/// @returns true if @p cp is a control character, otherwise false.
static inline bool is_control_codepoint(const uint32_t cp) {
  return (cp < 0x20U) || ((cp >= 0x7fU) && (cp <= 0x9fU));
}

/// @brief Decode a single Unicode codepoint from a UTF-8 string.
///
/// The function never fails: decoding always yields a codepoint, and the string pointer is always
/// advanced by at least one byte (1-4 bytes).
///
/// Invalid sequences (a stray continuation byte, a lead byte >= 0xF8, or a lead byte that is not
/// followed by the required number of continuation bytes) decode to U+FFFD (REPLACEMENT
/// CHARACTER), and the string pointer is advanced by exactly one byte. Decoding can therefore
/// resynchronize at the next byte.
///
/// The function never reads past a NUL terminator, since a NUL byte is never accepted as a
/// continuation byte. However, decoding a NUL byte returns 0 and advances the pointer past the
/// terminator, so the caller must stop at the NUL byte (e.g. `while (*ptr != 0)`).
///
/// No further validation is done: overlong encodings, surrogates (U+D800-U+DFFF) and codepoints
/// above U+10FFFF are decoded as-is.
/// @param[in,out] str Pointer to the string pointer (updated to point at the start of the next
///                    codepoint). If @p str or @p *str is NULL, 0 is returned and nothing is
///                    updated.
/// @returns the Unicode codepoint as a 32-bit integer.
uint32_t utf8_decode(const char** str);

#endif  // MINIBAR_STRING_UTILS_H_
