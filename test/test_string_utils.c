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

#include <minitest.h>
#include <stddef.h>
#include <stdint.h>

// Decode one codepoint from |str| and return the number of bytes consumed.
static int decode_len(const char* str, uint32_t* cp) {
  const char* ptr = str;
  *cp = utf8_decode(&ptr);
  return (int)(ptr - str);
}

TEST_MAIN("string utils") {
  TEST_CASE("is_whitespace") {
    CHECK_EQ_BOOL(is_whitespace(' '), true);
    CHECK_EQ_BOOL(is_whitespace('\t'), true);
    CHECK_EQ_BOOL(is_whitespace('\n'), true);
    CHECK_EQ_BOOL(is_whitespace(0), false);
    CHECK_EQ_BOOL(is_whitespace('a'), false);
    CHECK_EQ_BOOL(is_whitespace('\xc3'), false);
  }

  TEST_CASE("to_lower") {
    CHECK_EQ_INT(to_lower('A'), 'a');
    CHECK_EQ_INT(to_lower('Z'), 'z');
    CHECK_EQ_INT(to_lower('a'), 'a');
    CHECK_EQ_INT(to_lower('1'), '1');
    CHECK_EQ_INT(to_lower('\xc3'), '\xc3');
  }

  TEST_CASE("str_equal_ignore_case") {
    CHECK_EQ_BOOL(str_equal_ignore_case("Hello", "hELLO"), true);
    CHECK_EQ_BOOL(str_equal_ignore_case("", ""), true);
    CHECK_EQ_BOOL(str_equal_ignore_case("abc", "abd"), false);
    CHECK_EQ_BOOL(str_equal_ignore_case("abc", "ab"), false);
    CHECK_EQ_BOOL(str_equal_ignore_case("ab", "abc"), false);
  }

  TEST_CASE("is_control_codepoint") {
    CHECK_EQ_BOOL(is_control_codepoint(0x00U), true);
    CHECK_EQ_BOOL(is_control_codepoint(0x1fU), true);
    CHECK_EQ_BOOL(is_control_codepoint(0x20U), false);
    CHECK_EQ_BOOL(is_control_codepoint(0x7eU), false);
    CHECK_EQ_BOOL(is_control_codepoint(0x7fU), true);
    CHECK_EQ_BOOL(is_control_codepoint(0x9fU), true);
    CHECK_EQ_BOOL(is_control_codepoint(0xa0U), false);
  }

  TEST_CASE("utf8_decode valid sequences") {
    uint32_t cp = 0;

    CHECK_EQ_INT(decode_len("a", &cp), 1);
    CHECK_EQ_UINTX(cp, 0x61U);

    CHECK_EQ_INT(decode_len("\xc3\xa5", &cp), 2);
    CHECK_EQ_UINTX(cp, 0xe5U);

    CHECK_EQ_INT(decode_len("\xe2\x82\xac", &cp), 3);
    CHECK_EQ_UINTX(cp, 0x20acU);

    CHECK_EQ_INT(decode_len("\xf0\x9f\x98\x80", &cp), 4);
    CHECK_EQ_UINTX(cp, 0x1f600U);
  }

  TEST_CASE("utf8_decode invalid sequences advance by one byte") {
    uint32_t cp = 0;

    // Stray continuation byte.
    CHECK_EQ_INT(decode_len("\x80", &cp), 1);
    CHECK_EQ_UINTX(cp, 0xfffdU);

    // Invalid lead byte.
    CHECK_EQ_INT(decode_len("\xff", &cp), 1);
    CHECK_EQ_UINTX(cp, 0xfffdU);

    // Missing continuation bytes (2-, 3- and 4-byte sequences).
    CHECK_EQ_INT(decode_len("\xc3"
                            "a",
                            &cp),
                 1);
    CHECK_EQ_UINTX(cp, 0xfffdU);
    CHECK_EQ_INT(decode_len("\xe2\x82"
                            "a",
                            &cp),
                 1);
    CHECK_EQ_UINTX(cp, 0xfffdU);
    CHECK_EQ_INT(decode_len("\xf0\x9f\x98"
                            "a",
                            &cp),
                 1);
    CHECK_EQ_UINTX(cp, 0xfffdU);
  }

  TEST_CASE("utf8_decode stops at NUL terminator") {
    uint32_t cp = 0;

    // Truncated sequences: the NUL byte is never consumed as a continuation byte.
    CHECK_EQ_INT(decode_len("\xc3", &cp), 1);
    CHECK_EQ_UINTX(cp, 0xfffdU);
    CHECK_EQ_INT(decode_len("\xe2\x82", &cp), 1);
    CHECK_EQ_UINTX(cp, 0xfffdU);
    CHECK_EQ_INT(decode_len("\xf0\x9f\x98", &cp), 1);
    CHECK_EQ_UINTX(cp, 0xfffdU);

    // The NUL byte itself decodes to 0.
    CHECK_EQ_INT(decode_len("", &cp), 1);
    CHECK_EQ_UINTX(cp, 0U);
  }

  TEST_CASE("utf8_decode resynchronizes after invalid bytes") {
    const char* str =
        "\xff\xe2\x82"
        "a";
    const char* ptr = str;
    CHECK_EQ_UINTX(utf8_decode(&ptr), 0xfffdU);
    CHECK_EQ_UINTX(utf8_decode(&ptr), 0xfffdU);
    CHECK_EQ_UINTX(utf8_decode(&ptr), 0xfffdU);
    CHECK_EQ_UINTX(utf8_decode(&ptr), 0x61U);
    CHECK_EQ_INT((int)(ptr - str), 4);
  }

  TEST_CASE("utf8_decode handles NULL") {
    CHECK_EQ_UINTX(utf8_decode(NULL), 0U);
    const char* ptr = NULL;
    CHECK_EQ_UINTX(utf8_decode(&ptr), 0U);
    CHECK(ptr == NULL);
  }
}
