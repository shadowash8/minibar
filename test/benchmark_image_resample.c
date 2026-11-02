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

#include <gfx/image.h>
#include <minitest.h>
#include <stddef.h>
#include <stdint.h>

static image_t* create_test_image(int width, int height) {
  image_t* img = image_create(width, height, NULL, 0);

  // Fill the image with some synthetic content (gradients).
  if (img != NULL) {
    uint8_t* row = img->pixels;
    for (int y = 0; y < height; ++y) {
      uint8_t* pix = row;
      for (int x = 0; x < width; ++x) {
        pix[0] = (uint8_t)x;
        pix[1] = (uint8_t)y;
        pix[2] = (uint8_t)(x + y);
        pix[3] = 255U;
        pix += 4;
      }
      row += img->byte_stride;
    }
  }

  return img;
}

BENCH_MAIN("image resample") {
  BENCH_CASE("Same size") {
    image_t* src_img = create_test_image(41, 41);
    const int dst_w = 41;
    const int dst_h = 41;

    BENCH_LOOP_BEGIN(10000);
    image_t* dst_img = image_resample(src_img, dst_w, dst_h);
    image_destroy(dst_img);
    BENCH_LOOP_END();

    // (cleanup)
    image_destroy(src_img);
  }

  BENCH_CASE("Downscale 2x") {
    image_t* src_img = create_test_image(64, 64);
    const int dst_w = 32;
    const int dst_h = 32;

    BENCH_LOOP_BEGIN(10000);
    image_t* dst_img = image_resample(src_img, dst_w, dst_h);
    image_destroy(dst_img);
    BENCH_LOOP_END();

    // (cleanup)
    image_destroy(src_img);
  }

  BENCH_CASE("Downscale 4x") {
    image_t* src_img = create_test_image(64, 64);
    const int dst_w = 16;
    const int dst_h = 16;

    BENCH_LOOP_BEGIN(10000);
    image_t* dst_img = image_resample(src_img, dst_w, dst_h);
    image_destroy(dst_img);
    BENCH_LOOP_END();

    // (cleanup)
    image_destroy(src_img);
  }

  BENCH_CASE("Upscale") {
    image_t* src_img = create_test_image(24, 24);
    const int dst_w = 41;
    const int dst_h = 41;

    BENCH_LOOP_BEGIN(10000);
    image_t* dst_img = image_resample(src_img, dst_w, dst_h);
    image_destroy(dst_img);
    BENCH_LOOP_END();

    // (cleanup)
    image_destroy(src_img);
  }

  BENCH_CASE("Downscale") {
    image_t* src_img = create_test_image(64, 64);
    const int dst_w = 41;
    const int dst_h = 41;

    BENCH_LOOP_BEGIN(10000);
    image_t* dst_img = image_resample(src_img, dst_w, dst_h);
    image_destroy(dst_img);
    BENCH_LOOP_END();

    // (cleanup)
    image_destroy(src_img);
  }
}
