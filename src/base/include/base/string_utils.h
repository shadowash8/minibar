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
#include <stddef.h>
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

/// @brief Check if a character is an ASCII decimal digit (0-9).
/// @param c The character to check.
/// @returns true if @p c is in the range '0'-'9', otherwise false.
static inline bool is_digit(const char c) {
  return (c >= '0') && (c <= '9');
}

/// @brief Check if a character is an ASCII letter (a-z or A-Z).
/// @param c The character to check.
/// @returns true if @p c is in the range 'a'-'z' or 'A'-'Z', otherwise false.
static inline bool is_alpha(const char c) {
  return ((c >= 'a') && (c <= 'z')) || ((c >= 'A') && (c <= 'Z'));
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

/// @brief Convert an ASCII character to upper case.
/// @param c The character to convert.
/// @returns the upper case version of @p c if it is in the range a-z, otherwise @p c unchanged.
static inline char to_upper(const char c) {
  int ci = (unsigned char)c;
  if ((ci >= 'a') && (ci <= 'z')) {
    return (char)(ci - 'a' + 'A');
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

/// @brief Compare two NUL-terminated strings lexicographically, ignoring ASCII case.
/// @param a The first string (must not be NULL).
/// @param b The second string (must not be NULL).
/// @returns negative if @p a < @p b, 0 if equal (ignoring case for A-Z), positive if @p a > @p b.
int str_compare_ignore_case(const char* a, const char* b);

/// @brief Check if a string starts with a prefix.
/// @param str The string (must not be NULL).
/// @param prefix The prefix (must not be NULL).
/// @returns true if @p str starts with @p prefix, otherwise false.
static inline bool str_starts_with(const char* str, const char* prefix) {
  for (; *prefix != 0; ++str, ++prefix) {
    if (*str != *prefix) {
      return false;
    }
  }
  return true;
}

/// @brief Check if a string starts with a prefix, ignoring ASCII case.
/// @param str The string (must not be NULL).
/// @param prefix The prefix (must not be NULL).
/// @returns true if @p str starts with @p prefix (ignoring case for A-Z), otherwise false.
static inline bool str_starts_with_ignore_case(const char* str, const char* prefix) {
  for (; *prefix != 0; ++str, ++prefix) {
    if (to_lower(*str) != to_lower(*prefix)) {
      return false;
    }
  }
  return true;
}

/// @brief Copy a string, truncating it if it does not fit.
///
/// Unlike strncpy(), the destination is always NUL-terminated (if @p size > 0).
/// @param dst The destination buffer (must not be NULL).
/// @param src The string to copy (must not be NULL).
/// @param size The size of the destination buffer (in bytes, including the NUL terminator).
/// @returns true if the whole string was copied, false if it was truncated.
bool str_copy(char* dst, const char* src, size_t size);

/// @brief Remove leading and trailing whitespace from a string (in place).
/// @param str The string to modify (must not be NULL).
void str_trim(char* str);

/// @brief Collapse whitespace in a string (in place).
///
/// Leading and trailing whitespace is removed, and each run of whitespace between words is replaced
/// by a single space.
/// @param str The string to modify (must not be NULL).
void str_collapse_whitespace(char* str);

/// @brief Remove a suffix from a string (in place).
/// @param str The string to modify (must not be NULL).
/// @param suffix The suffix to remove (must not be NULL).
/// @returns true if @p str ended with @p suffix and it was removed, otherwise false.
bool str_strip_suffix(char* str, const char* suffix);

/// @brief Remove all occurrences of a substring from a string (in place).
/// @param str The string to modify (must not be NULL).
/// @param sub The non-empty substring to remove (must not be NULL).
void str_remove_all(char* str, const char* sub);

/// @brief Replace all occurrences of a character in a string (in place).
/// @param str The string to modify (must not be NULL).
/// @param from The character to replace.
/// @param to The replacement character.
void str_replace_char(char* str, char from, char to);

/// @brief Get the next item of a separator-separated list.
///
/// The string is modified in place: the separator that terminates the item is replaced by a NUL
/// byte, and leading and trailing whitespace is removed from the item. Iterate over a list like
/// this:
///
///     char* cursor = list;
///     for (char* item = str_next_list_item(&cursor, ','); item != NULL;
///          item = str_next_list_item(&cursor, ',')) {
///       // Use item.
///     }
///
/// Empty items (e.g. from "a,,b" or a trailing separator) are returned as empty strings.
/// @param[in,out] cursor Pointer to the current position in the list. Set to NULL when the last
/// item has been returned.
/// @param separator The character that separates the items.
/// @returns the next item, or NULL if there are no more items (i.e. @p *cursor is NULL).
char* str_next_list_item(char** cursor, char separator);

/// @brief Convert all ASCII characters of a string to upper case (in place).
/// @param str The string to modify (must not be NULL).
void str_to_upper(char* str);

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
/// codepoint). If @p str or @p *str is NULL, 0 is returned and nothing is updated.
/// @returns the Unicode codepoint as a 32-bit integer.
uint32_t utf8_decode(const char** str);

/// @brief Decode an integer value from a string.
///
/// This is a simplified, locale independent replacement for strtoll(): the base is always 10,
/// and errno is never touched.
///
/// The accepted syntax is: optional leading whitespace, an optional '+' or '-' sign, followed by
/// decimal digits.
///
/// A number that does not fit in an int64_t is saturated to INT64_MIN or INT64_MAX, which is not
/// a conversion failure.
/// @param str C-string beginning with the representation of an integer number.
/// @param[out] value The converted integer number (0 on conversion failure).
/// @param[out] endptr If non-NULL, set to the next character in @p str after the numerical value
/// (or to @p str if no number could be parsed).
/// @returns true if the conversion was successful, otherwise false.
bool string_to_int64(const char* str, int64_t* value, char** endptr);

/// @brief Decode a 32-bit integer value from a string.
///
/// This is the same as string_to_int64(), except that a number that does not fit in an int32_t is
/// saturated to INT32_MIN or INT32_MAX.
///
/// @param str C-string beginning with the representation of an integer number.
/// @param[out] value The converted integer number (0 on conversion failure).
/// @param[out] endptr If non-NULL, set to the next character in @p str after the numerical value
/// (or to @p str if no number could be parsed).
/// @returns true if the conversion was successful, otherwise false.
bool string_to_int32(const char* str, int32_t* value, char** endptr);

/// @brief Decode a floating-point value from a string.
///
/// This is a simplified, locale independent replacement for strtod(): the decimal separator is
/// always '.', and errno is never touched.
///
/// The accepted syntax is: optional leading whitespace, an optional '+' or '-' sign, decimal
/// digits with an optional '.' and fraction digits (at least one digit in total, so ".5" and
/// "1." are valid), and an optional exponent ("e" or "E", an optional sign and at least one
/// digit). Hexadecimal floats, "inf"/"nan" and thousands grouping are not supported.
///
/// Results are correctly rounded for up to 15 significant digits and decimal exponents in the
/// range -22..22 (i.e. all realistic inputs); outside that range the result may be off by an ULP
/// or so. At most 19 significant digits are used; the rest are ignored. Magnitudes that do not
/// fit in a double saturate to +/-inf (or underflow to 0.0) and are still reported as success.
/// @param str C-string beginning with the representation of a floating-point number.
/// @param[out] value The converted floating-point number (0.0 on conversion failure).
/// @param[out] endptr If non-NULL, set to the next character in @p str after the numerical value
/// (or to @p str if no number could be parsed).
/// @returns true if the conversion was successful, otherwise false.
bool string_to_double(const char* str, double* value, char** endptr);

#endif  // MINIBAR_STRING_UTILS_H_
