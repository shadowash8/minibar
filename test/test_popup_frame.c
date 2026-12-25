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

#include <wayland/popup_frame.h>

#include <minitest.h>
#include <stddef.h>
#include <stdint.h>

#include <gfx/box_shadow.h>
#include <gfx/gfx.h>
#include <gfx/image.h>
#include <wayland/scale.h>

static uint32_t get_pixel(const image_t* img, int x, int y) {
  const uint8_t* pixel = img->pixels + ((ptrdiff_t)y * img->byte_stride) + ((ptrdiff_t)x * 4);
  return ((uint32_t)pixel[0] << 24U) | ((uint32_t)pixel[1] << 16U) | ((uint32_t)pixel[2] << 8U) |
         (uint32_t)pixel[3];
}

TEST_MAIN("popup frame") {
  TEST_CASE("the surface size includes the shadow on the rounded sides") {
    box_shadow_t* shadow = box_shadow_create();
    box_shadow_configure(shadow, 5, 3, 0x000000ffU);

    popup_frame_t frame;
    popup_frame_init(&frame, shadow, GFX_CORNERS_BOTTOM);
    CHECK(popup_frame_set_content_size(&frame, 40, 30));
    CHECK_EQ_INT(frame.left, 5);
    CHECK_EQ_INT(frame.right, 5);
    CHECK_EQ_INT(frame.top, 0);
    CHECK_EQ_INT(frame.bottom, 5);
    CHECK_EQ_INT(frame.surface_width, 50);
    CHECK_EQ_INT(frame.surface_height, 35);

    // Nothing changes when the content size and the shadow are the same.
    CHECK(!popup_frame_set_content_size(&frame, 40, 30));

    // A new shadow size changes the surface size, but not the content size.
    box_shadow_configure(shadow, 2, 3, 0x000000ffU);
    CHECK(popup_frame_set_content_size(&frame, 40, 30));
    CHECK_EQ_INT(frame.surface_width, 44);
    CHECK_EQ_INT(frame.surface_height, 32);

    box_shadow_destroy(shadow);
  }

  TEST_CASE("the content size is derived from the surface size") {
    box_shadow_t* shadow = box_shadow_create();
    box_shadow_configure(shadow, 4, 0, 0x000000ffU);

    popup_frame_t frame;
    popup_frame_init(&frame, shadow, GFX_CORNERS_ALL);
    popup_frame_set_content_size(&frame, 10, 10);
    popup_frame_set_surface_size(&frame, 30, 20);
    CHECK_EQ_INT(frame.width, 22);
    CHECK_EQ_INT(frame.height, 12);

    // The content size is never negative.
    popup_frame_set_surface_size(&frame, 6, 2);
    CHECK_EQ_INT(frame.width, 0);
    CHECK_EQ_INT(frame.height, 0);

    box_shadow_destroy(shadow);
  }

  TEST_CASE("surface coordinates are converted to content coordinates") {
    box_shadow_t* shadow = box_shadow_create();
    box_shadow_configure(shadow, 3, 0, 0x000000ffU);

    popup_frame_t frame;
    popup_frame_init(&frame, shadow, GFX_CORNERS_TOP);
    popup_frame_set_content_size(&frame, 10, 10);
    int x = 3;
    int y = 7;
    popup_frame_to_content(&frame, &x, &y);
    CHECK_EQ_INT(x, 0);
    CHECK_EQ_INT(y, 4);

    box_shadow_destroy(shadow);
  }

  TEST_CASE("without a shadow the content fills the surface") {
    popup_frame_t frame;
    popup_frame_init(&frame, NULL, GFX_CORNERS_ALL);
    popup_frame_set_content_size(&frame, 12, 8);
    CHECK_EQ_INT(frame.surface_width, 12);
    CHECK_EQ_INT(frame.surface_height, 8);

    // Finishing draws nothing (there are no rounded corners and no shadow).
    image_t* img = image_create(12, 8, NULL, 0);
    gfx_fill_rect(img, 0, 0, 12, 8, 0x102030ffU);
    const uint32_t before = get_pixel(img, 0, 0);
    popup_frame_finish(&frame, img);
    CHECK_EQ_UINTX(get_pixel(img, 0, 0), before);
    image_destroy(img);
  }

  TEST_CASE("finishing rounds the content and draws the shadow around it") {
    box_shadow_t* shadow = box_shadow_create();
    box_shadow_configure(shadow, 4, 3, 0x000000ffU);

    popup_frame_t frame;
    popup_frame_init(&frame, shadow, GFX_CORNERS_ALL);
    popup_frame_set_content_size(&frame, 20, 20);
    image_t* img = image_create(frame.surface_width, frame.surface_height, NULL, 0);
    gfx_fill_rect(img, 0, 0, img->width, img->height, 0x00000000U);
    image_t content = popup_frame_content(&frame, img);
    gfx_fill_rect(&content, 0, 0, content.width, content.height, 0xffffffffU);
    popup_frame_finish(&frame, img);

    // The middle of the content is untouched, the content corner is cut off (and gets some
    // shadow), and there is a shadow next to the content edge.
    CHECK_EQ_UINTX(get_pixel(img, 14, 14), 0xffffffffU);
    CHECK(get_pixel(img, 4, 4) != 0xffffffffU);
    CHECK((get_pixel(img, 3, 14) & 0xffU) != 0U);

    image_destroy(img);
    box_shadow_destroy(shadow);
  }

  TEST_CASE("aligned content size and logical surface size work at fractional scales") {
    box_shadow_t* shadow = box_shadow_create();
    // 11px logical shadow at 1.5x scale (180/120) -> 17px buffer shadow.
    box_shadow_configure(shadow, 17, 15, 0x000000ffU);

    popup_frame_t frame;
    popup_frame_init(&frame, shadow, GFX_CORNERS_ALL);
    popup_frame_set_scale(&frame, 180);

    int logical_w = 0;
    int logical_h = 0;
    CHECK(popup_frame_set_content_size_aligned(&frame, 267, 167, &logical_w, &logical_h));
    CHECK(frame.width >= 267);
    CHECK(frame.height >= 167);
    CHECK_EQ_INT(frame.surface_width, wayland_scale_to_buffer(logical_w, 180));
    CHECK_EQ_INT(frame.surface_height, wayland_scale_to_buffer(logical_h, 180));

    // Aligning again with the same size reports no change.
    CHECK(!popup_frame_set_content_size_aligned(&frame, 267, 167, &logical_w, &logical_h));

    // Setting a configured logical surface size scales back to buffer pixels.
    popup_frame_set_logical_surface_size(&frame, 200, 120);
    CHECK_EQ_INT(frame.surface_width, 300);
    CHECK_EQ_INT(frame.surface_height, 180);
    CHECK_EQ_INT(frame.width, 300 - 34);
    CHECK_EQ_INT(frame.height, 180 - 34);

    box_shadow_destroy(shadow);
  }
}
