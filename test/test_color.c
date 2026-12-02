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

#include <base/color.h>

#include <minitest.h>

static void test_components(void) {
  TEST_CASE("A color is a value with the layout 0xRRGGBBAA") {
    const color_t color = color_make(0x10, 0x20, 0x30, 0x40);
    CHECK_EQ_UINTX(color, 0x10203040U);
    CHECK_EQ_UINT(color_r(color), 0x10U);
    CHECK_EQ_UINT(color_g(color), 0x20U);
    CHECK_EQ_UINT(color_b(color), 0x30U);
    CHECK_EQ_UINT(color_a(color), 0x40U);
  }
}

static void test_from_straight(void) {
  TEST_CASE("Opaque colors are unchanged by premultiplication") {
    CHECK_EQ_UINTX(color_from_straight(0x123456ffU), 0x123456ffU);
    CHECK_EQ_UINTX(color_from_straight(0xffffffffU), 0xffffffffU);
  }

  TEST_CASE("The color components are multiplied by alpha") {
    CHECK_EQ_UINTX(color_from_straight(0xffffff80U), 0x80808080U);
    CHECK_EQ_UINTX(color_from_straight(0xff800040U), 0x40200040U);
    CHECK_EQ_UINTX(color_from_straight(0xffffff00U), 0x00000000U);
  }

  TEST_CASE("No component is greater than alpha") {
    for (uint32_t a = 0; a < 256; ++a) {
      const color_t color = color_from_straight(0xffffff00U | a);
      CHECK(color_r(color) == a && color_g(color) == a && color_b(color) == a);
    }
  }
}

static void test_mean_and_fade(void) {
  TEST_CASE("The mean is halfway between two colors") {
    CHECK_EQ_UINTX(color_mean(0x00204060U, 0x406080a0U), 0x20406080U);
    CHECK_EQ_UINTX(color_mean(0xffffffffU, 0xffffffffU), 0xffffffffU);
  }

  TEST_CASE("Fading scales all components") {
    CHECK_EQ_UINTX(color_fade(0x80402010U, 256), 0x80402010U);
    CHECK_EQ_UINTX(color_fade(0x80402010U, 128), 0x40201008U);
    CHECK_EQ_UINTX(color_fade(0xffffffffU, 0), 0x00000000U);
  }
}

TEST_MAIN("color") {
  test_components();
  test_from_straight();
  test_mean_and_fade();
}
