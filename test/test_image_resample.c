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

#include <gfx/image_resample.h>

#include <minitest.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include <gfx/image.h>

//-------------------------------------------------------------------------------------------------
// Helpers.
//-------------------------------------------------------------------------------------------------

static image_t* create_image(const uint8_t* pixels, int width, int height) {
  image_t* img = image_create(width, height, NULL, 0);
  if (img == NULL) {
    return NULL;
  }

  for (int y = 0; y < height; ++y) {
    memcpy(img->pixels + (ptrdiff_t)y * img->byte_stride,
           pixels + (size_t)y * (size_t)width * 4,
           (size_t)width * 4);
  }
  return img;
}

static image_t* create_gradient_image(int width, int height) {
  image_t* img = image_create(width, height, NULL, 0);
  if (img == NULL) {
    return NULL;
  }

  for (int y = 0; y < height; ++y) {
    uint8_t* pixel = img->pixels + (ptrdiff_t)y * img->byte_stride;
    for (int x = 0; x < width; ++x) {
      pixel[0] = (uint8_t)(x * 2);
      pixel[1] = (uint8_t)(y * 2);
      pixel[2] = (uint8_t)((x + y) * 2);
      pixel[3] = 255U;
      pixel += 4;
    }
  }
  return img;
}

static void check_image_near(const image_t* img,
                             const uint8_t* expected,
                             int width,
                             int height,
                             int tolerance) {
  CHECK_EQ_INT(img->width, width);
  CHECK_EQ_INT(img->height, height);

  for (int y = 0; y < height; ++y) {
    for (int x = 0; x < width; ++x) {
      const uint8_t* actual_pixel =
          img->pixels + (ptrdiff_t)y * img->byte_stride + (ptrdiff_t)x * 4;
      const uint8_t* expected_pixel = expected + ((size_t)y * (size_t)width + (size_t)x) * 4;
      for (int c = 0; c < 4; ++c) {
        CHECK(abs((int)actual_pixel[c] - (int)expected_pixel[c]) <= tolerance);
      }
    }
  }
}

//-------------------------------------------------------------------------------------------------
// Test data.
//-------------------------------------------------------------------------------------------------

// B = 16*x, G = 16*y, R = 16*(x + y), A = 255.
static const uint8_t SRC_4X4[4][4][4] = {
    {{0, 0, 0, 255}, {16, 0, 16, 255}, {32, 0, 32, 255}, {48, 0, 48, 255}},
    {{0, 16, 16, 255}, {16, 16, 32, 255}, {32, 16, 48, 255}, {48, 16, 64, 255}},
    {{0, 32, 32, 255}, {16, 32, 48, 255}, {32, 32, 64, 255}, {48, 32, 80, 255}},
    {{0, 48, 48, 255}, {16, 48, 64, 255}, {32, 48, 80, 255}, {48, 48, 96, 255}},
};

static const uint8_t EXPECTED_3X3[3][3][4] = {
    {{3, 3, 6, 255}, {24, 3, 27, 255}, {45, 3, 48, 255}},
    {{3, 24, 27, 255}, {24, 24, 48, 255}, {45, 24, 69, 255}},
    {{3, 45, 48, 255}, {24, 45, 69, 255}, {45, 45, 90, 255}},
};

static const uint8_t EXPECTED_2X2[2][2][4] = {
    {{8, 8, 16, 255}, {40, 8, 48, 255}},
    {{8, 40, 48, 255}, {40, 40, 80, 255}},
};

static const uint8_t EXPECTED_1X1[1][1][4] = {
    {{24, 24, 48, 255}},
};

static const uint8_t EXPECTED_16X16_2X2[2][2][4] = {
    {{7, 7, 14, 255}, {23, 7, 30, 255}},
    {{7, 23, 30, 255}, {23, 23, 46, 255}},
};

static const uint8_t EXPECTED_5X5[5][5][4] = {
    {{0, 0, 0, 255}, {11, 0, 11, 255}, {24, 0, 24, 255}, {37, 0, 37, 255}, {48, 0, 48, 255}},
    {{0, 11, 11, 255}, {11, 11, 22, 255}, {24, 11, 35, 255}, {37, 11, 48, 255}, {48, 11, 59, 255}},
    {{0, 24, 24, 255}, {11, 24, 35, 255}, {24, 24, 48, 255}, {37, 24, 61, 255}, {48, 24, 72, 255}},
    {{0, 37, 37, 255}, {11, 37, 48, 255}, {24, 37, 61, 255}, {37, 37, 74, 255}, {48, 37, 85, 255}},
    {{0, 48, 48, 255}, {11, 48, 59, 255}, {24, 48, 72, 255}, {37, 48, 85, 255}, {48, 48, 96, 255}},
};

//-------------------------------------------------------------------------------------------------
// Unit tests.
//-------------------------------------------------------------------------------------------------

TEST_MAIN("image resample") {
  TEST_CASE("4x4 to 3x3 downscale") {
    image_t* src = create_image(&SRC_4X4[0][0][0], 4, 4);
    CHECK(src != NULL);
    if (src == NULL) {
      return;
    }

    image_t* dst = image_resample(src, 3, 3);
    CHECK(dst != NULL);
    if (dst != NULL) {
      check_image_near(dst, &EXPECTED_3X3[0][0][0], 3, 3, 2);
    }

    image_destroy(dst);
    image_destroy(src);
  }

  TEST_CASE("4x4 to 2x2 downscale") {
    image_t* src = create_image(&SRC_4X4[0][0][0], 4, 4);
    CHECK(src != NULL);
    if (src == NULL) {
      return;
    }

    image_t* dst = image_resample(src, 2, 2);
    CHECK(dst != NULL);
    if (dst != NULL) {
      check_image_near(dst, &EXPECTED_2X2[0][0][0], 2, 2, 2);
    }

    image_destroy(dst);
    image_destroy(src);
  }

  TEST_CASE("4x4 to 1x1 downscale") {
    image_t* src = create_image(&SRC_4X4[0][0][0], 4, 4);
    CHECK(src != NULL);
    if (src == NULL) {
      return;
    }

    image_t* dst = image_resample(src, 1, 1);
    CHECK(dst != NULL);
    if (dst != NULL) {
      check_image_near(dst, &EXPECTED_1X1[0][0][0], 1, 1, 2);
    }

    image_destroy(dst);
    image_destroy(src);
  }

  TEST_CASE("16x16 to 2x2 downscale") {
    image_t* src = create_gradient_image(16, 16);
    CHECK(src != NULL);
    if (src == NULL) {
      return;
    }

    image_t* dst = image_resample(src, 2, 2);
    CHECK(dst != NULL);
    if (dst != NULL) {
      check_image_near(dst, &EXPECTED_16X16_2X2[0][0][0], 2, 2, 0);
    }

    image_destroy(dst);
    image_destroy(src);
  }

  TEST_CASE("4x4 to 4x4 copy") {
    image_t* src = create_image(&SRC_4X4[0][0][0], 4, 4);
    CHECK(src != NULL);
    if (src == NULL) {
      return;
    }

    image_t* dst = image_resample(src, 4, 4);
    CHECK(dst != NULL);
    if (dst != NULL) {
      check_image_near(dst, &SRC_4X4[0][0][0], 4, 4, 0);
    }

    image_destroy(dst);
    image_destroy(src);
  }

  TEST_CASE("4x4 to 5x5 upscale") {
    image_t* src = create_image(&SRC_4X4[0][0][0], 4, 4);
    CHECK(src != NULL);
    if (src == NULL) {
      return;
    }

    image_t* dst = image_resample(src, 5, 5);
    CHECK(dst != NULL);
    if (dst != NULL) {
      check_image_near(dst, &EXPECTED_5X5[0][0][0], 5, 5, 2);
    }

    image_destroy(dst);
    image_destroy(src);
  }
}
