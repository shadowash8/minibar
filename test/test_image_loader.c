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
// THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING
// BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND
// NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM,
// DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
// OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
//-------------------------------------------------------------------------------------------------

#include <gfx/image_loader.h>

#include <minitest.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include <gfx/image.h>

//-------------------------------------------------------------------------------------------------
// Helpers.
//-------------------------------------------------------------------------------------------------

static void data_path(char* buffer, size_t buffer_size, const char* file_name) {
  const char* dir = getenv("TEST_DATA_DIR");
  if (dir == NULL || dir[0] == 0) {
    dir = "test/data";
  }
  snprintf(buffer, buffer_size, "%s/%s", dir, file_name);
}

static void
check_pixel(const image_t* img, int x, int y, uint8_t b, uint8_t g, uint8_t r, uint8_t a) {
  const uint8_t* pixel = img->pixels + (ptrdiff_t)y * img->byte_stride + (ptrdiff_t)x * 4;
  CHECK_EQ_INT(pixel[0], b);
  CHECK_EQ_INT(pixel[1], g);
  CHECK_EQ_INT(pixel[2], r);
  CHECK_EQ_INT(pixel[3], a);
}

static void check_pixel_near(const image_t* img,
                             int x,
                             int y,
                             uint8_t b,
                             uint8_t g,
                             uint8_t r,
                             uint8_t a,
                             int tolerance) {
  const uint8_t* pixel = img->pixels + (ptrdiff_t)y * img->byte_stride + (ptrdiff_t)x * 4;
  CHECK(abs((int)pixel[0] - (int)b) <= tolerance);
  CHECK(abs((int)pixel[1] - (int)g) <= tolerance);
  CHECK(abs((int)pixel[2] - (int)r) <= tolerance);
  CHECK(abs((int)pixel[3] - (int)a) <= tolerance);
}

//-------------------------------------------------------------------------------------------------
// Test data.
//-------------------------------------------------------------------------------------------------

static const uint8_t SRC_RGBA_6X2[2][6][4] = {
    {{255, 0, 0, 255},
     {0, 255, 0, 128},
     {0, 0, 255, 128},
     {10, 20, 30, 1},
     {255, 255, 255, 0},
     {128, 64, 32, 200}},
    {{1, 2, 3, 254},
     {200, 100, 50, 64},
     {17, 34, 51, 17},
     {250, 128, 64, 192},
     {64, 128, 192, 255},
     {64, 128, 192, 0}},
};

static uint8_t premul_channel(uint8_t channel, uint8_t alpha) {
  return (uint8_t)(((uint32_t)channel * alpha + 127U) / 255U);
}

//-------------------------------------------------------------------------------------------------
// Unit tests.
//-------------------------------------------------------------------------------------------------

TEST_MAIN("image loader") {
  TEST_CASE("RGBA PNG is decoded into BGRA") {
    char path[512];
    data_path(path, sizeof(path), "rgba_2x2.png");

    image_t* img = image_load_file(path, 2, 2);
    CHECK(img != NULL);
    if (img == NULL) {
      return;
    }

    CHECK_EQ_INT(img->width, 2);
    CHECK_EQ_INT(img->height, 2);
    check_pixel(img, 0, 0, 0, 0, 255, 255);
    check_pixel(img, 1, 0, 0, 255, 0, 255);
    check_pixel(img, 0, 1, 255, 0, 0, 255);
    check_pixel_near(img, 1, 1, 128, 128, 128, 128, 1);

    image_destroy(img);
  }

  TEST_CASE("SIMD swizzle and premultiply match scalar reference") {
    char path[512];
    data_path(path, sizeof(path), "rgba_6x2.png");

    image_t* img = image_load_file(path, 6, 2);
    CHECK(img != NULL);
    if (img == NULL) {
      return;
    }

    CHECK_EQ_INT(img->width, 6);
    CHECK_EQ_INT(img->height, 2);

    for (int y = 0; y < 2; ++y) {
      for (int x = 0; x < 6; ++x) {
        const uint8_t* src = &SRC_RGBA_6X2[y][x][0];
        const uint8_t alpha = src[3];
        check_pixel(img,
                    x,
                    y,
                    premul_channel(src[2], alpha),
                    premul_channel(src[1], alpha),
                    premul_channel(src[0], alpha),
                    alpha);
      }
    }

    image_destroy(img);
  }

  TEST_CASE("palette PNG with tRNS preserves transparency") {
    char path[512];
    data_path(path, sizeof(path), "palette_trns_2x2.png");

    image_t* img = image_load_file(path, 2, 2);
    CHECK(img != NULL);
    if (img == NULL) {
      return;
    }

    check_pixel(img, 0, 0, 0, 0, 255, 255);
    check_pixel(img, 1, 0, 0, 0, 0, 0);
    check_pixel(img, 0, 1, 0, 0, 0, 0);
    check_pixel(img, 1, 1, 0, 0, 255, 255);

    image_destroy(img);
  }

  TEST_CASE("grayscale PNG is expanded to BGRA") {
    char path[512];
    data_path(path, sizeof(path), "gray_2x2.png");

    image_t* img = image_load_file(path, 2, 2);
    CHECK(img != NULL);
    if (img == NULL) {
      return;
    }

    check_pixel(img, 0, 0, 0, 0, 0, 255);
    check_pixel(img, 1, 0, 85, 85, 85, 255);
    check_pixel(img, 0, 1, 170, 170, 170, 255);
    check_pixel(img, 1, 1, 255, 255, 255, 255);

    image_destroy(img);
  }

  TEST_CASE("16-bit PNG is converted to 8-bit BGRA") {
    char path[512];
    data_path(path, sizeof(path), "rgb16_2x2.png");

    image_t* img = image_load_file(path, 2, 2);
    CHECK(img != NULL);
    if (img == NULL) {
      return;
    }

    check_pixel(img, 0, 0, 0, 0, 255, 255);
    check_pixel(img, 1, 0, 0, 255, 0, 255);
    check_pixel(img, 0, 1, 255, 0, 0, 255);
    check_pixel(img, 1, 1, 255, 255, 255, 255);

    image_destroy(img);
  }

  TEST_CASE("downscaling averages source pixels") {
    char path[512];
    data_path(path, sizeof(path), "rgba_2x2.png");

    image_t* img = image_load_file(path, 1, 1);
    CHECK(img != NULL);
    if (img == NULL) {
      return;
    }

    CHECK_EQ_INT(img->width, 1);
    CHECK_EQ_INT(img->height, 1);
    check_pixel_near(img, 0, 0, 96, 96, 96, 223, 2);

    image_destroy(img);
  }

  TEST_CASE("upscaling uses bilinear interpolation") {
    char path[512];
    data_path(path, sizeof(path), "gray_2x2.png");

    image_t* img = image_load_file(path, 4, 4);
    CHECK(img != NULL);
    if (img == NULL) {
      return;
    }

    CHECK_EQ_INT(img->width, 4);
    CHECK_EQ_INT(img->height, 4);
    check_pixel_near(img, 0, 0, 0, 0, 0, 255, 2);
    check_pixel_near(img, 3, 3, 255, 255, 255, 255, 2);
    check_pixel_near(img, 1, 1, 64, 64, 64, 255, 2);

    image_destroy(img);
  }

  TEST_CASE("aspect ratio is preserved and padded with transparency") {
    char path[512];
    data_path(path, sizeof(path), "rgba_2x2.png");

    image_t* img = image_load_file(path, 4, 2);
    CHECK(img != NULL);
    if (img == NULL) {
      return;
    }

    CHECK_EQ_INT(img->width, 4);
    CHECK_EQ_INT(img->height, 2);

    // The 2x2 image is centered, leaving one transparent column on each side.
    check_pixel(img, 0, 0, 0, 0, 0, 0);
    check_pixel(img, 3, 1, 0, 0, 0, 0);
    check_pixel(img, 1, 0, 0, 0, 255, 255);
    check_pixel(img, 2, 0, 0, 255, 0, 255);

    image_destroy(img);
  }

  TEST_CASE("oversized source images are rejected") {
    char path[512];
    data_path(path, sizeof(path), "wide_2048x1.png");

    CHECK(image_load_file(path, 16, 16) == NULL);
  }

  TEST_CASE("unsupported data is rejected") {
    char path[512];
    data_path(path, sizeof(path), "not_png.txt");

    CHECK(image_load_file(path, 16, 16) == NULL);
  }

#ifdef HAS_SVG
  TEST_CASE("SVG is rendered at the target size") {
    char path[512];
    data_path(path, sizeof(path), "rect_4x2.svg");

    image_t* img = image_load_file(path, 8, 8);
    CHECK(img != NULL);
    if (img == NULL) {
      return;
    }

    // The 4x2 rectangle is scaled by two and centered vertically.
    CHECK_EQ_INT(img->width, 8);
    CHECK_EQ_INT(img->height, 8);
    check_pixel(img, 1, 3, 0, 0, 255, 255);
    check_pixel(img, 6, 4, 0, 0, 255, 255);
    check_pixel(img, 4, 0, 0, 0, 0, 0);
    check_pixel(img, 4, 7, 0, 0, 0, 0);

    image_destroy(img);
  }

  TEST_CASE("SVG clip path and mask definitions are not rendered") {
    char path[512];
    data_path(path, sizeof(path), "clip_4x4.svg");

    image_t* img = image_load_file(path, 4, 4);
    CHECK(img != NULL);
    if (img == NULL) {
      return;
    }

    check_pixel(img, 0, 1, 0, 255, 0, 255);
    check_pixel(img, 3, 1, 0, 0, 0, 0);

    image_destroy(img);
  }

  TEST_CASE("SVG without a size is rejected") {
    char path[512];
    data_path(path, sizeof(path), "empty.svg");

    CHECK(image_load_file(path, 16, 16) == NULL);
  }
#else
  TEST_CASE("SVG is rejected without SVG support") {
    char path[512];
    data_path(path, sizeof(path), "rect_4x2.svg");

    CHECK(image_load_file(path, 8, 8) == NULL);
  }
#endif

  TEST_CASE("invalid arguments are rejected") {
    char path[512];
    data_path(path, sizeof(path), "rgba_2x2.png");

    CHECK(image_load_file(NULL, 16, 16) == NULL);
    CHECK(image_load_file("/this/file/does/not/exist.png", 16, 16) == NULL);
    CHECK(image_load_file(path, 0, 16) == NULL);
    CHECK(image_load_file(path, 16, 0) == NULL);
  }
}
