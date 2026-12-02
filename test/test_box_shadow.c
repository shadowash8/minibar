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

#include <gfx/box_shadow.h>

#include <minitest.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <base/color.h>
#include <gfx/gfx.h>
#include <gfx/image.h>

//-------------------------------------------------------------------------------------------------
// Helpers.
//-------------------------------------------------------------------------------------------------

static void set_pixel(image_t* img, int x, int y, uint8_t b, uint8_t g, uint8_t r, uint8_t a) {
  uint8_t* pixel = img->pixels + ((ptrdiff_t)y * img->byte_stride) + ((ptrdiff_t)x * 4);
  pixel[0] = b;
  pixel[1] = g;
  pixel[2] = r;
  pixel[3] = a;
}

static void
check_pixel(const image_t* img, int x, int y, uint8_t b, uint8_t g, uint8_t r, uint8_t a) {
  const uint8_t* pixel = img->pixels + ((ptrdiff_t)y * img->byte_stride) + ((ptrdiff_t)x * 4);
  CHECK_EQ_INT(pixel[0], b);
  CHECK_EQ_INT(pixel[1], g);
  CHECK_EQ_INT(pixel[2], r);
  CHECK_EQ_INT(pixel[3], a);
}

static void fill_image(image_t* img, uint8_t b, uint8_t g, uint8_t r, uint8_t a) {
  for (int y = 0; y < img->height; ++y) {
    for (int x = 0; x < img->width; ++x) {
      set_pixel(img, x, y, b, g, r, a);
    }
  }
}

static uint32_t get_pixel(const image_t* img, int x, int y) {
  const uint8_t* pixel = img->pixels + ((ptrdiff_t)y * img->byte_stride) + ((ptrdiff_t)x * 4);
  return ((uint32_t)pixel[0] << 24) | ((uint32_t)pixel[1] << 16) | ((uint32_t)pixel[2] << 8) |
         (uint32_t)pixel[3];
}

// Draw a shadow around transparent content in a new image.
static image_t* draw_shadow(box_shadow_t* shadow, int width, int height, unsigned corners) {
  image_t* img = image_create(width, height, NULL, 0);
  if (img != NULL) {
    fill_image(img, 0, 0, 0, 0);
    box_shadow_draw(shadow, img, corners);
  }
  return img;
}

// Check that a shadow that has drawn other shadows before draws the same pixels as a new one.
static void check_same_as_new(box_shadow_t* shadow,
                              int width,
                              int height,
                              unsigned corners,
                              int size,
                              int corner_radius,
                              color_t color) {
  box_shadow_t* new_shadow = box_shadow_create();
  box_shadow_configure(new_shadow, size, corner_radius, color);
  image_t* img = draw_shadow(shadow, width, height, corners);
  image_t* ref = draw_shadow(new_shadow, width, height, corners);
  CHECK(img != NULL);
  CHECK(ref != NULL);
  if (img != NULL && ref != NULL) {
    int num_different = 0;
    int num_drawn = 0;
    for (int y = 0; y < height; ++y) {
      for (int x = 0; x < width; ++x) {
        num_different += get_pixel(img, x, y) != get_pixel(ref, x, y) ? 1 : 0;
        num_drawn += get_pixel(ref, x, y) != 0U ? 1 : 0;
      }
    }
    CHECK_EQ_INT(num_different, 0);
    CHECK(num_drawn > 0);
  }
  image_destroy(ref);
  image_destroy(img);
  box_shadow_destroy(new_shadow);
}

//-------------------------------------------------------------------------------------------------
// Unit tests.
//-------------------------------------------------------------------------------------------------

TEST_MAIN("box shadow drawing") {
  TEST_CASE("shadow extents follow the rounded corners") {
    int left;
    int right;
    int top;
    int bottom;

    box_shadow_t* shadow = box_shadow_create();
    CHECK(shadow != NULL);

    // There is no shadow until the drawer has been configured.
    box_shadow_extents(shadow, GFX_CORNERS_ALL, &left, &right, &top, &bottom);
    CHECK_EQ_INT(left, 0);
    CHECK_EQ_INT(right, 0);
    CHECK_EQ_INT(top, 0);
    CHECK_EQ_INT(bottom, 0);

    box_shadow_configure(shadow, 10, 0, 0x000000ffU);
    box_shadow_extents(shadow, GFX_CORNERS_ALL, &left, &right, &top, &bottom);
    CHECK_EQ_INT(left, 10);
    CHECK_EQ_INT(right, 10);
    CHECK_EQ_INT(top, 10);
    CHECK_EQ_INT(bottom, 10);

    // A menu that attaches to the bar has sharp corners on that edge, and no shadow there.
    box_shadow_extents(shadow, GFX_CORNERS_BOTTOM, &left, &right, &top, &bottom);
    CHECK_EQ_INT(left, 10);
    CHECK_EQ_INT(right, 10);
    CHECK_EQ_INT(top, 0);
    CHECK_EQ_INT(bottom, 10);

    box_shadow_extents(shadow, GFX_CORNERS_TOP, &left, &right, &top, &bottom);
    CHECK_EQ_INT(left, 10);
    CHECK_EQ_INT(right, 10);
    CHECK_EQ_INT(top, 10);
    CHECK_EQ_INT(bottom, 0);

    // A negative size is treated as zero.
    box_shadow_configure(shadow, -1, 0, 0x000000ffU);
    box_shadow_extents(shadow, GFX_CORNERS_ALL, &left, &right, &top, &bottom);
    CHECK_EQ_INT(left, 0);
    CHECK_EQ_INT(right, 0);
    CHECK_EQ_INT(top, 0);
    CHECK_EQ_INT(bottom, 0);

    // No drawer means no shadow.
    box_shadow_configure(NULL, 10, 0, 0x000000ffU);
    left = right = top = bottom = 7;
    box_shadow_extents(NULL, GFX_CORNERS_ALL, &left, &right, &top, &bottom);
    CHECK_EQ_INT(left, 0);
    CHECK_EQ_INT(right, 0);
    CHECK_EQ_INT(top, 0);
    CHECK_EQ_INT(bottom, 0);

    box_shadow_destroy(shadow);
    box_shadow_destroy(NULL);
  }

  TEST_CASE("the shadow falls off quadratically from the edge") {
    box_shadow_t* shadow = box_shadow_create();
    CHECK(shadow != NULL);

    // A 4x4 content rectangle with a 4 pixel shadow on all sides.
    image_t* img = image_create(12, 12, NULL, 0);
    CHECK(img != NULL);
    if (img == NULL) {
      return;
    }

    fill_image(img, 200, 200, 200, 255);
    box_shadow_configure(shadow, 4, 0, 0x000000ffU);
    box_shadow_draw(shadow, img, GFX_CORNERS_ALL);

    // Left and right of the content: full color next to the edge, then fading out.
    check_pixel(img, 3, 5, 0, 0, 0, 255);
    check_pixel(img, 2, 5, 0, 0, 0, 143);
    check_pixel(img, 1, 5, 0, 0, 0, 64);
    check_pixel(img, 0, 5, 0, 0, 0, 16);
    check_pixel(img, 8, 6, 0, 0, 0, 255);
    check_pixel(img, 11, 6, 0, 0, 0, 16);

    // Above and below the content.
    check_pixel(img, 5, 3, 0, 0, 0, 255);
    check_pixel(img, 6, 0, 0, 0, 0, 16);
    check_pixel(img, 5, 11, 0, 0, 0, 16);

    // A sharp corner: the distance is measured to the corner point, so the outermost corner pixel
    // is fully transparent.
    check_pixel(img, 3, 3, 0, 0, 0, 229);
    check_pixel(img, 0, 0, 0, 0, 0, 0);
    check_pixel(img, 11, 11, 0, 0, 0, 0);

    // The content is untouched.
    check_pixel(img, 4, 4, 200, 200, 200, 255);
    check_pixel(img, 7, 7, 200, 200, 200, 255);

    image_destroy(img);
    box_shadow_destroy(shadow);
  }

  TEST_CASE("the shadow color is premultiplied") {
    box_shadow_t* shadow = box_shadow_create();
    CHECK(shadow != NULL);

    image_t* img = image_create(8, 8, NULL, 0);
    CHECK(img != NULL);
    if (img == NULL) {
      return;
    }

    fill_image(img, 200, 200, 200, 255);
    box_shadow_configure(shadow, 2, 0, color_from_straight(0xff000080U));
    box_shadow_draw(shadow, img, GFX_CORNERS_ALL);

    check_pixel(img, 1, 4, 0, 0, 128, 128);
    check_pixel(img, 0, 4, 0, 0, 32, 32);

    image_destroy(img);
    box_shadow_destroy(shadow);
  }

  TEST_CASE("the shadow follows the rounded corners") {
    box_shadow_t* shadow = box_shadow_create();
    CHECK(shadow != NULL);

    image_t* img = image_create(16, 16, NULL, 0);
    CHECK(img != NULL);
    if (img == NULL) {
      return;
    }

    // A rounded corner is farther away from the diagonal shadow pixels than a sharp corner.
    fill_image(img, 200, 200, 200, 255);
    box_shadow_configure(shadow, 4, 0, 0x000000ffU);
    box_shadow_draw(shadow, img, GFX_CORNERS_ALL);
    const uint8_t sharp_alpha =
        img->pixels[((ptrdiff_t)2 * img->byte_stride) + ((ptrdiff_t)2 * 4) + 3];

    fill_image(img, 200, 200, 200, 255);
    box_shadow_configure(shadow, 4, 3, 0x000000ffU);
    box_shadow_draw(shadow, img, GFX_CORNERS_ALL);
    const uint8_t round_alpha =
        img->pixels[((ptrdiff_t)2 * img->byte_stride) + ((ptrdiff_t)2 * 4) + 3];
    CHECK(round_alpha < sharp_alpha);

    // Only the given corners are rounded.
    fill_image(img, 200, 200, 200, 255);
    box_shadow_configure(shadow, 4, 3, 0x000000ffU);
    box_shadow_draw(shadow, img, GFX_CORNER_TOP_RIGHT);
    check_pixel(img, 2, 2, 0, 0, 0, sharp_alpha);
    CHECK_EQ_INT(img->pixels[((ptrdiff_t)2 * img->byte_stride) + ((ptrdiff_t)13 * 4) + 3],
                 round_alpha);

    // The straight edges are not affected by the radius.
    check_pixel(img, 3, 8, 0, 0, 0, 255);
    check_pixel(img, 0, 8, 0, 0, 0, 16);

    image_destroy(img);
    box_shadow_destroy(shadow);
  }

  TEST_CASE("the shadow fills the cut off part of the rounded corners") {
    box_shadow_t* shadow = box_shadow_create();
    CHECK(shadow != NULL);

    // A 16x16 content rectangle with a 4 pixel shadow on all sides.
    image_t* img = image_create(24, 24, NULL, 0);
    CHECK(img != NULL);
    if (img == NULL) {
      return;
    }

    // Opaque content with rounded corners, and an opaque shadow.
    fill_image(img, 200, 200, 200, 255);
    image_t view = image_view(img, 4, 4, 16, 16);
    gfx_round_corners(&view, 6, GFX_CORNERS_ALL);
    box_shadow_configure(shadow, 4, 6, 0x000000ffU);
    box_shadow_draw(shadow, img, GFX_CORNERS_ALL);

    // The corner pixel is outside of the rounded corner: it holds the shadow only, which has
    // started to fall off there.
    const uint8_t* corner = img->pixels + ((ptrdiff_t)4 * img->byte_stride) + ((ptrdiff_t)4 * 4);
    CHECK_EQ_INT(corner[0], 0);
    CHECK(corner[3] > 0U && corner[3] < 255U);
    check_pixel(img, 19, 19, 0, 0, 0, corner[3]);

    // The content and the shadow share the anti-aliased edge pixels, which stay opaque (give or
    // take a rounding step).
    int num_edge = 0;
    for (int y = 4; y < 10; ++y) {
      for (int x = 4; x < 10; ++x) {
        const uint8_t* pixel = img->pixels + ((ptrdiff_t)y * img->byte_stride) + ((ptrdiff_t)x * 4);
        if (pixel[0] > 0U && pixel[0] < 200U) {
          CHECK(pixel[3] >= 254U);
          ++num_edge;
        }
      }
    }
    CHECK(num_edge >= 6);

    // The content inside of the rounded corner is untouched.
    check_pixel(img, 9, 9, 200, 200, 200, 255);
    check_pixel(img, 8, 7, 200, 200, 200, 255);
    check_pixel(img, 12, 4, 200, 200, 200, 255);

    image_destroy(img);
    box_shadow_destroy(shadow);
  }

  TEST_CASE("the shadow is not drawn behind semi-transparent content") {
    box_shadow_t* shadow = box_shadow_create();
    CHECK(shadow != NULL);

    image_t* img = image_create(24, 24, NULL, 0);
    image_t* ref = image_create(24, 24, NULL, 0);
    CHECK(img != NULL);
    CHECK(ref != NULL);
    if (img == NULL || ref == NULL) {
      return;
    }

    // Semi-transparent (premultiplied) content with rounded corners. Keep a copy of the content
    // without the shadow as a reference.
    image_t* const images[2] = {img, ref};
    for (int i = 0; i < 2; ++i) {
      fill_image(images[i], 40, 40, 40, 80);
      image_t view = image_view(images[i], 4, 4, 16, 16);
      gfx_round_corners(&view, 6, GFX_CORNERS_ALL);
    }
    box_shadow_configure(shadow, 4, 6, 0x000000ffU);
    box_shadow_draw(shadow, img, GFX_CORNERS_ALL);

    int num_untouched = 0;
    int num_outside = 0;
    int num_edge = 0;
    for (int y = 4; y < 20; ++y) {
      for (int x = 4; x < 20; ++x) {
        const ptrdiff_t offset = ((ptrdiff_t)y * img->byte_stride) + ((ptrdiff_t)x * 4);
        const uint8_t* pixel = img->pixels + offset;
        const uint8_t* ref_pixel = ref->pixels + offset;
        if (ref_pixel[3] == 80U) {
          // Fully covered by the content: no shadow, even though the content is transparent.
          CHECK_EQ_INT(pixel[3], 80);
          CHECK_EQ_INT(pixel[0], 40);
          ++num_untouched;
        } else if (ref_pixel[3] == 0U) {
          // Outside of the rounded corner: the shadow only.
          CHECK_EQ_INT(pixel[0], 0);
          CHECK(pixel[3] > 0U);
          ++num_outside;
        } else {
          // An edge pixel with the coverage c: content * c + shadow * (1 - c).
          const int expected = (int)ref_pixel[3] + 255 - (((int)ref_pixel[3] * 255) / 80);
          CHECK(pixel[3] >= expected - 4 && pixel[3] <= expected + 4);
          CHECK_EQ_INT(pixel[0], ref_pixel[0]);
          ++num_edge;
        }
      }
    }
    CHECK(num_untouched > 150);
    CHECK(num_outside >= 4);
    CHECK(num_edge >= 4 * 6);

    // Sharp corners have no cut off part: the top corners of the content are untouched.
    for (int i = 0; i < 2; ++i) {
      fill_image(images[i], 40, 40, 40, 80);
      image_t view = image_view(images[i], 4, 0, 16, 20);
      gfx_round_corners(&view, 6, GFX_CORNERS_BOTTOM);
    }
    box_shadow_draw(shadow, img, GFX_CORNERS_BOTTOM);
    for (int y = 0; y < 14; ++y) {
      for (int x = 4; x < 20; ++x) {
        check_pixel(img, x, y, 40, 40, 40, 80);
      }
    }

    // Without a corner radius no content pixel is touched.
    fill_image(img, 40, 40, 40, 80);
    box_shadow_configure(shadow, 4, 0, 0x000000ffU);
    box_shadow_draw(shadow, img, GFX_CORNERS_ALL);
    for (int y = 4; y < 20; ++y) {
      for (int x = 4; x < 20; ++x) {
        check_pixel(img, x, y, 40, 40, 40, 80);
      }
    }

    image_destroy(ref);
    image_destroy(img);
    box_shadow_destroy(shadow);
  }

  TEST_CASE("the shadow omits edges with sharp corners") {
    box_shadow_t* shadow = box_shadow_create();
    CHECK(shadow != NULL);

    // A menu that attaches to the bar has no top shadow, so its content starts at the top edge.
    image_t* img = image_create(8, 6, NULL, 0);
    CHECK(img != NULL);
    if (img == NULL) {
      return;
    }

    fill_image(img, 200, 200, 200, 255);
    box_shadow_configure(shadow, 2, 0, 0x000000ffU);
    box_shadow_draw(shadow, img, GFX_CORNERS_BOTTOM);

    // The top row of the content is untouched.
    check_pixel(img, 2, 0, 200, 200, 200, 255);
    check_pixel(img, 5, 0, 200, 200, 200, 255);

    // The left, right, and bottom bands hold the shadow, also next to the top edge.
    check_pixel(img, 1, 0, 0, 0, 0, 255);
    check_pixel(img, 0, 3, 0, 0, 0, 64);
    check_pixel(img, 7, 3, 0, 0, 0, 64);
    check_pixel(img, 3, 4, 0, 0, 0, 255);
    check_pixel(img, 3, 5, 0, 0, 0, 64);

    // A zero-size shadow is a no-op.
    fill_image(img, 200, 200, 200, 255);
    box_shadow_configure(shadow, 0, 0, 0x000000ffU);
    box_shadow_draw(shadow, img, GFX_CORNERS_ALL);
    check_pixel(img, 0, 0, 200, 200, 200, 255);
    check_pixel(img, 0, 3, 200, 200, 200, 255);
    check_pixel(img, 7, 5, 200, 200, 200, 255);

    // Drawing without an image or without a drawer is a no-op.
    box_shadow_configure(shadow, 2, 2, 0x000000ffU);
    box_shadow_draw(shadow, NULL, GFX_CORNERS_ALL);
    box_shadow_draw(NULL, img, GFX_CORNERS_ALL);
    check_pixel(img, 0, 0, 200, 200, 200, 255);
    check_pixel(img, 7, 5, 200, 200, 200, 255);

    image_destroy(img);
    box_shadow_destroy(shadow);
  }

  TEST_CASE("the shadow is stretched to the size of the image") {
    // A 5 pixel shadow around content with a corner radius of 4, i.e. 9x9 pixel corners.
    enum { SIZE = 5, RADIUS = 4, CORNER = SIZE + RADIUS, W = 61 + (2 * SIZE), H = 47 + (2 * SIZE) };
    box_shadow_t* shadow = box_shadow_create();
    CHECK(shadow != NULL);
    box_shadow_configure(shadow, SIZE, RADIUS, color_from_straight(0x204060c0U));

    // A large odd-sized image, and a small image for reference.
    image_t* img = draw_shadow(shadow, W, H, GFX_CORNERS_ALL);
    image_t* ref = draw_shadow(shadow, 12 + (2 * SIZE), 10 + (2 * SIZE), GFX_CORNERS_ALL);
    CHECK(img != NULL);
    CHECK(ref != NULL);
    if (img == NULL || ref == NULL) {
      return;
    }

    // The corners are the same in both images.
    int num_different = 0;
    for (int y = 0; y < CORNER; ++y) {
      for (int x = 0; x < CORNER; ++x) {
        const int rx = ref->width - 1 - x;
        const int ry = ref->height - 1 - y;
        num_different += get_pixel(img, x, y) != get_pixel(ref, x, y) ? 1 : 0;
        num_different += get_pixel(img, W - 1 - x, y) != get_pixel(ref, rx, y) ? 1 : 0;
        num_different += get_pixel(img, x, H - 1 - y) != get_pixel(ref, x, ry) ? 1 : 0;
        num_different += get_pixel(img, W - 1 - x, H - 1 - y) != get_pixel(ref, rx, ry) ? 1 : 0;
      }
    }
    CHECK_EQ_INT(num_different, 0);

    // The shadow is symmetric, the straight edges are the same along their length, and the
    // content between the corners is untouched.
    for (int y = 0; y < H; ++y) {
      for (int x = 0; x < W; ++x) {
        const uint32_t pixel = get_pixel(img, x, y);
        num_different += pixel != get_pixel(img, W - 1 - x, y) ? 1 : 0;
        num_different += pixel != get_pixel(img, x, H - 1 - y) ? 1 : 0;
        const bool x_straight = x >= CORNER && x < W - CORNER;
        const bool y_straight = y >= CORNER && y < H - CORNER;
        const bool x_content = x >= SIZE && x < W - SIZE;
        const bool y_content = y >= SIZE && y < H - SIZE;
        if (x_straight && !y_content) {
          num_different += pixel != get_pixel(img, CORNER, y) ? 1 : 0;
        } else if (y_straight && !x_content) {
          num_different += pixel != get_pixel(img, x, CORNER) ? 1 : 0;
        } else if ((x_straight && y_content) || (y_straight && x_content)) {
          num_different += pixel != 0U ? 1 : 0;
        }
      }
    }
    CHECK_EQ_INT(num_different, 0);

    // The straight edges start with the (premultiplied) shadow color next to the content.
    CHECK(get_pixel(img, 0, H / 2) != 0U);
    CHECK_EQ_UINTX(get_pixel(img, SIZE - 1, H / 2), 0x483018c0U);
    CHECK_EQ_UINTX(get_pixel(img, W / 2, SIZE - 1), 0x483018c0U);

    image_destroy(ref);
    image_destroy(img);
    box_shadow_destroy(shadow);
  }

  TEST_CASE("the same shadow draws different popups") {
    box_shadow_t* shadow = box_shadow_create();
    CHECK(shadow != NULL);

    // Different sizes and different rounded corners.
    box_shadow_configure(shadow, 5, 4, color_from_straight(0x204060c0U));
    check_same_as_new(shadow, 40, 30, GFX_CORNERS_ALL, 5, 4, color_from_straight(0x204060c0U));
    check_same_as_new(shadow, 51, 33, GFX_CORNERS_ALL, 5, 4, color_from_straight(0x204060c0U));
    check_same_as_new(shadow, 40, 30, GFX_CORNERS_BOTTOM, 5, 4, color_from_straight(0x204060c0U));
    check_same_as_new(shadow, 40, 30, GFX_CORNERS_ALL, 5, 4, color_from_straight(0x204060c0U));
    check_same_as_new(shadow, 40, 30, GFX_CORNERS_TOP, 5, 4, color_from_straight(0x204060c0U));
    check_same_as_new(shadow, 40, 30, GFX_CORNER_TOP_RIGHT, 5, 4, color_from_straight(0x204060c0U));

    // A new configuration.
    box_shadow_configure(shadow, 5, 4, 0x204060ffU);
    check_same_as_new(shadow, 40, 30, GFX_CORNERS_ALL, 5, 4, 0x204060ffU);
    box_shadow_configure(shadow, 5, 2, 0x204060ffU);
    check_same_as_new(shadow, 40, 30, GFX_CORNERS_ALL, 5, 2, 0x204060ffU);
    box_shadow_configure(shadow, 3, 2, 0x204060ffU);
    check_same_as_new(shadow, 40, 30, GFX_CORNERS_ALL, 3, 2, 0x204060ffU);

    // Content that is smaller than its rounded corners: the corner radius is clamped to half the
    // content width (7 and 8 pixels) or height (6 pixels).
    box_shadow_configure(shadow, 4, 20, 0x000000ffU);
    check_same_as_new(shadow, 7 + 8, 30 + 8, GFX_CORNERS_ALL, 4, 3, 0x000000ffU);
    check_same_as_new(shadow, 8 + 8, 30 + 8, GFX_CORNERS_ALL, 4, 4, 0x000000ffU);
    check_same_as_new(shadow, 30 + 8, 6 + 8, GFX_CORNERS_ALL, 4, 3, 0x000000ffU);
    check_same_as_new(shadow, 30 + 8, 6 + 4, GFX_CORNERS_BOTTOM, 4, 3, 0x000000ffU);
    check_same_as_new(shadow, 60 + 8, 50 + 8, GFX_CORNERS_ALL, 4, 20, 0x000000ffU);

    box_shadow_destroy(shadow);
  }

  TEST_CASE("an edge shadow has the same falloff as a box shadow") {
    box_shadow_t* shadow = box_shadow_create();
    CHECK(shadow != NULL);
    image_t* img = image_create(2, 5, NULL, 0);
    CHECK(img != NULL);
    if (img == NULL) {
      return;
    }

    // Without a shadow size, nothing is drawn.
    fill_image(img, 1, 2, 3, 4);
    box_shadow_draw_edge(shadow, img, true);
    check_pixel(img, 0, 0, 1, 2, 3, 4);

    // Downwards: full color at the edge, fading out (one row more than the shadow size is clear).
    box_shadow_configure(shadow, 4, 0, 0x000000ffU);
    box_shadow_draw_edge(shadow, img, true);
    check_pixel(img, 0, 0, 0, 0, 0, 255);
    check_pixel(img, 1, 1, 0, 0, 0, 143);
    check_pixel(img, 0, 2, 0, 0, 0, 64);
    check_pixel(img, 1, 3, 0, 0, 0, 16);
    check_pixel(img, 0, 4, 0, 0, 0, 0);

    // Upwards, with a premultiplied color.
    box_shadow_configure(shadow, 4, 0, color_from_straight(0xff804080U));
    box_shadow_draw_edge(shadow, img, false);
    check_pixel(img, 0, 4, 32, 64, 128, 128);
    check_pixel(img, 1, 0, 0, 0, 0, 0);

    image_destroy(img);
    box_shadow_destroy(shadow);
  }
}
