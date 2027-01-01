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
#include <string.h>

// Decode one codepoint from |str| and return the number of bytes consumed.
static int decode_len(const char* str, uint32_t* cp) {
  const char* ptr = str;
  *cp = utf8_decode(&ptr);
  return (int)(ptr - str);
}

static void test_string_editing(void) {
  TEST_CASE("is_alpha") {
    CHECK_EQ_BOOL(is_alpha('a'), true);
    CHECK_EQ_BOOL(is_alpha('Z'), true);
    CHECK_EQ_BOOL(is_alpha('1'), false);
    CHECK_EQ_BOOL(is_alpha('-'), false);
    CHECK_EQ_BOOL(is_alpha('\xe3'), false);
  }

  TEST_CASE("str_starts_with_ignore_case") {
    CHECK_EQ_BOOL(str_starts_with_ignore_case("arm926", "ARM"), true);
    CHECK_EQ_BOOL(str_starts_with_ignore_case("Hello", ""), true);
    CHECK_EQ_BOOL(str_starts_with_ignore_case("ar", "ARM"), false);
    CHECK_EQ_BOOL(str_starts_with_ignore_case("amd", "ARM"), false);
  }

  TEST_CASE("str_starts_with") {
    CHECK_EQ_BOOL(str_starts_with("hello", "he"), true);
    CHECK_EQ_BOOL(str_starts_with("hello", ""), true);
    CHECK_EQ_BOOL(str_starts_with("hello", "hello"), true);
    CHECK_EQ_BOOL(str_starts_with("he", "hello"), false);
    CHECK_EQ_BOOL(str_starts_with("hello", "ha"), false);
  }

  TEST_CASE("str_copy") {
    char buf[6] = "xxxxx";
    CHECK_EQ_BOOL(str_copy(buf, "hello", sizeof(buf)), true);
    CHECK_EQ_STR(buf, "hello");
    CHECK_EQ_BOOL(str_copy(buf, "hello world", sizeof(buf)), false);
    CHECK_EQ_STR(buf, "hello");
    CHECK_EQ_BOOL(str_copy(buf, "", sizeof(buf)), true);
    CHECK_EQ_STR(buf, "");
    CHECK_EQ_BOOL(str_copy(buf, "ab", 1), false);
    CHECK_EQ_STR(buf, "");
    CHECK_EQ_BOOL(str_copy(buf, "", 0), true);
  }

  TEST_CASE("str_trim") {
    char str[32] = " \t hello world \n";
    str_trim(str);
    CHECK_EQ_STR(str, "hello world");
    char empty[8] = "  \t ";
    str_trim(empty);
    CHECK_EQ_STR(empty, "");
  }

  TEST_CASE("str_collapse_whitespace") {
    char str[32] = "  a \t b\n\nc  ";
    str_collapse_whitespace(str);
    CHECK_EQ_STR(str, "a b c");
    char empty[8] = " \t ";
    str_collapse_whitespace(empty);
    CHECK_EQ_STR(empty, "");
  }

  TEST_CASE("str_strip_suffix") {
    char str[32] = "Ryzen Processor";
    CHECK_EQ_BOOL(str_strip_suffix(str, " CPU"), false);
    CHECK_EQ_STR(str, "Ryzen Processor");
    CHECK_EQ_BOOL(str_strip_suffix(str, " Processor"), true);
    CHECK_EQ_STR(str, "Ryzen");
    CHECK_EQ_BOOL(str_strip_suffix(str, "Long Ryzen"), false);
  }

  TEST_CASE("str_remove_all") {
    char str[32] = "Intel(R) Core(R)(R) x";
    str_remove_all(str, "(R)");
    CHECK_EQ_STR(str, "Intel Core x");
  }

  TEST_CASE("str_replace_char") {
    char str[32] = "a_b__c";
    str_replace_char(str, '_', ' ');
    CHECK_EQ_STR(str, "a b  c");
  }

  TEST_CASE("str_to_upper") {
    char str[32] = "arm-v8 x";
    str_to_upper(str);
    CHECK_EQ_STR(str, "ARM-V8 X");
  }

  TEST_CASE("str_next_list_item") {
    // Note: CHECK_EQ_STR evaluates its arguments more than once, so store each result first.
    char list[64] = " one , two\t, ,three ";
    char* cursor = list;
    char* item = str_next_list_item(&cursor, ',');
    CHECK_EQ_STR(item, "one");
    item = str_next_list_item(&cursor, ',');
    CHECK_EQ_STR(item, "two");
    item = str_next_list_item(&cursor, ',');
    CHECK_EQ_STR(item, "");
    item = str_next_list_item(&cursor, ',');
    CHECK_EQ_STR(item, "three");
    CHECK(str_next_list_item(&cursor, ',') == NULL);
    CHECK(str_next_list_item(&cursor, ',') == NULL);

    // A missing separator returns the rest of the string as a single item.
    char single[16] = "  sans  ";
    cursor = single;
    item = str_next_list_item(&cursor, '|');
    CHECK_EQ_STR(item, "sans");
    CHECK(str_next_list_item(&cursor, '|') == NULL);

    // Other separators, including empty items at the start and the end.
    char separated[32] = "|a:b||c|";
    cursor = separated;
    item = str_next_list_item(&cursor, '|');
    CHECK_EQ_STR(item, "");
    item = str_next_list_item(&cursor, '|');
    CHECK_EQ_STR(item, "a:b");
    item = str_next_list_item(&cursor, '|');
    CHECK_EQ_STR(item, "");
    item = str_next_list_item(&cursor, '|');
    CHECK_EQ_STR(item, "c");
    item = str_next_list_item(&cursor, '|');
    CHECK_EQ_STR(item, "");
    CHECK(str_next_list_item(&cursor, '|') == NULL);

    // An empty string yields one empty item.
    char empty[1] = "";
    cursor = empty;
    item = str_next_list_item(&cursor, ',');
    CHECK_EQ_STR(item, "");
    CHECK(str_next_list_item(&cursor, ',') == NULL);
  }
}

TEST_MAIN("string utils") {
  test_string_editing();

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

  TEST_CASE("to_upper") {
    CHECK_EQ_INT(to_upper('a'), 'A');
    CHECK_EQ_INT(to_upper('z'), 'Z');
    CHECK_EQ_INT(to_upper('A'), 'A');
    CHECK_EQ_INT(to_upper('1'), '1');
    CHECK_EQ_INT(to_upper('\xe3'), '\xe3');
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

  TEST_CASE("string_to_int64 plain numbers") {
    int64_t v = -1;
    CHECK_EQ_BOOL(string_to_int64("0", &v, NULL), true);
    CHECK_EQ_INT(v, 0);
    CHECK_EQ_BOOL(string_to_int64("42", &v, NULL), true);
    CHECK_EQ_INT(v, 42);
    CHECK_EQ_BOOL(string_to_int64("-12345", &v, NULL), true);
    CHECK_EQ_INT(v, -12345);
    CHECK_EQ_BOOL(string_to_int64("+325%%", &v, NULL), true);
    CHECK_EQ_INT(v, 325);
    CHECK_EQ_BOOL(string_to_int64(" \t-7", &v, NULL), true);
    CHECK_EQ_INT(v, -7);
  }

  TEST_CASE("string_to_int64 endptr") {
    int64_t v = 0;
    char* end = NULL;
    const char* str = "115 [FOO]";
    CHECK_EQ_BOOL(string_to_int64(str, &v, &end), true);
    CHECK_EQ_INT(v, 115);
    CHECK_EQ_INT((int)(end - str), 3);
    str = "12abc";
    CHECK_EQ_BOOL(string_to_int64(str, &v, &end), true);
    CHECK_EQ_INT(v, 12);
    CHECK_EQ_INT((int)(end - str), 2);
    str = "  -25,";
    CHECK_EQ_BOOL(string_to_int64(str, &v, &end), true);
    CHECK_EQ_INT(v, -25);
    CHECK_EQ_INT((int)(end - str), 5);
  }

  TEST_CASE("string_to_int64 bad cases") {
    int64_t v = -1;
    char* end = NULL;
    const char* bad1 = "";
    CHECK_EQ_BOOL(string_to_int64(bad1, &v, &end), false);
    CHECK_EQ_INT(v, 0);
    CHECK(end == bad1);
    const char* bad2 = "xyz";
    v = -1;
    CHECK_EQ_BOOL(string_to_int64(bad2, &v, &end), false);
    CHECK_EQ_INT(v, 0);
    CHECK(end == bad2);
  }

  TEST_CASE("string_to_int64 limits and saturation") {
    int64_t v = -1;
    CHECK_EQ_BOOL(string_to_int64("9223372036854775807", &v, NULL), true);
    CHECK(v == INT64_MAX);
    CHECK_EQ_BOOL(string_to_int64("-9223372036854775808", &v, NULL), true);
    CHECK(v == INT64_MIN);
    CHECK_EQ_BOOL(string_to_int64("0000000000000000000000000000042", &v, NULL), true);
    CHECK(v == 42);

    // Numbers that do not fit are saturated, and all the digits are consumed.
    const char* const too_large[] = {
        "9223372036854775808",
        "+9223372036854775808",
        "9223372036854775810",
        "18446744073709551616",
        "18446744073709551658",
        "99999999999999999999999999999999999999",
    };
    for (size_t i = 0; i < sizeof(too_large) / sizeof(too_large[0]); ++i) {
      v = -1;
      char* end = NULL;
      CHECK_EQ_BOOL(string_to_int64(too_large[i], &v, &end), true);
      CHECK(v == INT64_MAX);
      CHECK(end == too_large[i] + strlen(too_large[i]));
    }

    const char* const too_small[] = {
        "-9223372036854775809",
        "-9223372036854775810",
        "-18446744073709551616",
        "-18446744073709551658",
        "-99999999999999999999999999999999999999",
    };
    for (size_t i = 0; i < sizeof(too_small) / sizeof(too_small[0]); ++i) {
      v = -1;
      char* end = NULL;
      CHECK_EQ_BOOL(string_to_int64(too_small[i], &v, &end), true);
      CHECK(v == INT64_MIN);
      CHECK(end == too_small[i] + strlen(too_small[i]));
    }

    // The end pointer is placed after all the digits of a saturated number.
    const char* str = " 99999999999999999999999999999999999999%";
    char* end = NULL;
    CHECK_EQ_BOOL(string_to_int64(str, &v, &end), true);
    CHECK(v == INT64_MAX);
    CHECK_EQ_INT((int)(end - str), 39);
  }

  TEST_CASE("string_to_int32") {
    int32_t v = -1;
    char* end = NULL;
    const char* str = " -25,";
    CHECK_EQ_BOOL(string_to_int32(str, &v, &end), true);
    CHECK_EQ_INT(v, -25);
    CHECK_EQ_INT((int)(end - str), 4);
    CHECK_EQ_BOOL(string_to_int32("2147483647", &v, NULL), true);
    CHECK_EQ_INT(v, INT32_MAX);
    CHECK_EQ_BOOL(string_to_int32("-2147483648", &v, NULL), true);
    CHECK_EQ_INT(v, INT32_MIN);

    const char* const bad[] = {"", "xyz", "-", "+ 1"};
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); ++i) {
      v = -1;
      end = NULL;
      CHECK_EQ_BOOL(string_to_int32(bad[i], &v, &end), false);
      CHECK_EQ_INT(v, 0);
      CHECK(end == bad[i]);
    }
  }

  TEST_CASE("string_to_int32 saturation") {
    const char* const too_large[] = {
        "2147483648",
        "4294967296",
        "4294967338",
        "9223372036854775807",
        "9223372036854775808",
        "99999999999999999999999999999999999999",
    };
    for (size_t i = 0; i < sizeof(too_large) / sizeof(too_large[0]); ++i) {
      int32_t v = -1;
      char* end = NULL;
      CHECK_EQ_BOOL(string_to_int32(too_large[i], &v, &end), true);
      CHECK_EQ_INT(v, INT32_MAX);
      CHECK(end == too_large[i] + strlen(too_large[i]));
    }

    const char* const too_small[] = {
        "-2147483649",
        "-4294967296",
        "-4294967338",
        "-9223372036854775808",
        "-9223372036854775809",
        "-99999999999999999999999999999999999999",
    };
    for (size_t i = 0; i < sizeof(too_small) / sizeof(too_small[0]); ++i) {
      int32_t v = -1;
      char* end = NULL;
      CHECK_EQ_BOOL(string_to_int32(too_small[i], &v, &end), true);
      CHECK_EQ_INT(v, INT32_MIN);
      CHECK(end == too_small[i] + strlen(too_small[i]));
    }
  }

  TEST_CASE("string_to_double plain numbers") {
    double v = -1.0;
    CHECK_EQ_BOOL(string_to_double("0", &v, NULL), true);
    CHECK_EQ_DBL(v, 0.0);
    CHECK_EQ_BOOL(string_to_double("42", &v, NULL), true);
    CHECK_EQ_DBL(v, 42.0);
    CHECK_EQ_BOOL(string_to_double("-1234.5", &v, NULL), true);
    CHECK_EQ_DBL(v, -1234.5);
    CHECK_EQ_BOOL(string_to_double("+3.25", &v, NULL), true);
    CHECK_EQ_DBL(v, 3.25);
    CHECK_EQ_BOOL(string_to_double(".5", &v, NULL), true);
    CHECK_EQ_DBL(v, 0.5);
    CHECK_EQ_BOOL(string_to_double("1.", &v, NULL), true);
    CHECK_EQ_DBL(v, 1.0);
    CHECK_EQ_BOOL(string_to_double(" \t7", &v, NULL), true);
    CHECK_EQ_DBL(v, 7.0);
  }

  TEST_CASE("string_to_double is exact for typical inputs") {
    double v = 0.0;
    CHECK_EQ_BOOL(string_to_double("0.61", &v, NULL), true);
    CHECK_EQ_DBL(v, 0.61);
    CHECK_EQ_BOOL(string_to_double("0.1", &v, NULL), true);
    CHECK_EQ_DBL(v, 0.1);
    CHECK_EQ_BOOL(string_to_double("3.14159265358979", &v, NULL), true);
    CHECK_EQ_DBL(v, 3.14159265358979);
    CHECK_EQ_BOOL(string_to_double("1234567890.123456789", &v, NULL), true);
    CHECK_EQ_DBL(v, 1234567890.123456789);
  }

  TEST_CASE("string_to_double ignores digits beyond the 19th") {
    // Not necessarily correctly rounded, but close (within a few ULPs).
    double v = 0.0;
    CHECK_EQ_BOOL(string_to_double("123456789012345678901234", &v, NULL), true);
    CHECK(v > 1.23456789012345e23 && v < 1.23456789012346e23);
    CHECK_EQ_BOOL(string_to_double("0.1234567890123456789012345", &v, NULL), true);
    CHECK(v > 0.123456789012345 && v < 0.123456789012346);
  }

  TEST_CASE("string_to_double exponents") {
    double v = 0.0;
    char* end = NULL;
    CHECK_EQ_BOOL(string_to_double("1e3", &v, NULL), true);
    CHECK_EQ_DBL(v, 1000.0);
    CHECK_EQ_BOOL(string_to_double("1.5E-3", &v, NULL), true);
    CHECK_EQ_DBL(v, 0.0015);
    CHECK_EQ_BOOL(string_to_double("2e+2", &v, NULL), true);
    CHECK_EQ_DBL(v, 200.0);
    CHECK_EQ_BOOL(string_to_double("1e22", &v, NULL), true);
    CHECK_EQ_DBL(v, 1e22);
    CHECK_EQ_BOOL(string_to_double("1e-22", &v, NULL), true);
    CHECK_EQ_DBL(v, 1e-22);

    // An exponent without digits is not part of the number.
    const char* str = "1e";
    CHECK_EQ_BOOL(string_to_double(str, &v, &end), true);
    CHECK_EQ_DBL(v, 1.0);
    CHECK_EQ_INT((int)(end - str), 1);
    str = "1e+";
    CHECK_EQ_BOOL(string_to_double(str, &v, &end), true);
    CHECK_EQ_DBL(v, 1.0);
    CHECK_EQ_INT((int)(end - str), 1);
  }

  TEST_CASE("string_to_double endptr") {
    double v = 0.0;
    char* end = NULL;
    const char* str = "1.5 [MUTED]";
    CHECK_EQ_BOOL(string_to_double(str, &v, &end), true);
    CHECK_EQ_DBL(v, 1.5);
    CHECK_EQ_INT((int)(end - str), 3);
    str = "12abc";
    CHECK_EQ_BOOL(string_to_double(str, &v, &end), true);
    CHECK_EQ_DBL(v, 12.0);
    CHECK_EQ_INT((int)(end - str), 2);
    str = "  -0.25,";
    CHECK_EQ_BOOL(string_to_double(str, &v, &end), true);
    CHECK_EQ_DBL(v, -0.25);
    CHECK_EQ_INT((int)(end - str), 7);
  }

  TEST_CASE("string_to_double failures") {
    static const char* const bad[] = {"", "abc", ".", "-", "+", "e5", "+.e1", " ", "-.e+5"};
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); ++i) {
      double v = -1.0;
      char* end = NULL;
      CHECK_EQ_BOOL(string_to_double(bad[i], &v, &end), false);
      CHECK_EQ_DBL(v, 0.0);
      CHECK(end == bad[i]);
    }
  }

  TEST_CASE("string_to_double out of range saturates") {
    double v = 0.0;
    CHECK_EQ_BOOL(string_to_double("1e400", &v, NULL), true);
    CHECK(v > 1e308);
    CHECK_EQ_BOOL(string_to_double("-1e400", &v, NULL), true);
    CHECK(v < -1e308);
    CHECK_EQ_BOOL(string_to_double("1e-400", &v, NULL), true);
    CHECK_EQ_DBL(v, 0.0);
    CHECK_EQ_BOOL(string_to_double("1e99999999999", &v, NULL), true);
    CHECK(v > 1e308);
    CHECK_EQ_BOOL(string_to_double("1e-99999999999", &v, NULL), true);
    CHECK_EQ_DBL(v, 0.0);
    CHECK_EQ_BOOL(string_to_double("0e99999999999", &v, NULL), true);
    CHECK_EQ_DBL(v, 0.0);
  }

  TEST_CASE("string_to_double handles NULL") {
    double v = -1.0;
    char* end = NULL;
    CHECK_EQ_BOOL(string_to_double(NULL, &v, &end), false);
    CHECK_EQ_DBL(v, 0.0);
    CHECK(end == NULL);
    CHECK_EQ_BOOL(string_to_double("1", NULL, NULL), false);
  }

  TEST_CASE("str_compare_ignore_case") {
    CHECK_EQ_INT(str_compare_ignore_case("abc", "ABC"), 0);
    CHECK(str_compare_ignore_case("abiword", "Alacritty") < 0);
    CHECK(str_compare_ignore_case("Zed", "abiword") > 0);
    CHECK(str_compare_ignore_case("app", "apple") < 0);
    CHECK(str_compare_ignore_case("apple", "app") > 0);
  }
}
