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

// Note: these tests require at least one of the fallback fonts to be installed on the system (e.g.
// "Noto Sans" or "DejaVu Sans"). They will fail if no font can be found.

#include "../src/gfx/text_renderer.h"

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include <minitest.h>

#include "../src/gfx/image.h"

//-------------------------------------------------------------------------------------------------
// Pixel analysis helpers.
//-------------------------------------------------------------------------------------------------

// Pixels are stored B8, G8, R8, A8 (byte indices 0–3).
#define CH_B 0
#define CH_G 1
#define CH_R 2
#define CH_A 3

// Color values in text_draw_string's 0xRRGGBBAA format.
#define COLOR_WHITE 0xFFFFFFFFU
#define COLOR_RED 0xFF0000FFU   // r=255, g=0, b=0, a=255
#define COLOR_BLUE 0x0000FFFFU  // r=0,   g=0, b=255, a=255

// Zero all pixels so previous draws don't interfere.
static void clear_image(image_t* img) {
  memset(img->pixels, 0, (size_t)img->height * (size_t)img->byte_stride);
}

// Count pixels in a rectangle whose R, G, or B channel is non-zero.
// Pixels that are purely black (0,0,0) are treated as "no ink".
static int count_lit_pixels_in_rect(const image_t* img, int x0, int y0, int w, int h) {
  int count = 0;
  int x_end = (x0 + w < img->width) ? x0 + w : img->width;
  int y_end = (y0 + h < img->height) ? y0 + h : img->height;
  for (int y = y0; y < y_end; ++y) {
    for (int x = x0; x < x_end; ++x) {
      const uint8_t* p = &img->pixels[y * img->byte_stride + x * 4];
      if (p[CH_B] > 0 || p[CH_G] > 0 || p[CH_R] > 0) {
        ++count;
      }
    }
  }
  return count;
}

static int count_lit_pixels(const image_t* img) {
  return count_lit_pixels_in_rect(img, 0, 0, img->width, img->height);
}

// Count pixels in the full image whose given channel (0=B,1=G,2=R,3=A) is non-zero.
static int count_channel_pixels(const image_t* img, int channel) {
  int count = 0;
  for (int y = 0; y < img->height; ++y) {
    for (int x = 0; x < img->width; ++x) {
      if (img->pixels[y * img->byte_stride + x * 4 + channel] > 0) {
        ++count;
      }
    }
  }
  return count;
}

//-------------------------------------------------------------------------------------------------
// Tests.
//-------------------------------------------------------------------------------------------------

// Image dimensions shared across most test cases. Wide enough for a typical text run, tall enough
// for a 30px font with descenders.
#define IMG_W 400
#define IMG_H 80

// Baseline y: leave room above for cap height and below for descenders.
#define BASELINE 50

TEST_MAIN("text renderer") {
  TEST_CASE("Initialization") {
    // text_create with NULL font name should fall back to a system font.
    text_renderer_t* txt = text_renderer_create(NULL, 20);
    CHECK(txt != NULL);
    CHECK_EQ_INT(text_renderer_font_size(txt), 20);
    text_renderer_destroy(txt);

    // text_destroy must handle NULL gracefully.
    text_renderer_destroy(NULL);
    CHECK(true);
  }

  TEST_CASE("Empty and NULL input handling") {
    text_renderer_t* txt = text_renderer_create(NULL, 20);
    image_t* img = image_create(IMG_W, IMG_H, NULL, 0);

    // Drawing the empty string must leave the image blank.
    clear_image(img);
    text_renderer_draw_string(
        txt, img, "", 0, BASELINE, COLOR_WHITE, TEXT_ANCHOR_LEFT, TEXT_DIR_LTR, NULL, NULL);
    CHECK_EQ_INT(count_lit_pixels(img), 0);

    // left/right outputs for an empty string must equal the anchor x.
    int left, right;
    text_renderer_draw_string(
        txt, img, "", 50, BASELINE, COLOR_WHITE, TEXT_ANCHOR_LEFT, TEXT_DIR_LTR, &left, &right);
    CHECK_EQ_INT(left, 50);
    CHECK_EQ_INT(right, 50);

    // NULL renderer: must be a no-op (no crash, no ink).
    clear_image(img);
    text_renderer_draw_string(
        NULL, img, "Hello", 0, BASELINE, COLOR_WHITE, TEXT_ANCHOR_LEFT, TEXT_DIR_LTR, NULL, NULL);
    CHECK_EQ_INT(count_lit_pixels(img), 0);

    // NULL image: must not crash.
    text_renderer_draw_string(
        txt, NULL, "Hello", 0, BASELINE, COLOR_WHITE, TEXT_ANCHOR_LEFT, TEXT_DIR_LTR, NULL, NULL);
    CHECK(true);

    // NULL string: must not crash.
    clear_image(img);
    text_renderer_draw_string(
        txt, img, NULL, 0, BASELINE, COLOR_WHITE, TEXT_ANCHOR_LEFT, TEXT_DIR_LTR, NULL, NULL);
    CHECK_EQ_INT(count_lit_pixels(img), 0);

    image_destroy(img);
    text_renderer_destroy(txt);
  }

  TEST_CASE("Ink coverage") {
    text_renderer_t* txt = text_renderer_create(NULL, 20);
    image_t* img = image_create(IMG_W, IMG_H, NULL, 0);

    // A non-empty ASCII string must produce ink somewhere in the image.
    clear_image(img);
    text_renderer_draw_string(
        txt, img, "Hello", 0, BASELINE, COLOR_WHITE, TEXT_ANCHOR_LEFT, TEXT_DIR_LTR, NULL, NULL);
    CHECK(count_lit_pixels(img) > 0);

    // More characters must produce more ink than fewer characters.
    clear_image(img);
    text_renderer_draw_string(
        txt, img, "I", 0, BASELINE, COLOR_WHITE, TEXT_ANCHOR_LEFT, TEXT_DIR_LTR, NULL, NULL);
    int ink_one = count_lit_pixels(img);

    clear_image(img);
    text_renderer_draw_string(
        txt, img, "MMMMMMMM", 0, BASELINE, COLOR_WHITE, TEXT_ANCHOR_LEFT, TEXT_DIR_LTR, NULL, NULL);
    int ink_many = count_lit_pixels(img);

    CHECK(ink_many > ink_one);

    // A larger font must produce more ink than a smaller font for the same string.
    text_renderer_t* small_font = text_renderer_create(NULL, 10);
    text_renderer_t* large_font = text_renderer_create(NULL, 30);

    clear_image(img);
    text_renderer_draw_string(small_font,
                              img,
                              "Hello",
                              0,
                              BASELINE,
                              COLOR_WHITE,
                              TEXT_ANCHOR_LEFT,
                              TEXT_DIR_LTR,
                              NULL,
                              NULL);
    int ink_small = count_lit_pixels(img);

    clear_image(img);
    text_renderer_draw_string(large_font,
                              img,
                              "Hello",
                              0,
                              BASELINE,
                              COLOR_WHITE,
                              TEXT_ANCHOR_LEFT,
                              TEXT_DIR_LTR,
                              NULL,
                              NULL);
    int ink_large = count_lit_pixels(img);

    CHECK(ink_large > ink_small);

    text_renderer_destroy(small_font);
    text_renderer_destroy(large_font);
    image_destroy(img);
    text_renderer_destroy(txt);
  }

  TEST_CASE("UTF-8 rendering") {
    text_renderer_t* txt = text_renderer_create(NULL, 20);
    image_t* img = image_create(IMG_W, IMG_H, NULL, 0);

    // Multi-byte UTF-8 characters must produce ink.
    clear_image(img);
    text_renderer_draw_string(
        txt, img, "åäö", 0, BASELINE, COLOR_WHITE, TEXT_ANCHOR_LEFT, TEXT_DIR_LTR, NULL, NULL);
    CHECK(count_lit_pixels(img) > 0);

    // The codepoint advance for two identical multi-byte characters must be roughly twice the
    // advance for one: verifies the UTF-8 decoder steps by codepoint rather than by byte.
    int left1, right1, left2, right2;
    text_renderer_draw_string(
        txt, img, "å", 0, BASELINE, COLOR_WHITE, TEXT_ANCHOR_LEFT, TEXT_DIR_LTR, &left1, &right1);
    int width1 = right1 - left1;
    text_renderer_draw_string(
        txt, img, "åå", 0, BASELINE, COLOR_WHITE, TEXT_ANCHOR_LEFT, TEXT_DIR_LTR, &left2, &right2);
    int width2 = right2 - left2;

    // "åå" must have a width of exactly 2 × width("å").
    CHECK_EQ_INT(width2, width1 * 2);

    image_destroy(img);
    text_renderer_destroy(txt);
  }

  TEST_CASE("Anchor and layout bounds") {
    text_renderer_t* txt = text_renderer_create(NULL, 20);
    image_t* img = image_create(IMG_W, IMG_H, NULL, 0);
    clear_image(img);
    int left, right;

    // LEFT anchor at x=0: left output must be 0 and text must extend rightward.
    text_renderer_draw_string(
        txt, img, "Hello", 0, BASELINE, COLOR_WHITE, TEXT_ANCHOR_LEFT, TEXT_DIR_LTR, &left, &right);
    CHECK_EQ_INT(left, 0);
    CHECK(right > 0);

    // RIGHT anchor at x=IMG_W: right output must equal IMG_W and text extends leftward.
    text_renderer_draw_string(txt,
                              img,
                              "Hello",
                              IMG_W,
                              BASELINE,
                              COLOR_WHITE,
                              TEXT_ANCHOR_RIGHT,
                              TEXT_DIR_LTR,
                              &left,
                              &right);
    CHECK_EQ_INT(right, IMG_W);
    CHECK(left < IMG_W);

    // CENTER anchor at x=IMG_W/2: text straddles the anchor point.
    text_renderer_draw_string(txt,
                              img,
                              "Hello",
                              IMG_W / 2,
                              BASELINE,
                              COLOR_WHITE,
                              TEXT_ANCHOR_CENTER,
                              TEXT_DIR_LTR,
                              &left,
                              &right);
    CHECK(left < IMG_W / 2);
    CHECK(right > IMG_W / 2);

    // Verify that the LEFT/RIGHT/CENTER anchors produce ink in the expected image region. "Hello"
    // at 20px is well under 200px wide, so:
    //   LEFT at x=5   → ink in the left half  [0, IMG_W/2)
    //   RIGHT at x=IMG_W-5 → ink in the right half [IMG_W/2, IMG_W)
    const int half = IMG_W / 2;

    clear_image(img);
    text_renderer_draw_string(
        txt, img, "Hello", 5, BASELINE, COLOR_WHITE, TEXT_ANCHOR_LEFT, TEXT_DIR_LTR, NULL, NULL);
    CHECK(count_lit_pixels_in_rect(img, 0, 0, half, IMG_H) >
          count_lit_pixels_in_rect(img, half, 0, half, IMG_H));

    clear_image(img);
    text_renderer_draw_string(txt,
                              img,
                              "Hello",
                              IMG_W - 5,
                              BASELINE,
                              COLOR_WHITE,
                              TEXT_ANCHOR_RIGHT,
                              TEXT_DIR_LTR,
                              NULL,
                              NULL);
    CHECK(count_lit_pixels_in_rect(img, half, 0, half, IMG_H) >
          count_lit_pixels_in_rect(img, 0, 0, half, IMG_H));

    // CENTER at midpoint: ink must be present on both sides of the midpoint.
    clear_image(img);
    text_renderer_draw_string(txt,
                              img,
                              "MMMMMM",
                              half,
                              BASELINE,
                              COLOR_WHITE,
                              TEXT_ANCHOR_CENTER,
                              TEXT_DIR_LTR,
                              NULL,
                              NULL);
    CHECK(count_lit_pixels_in_rect(img, 0, 0, half, IMG_H) > 0);
    CHECK(count_lit_pixels_in_rect(img, half, 0, half, IMG_H) > 0);

    image_destroy(img);
    text_renderer_destroy(txt);
  }

  TEST_CASE("Color rendering") {
    text_renderer_t* txt = text_renderer_create(NULL, 20);
    image_t* img = image_create(IMG_W, IMG_H, NULL, 0);

    // Red text (0xFF0000FF: r=255, g=0, b=0) on a black background must light up only the R channel
    // (index 2 in BGRA); B and G must stay zero.
    clear_image(img);
    text_renderer_draw_string(
        txt, img, "Hello", 0, BASELINE, COLOR_RED, TEXT_ANCHOR_LEFT, TEXT_DIR_LTR, NULL, NULL);
    CHECK(count_channel_pixels(img, CH_R) > 0);
    CHECK_EQ_INT(count_channel_pixels(img, CH_G), 0);
    CHECK_EQ_INT(count_channel_pixels(img, CH_B), 0);

    // Blue text (0x0000FFFF: r=0, g=0, b=255) must light up only the B channel (index 0 in BGRA); G
    // and R must stay zero.
    clear_image(img);
    text_renderer_draw_string(
        txt, img, "Hello", 0, BASELINE, COLOR_BLUE, TEXT_ANCHOR_LEFT, TEXT_DIR_LTR, NULL, NULL);
    CHECK(count_channel_pixels(img, CH_B) > 0);
    CHECK_EQ_INT(count_channel_pixels(img, CH_G), 0);
    CHECK_EQ_INT(count_channel_pixels(img, CH_R), 0);

    image_destroy(img);
    text_renderer_destroy(txt);
  }

  TEST_CASE("Glyph clipping") {
    text_renderer_t* txt = text_renderer_create(NULL, 20);
    image_t* img = image_create(IMG_W, IMG_H, NULL, 0);
    int left, right;

    // Measure the logical advance width of "Hello" at this font/size for reuse below.
    text_renderer_draw_string(
        txt, img, "Hello", 0, BASELINE, COLOR_WHITE, TEXT_ANCHOR_LEFT, TEXT_DIR_LTR, &left, &right);
    const int text_width = right - left;

    // Partial right-edge clipping: text starts 20px from the right edge, so most of it overflows.
    // Overflowing pixels must NOT wrap around and appear at x positions less than the text start.
    clear_image(img);
    text_renderer_draw_string(txt,
                              img,
                              "Hello World!",
                              IMG_W - 20,
                              BASELINE,
                              COLOR_WHITE,
                              TEXT_ANCHOR_LEFT,
                              TEXT_DIR_LTR,
                              NULL,
                              NULL);
    // Nothing should appear more than 10px to the left of the text's anchor x (a generous margin
    // that covers any negative left bearing in the first glyph).
    CHECK_EQ_INT(count_lit_pixels_in_rect(img, 0, 0, IMG_W - 30, IMG_H), 0);
    // The first glyph(s) must be at least partially visible near the right edge.
    CHECK(count_lit_pixels_in_rect(img, IMG_W - 30, 0, 30, IMG_H) > 0);

    // Completely off screen to the right: no pixels painted; bounds still reflect the real width.
    clear_image(img);
    text_renderer_draw_string(txt,
                              img,
                              "Hello",
                              IMG_W + 100,
                              BASELINE,
                              COLOR_WHITE,
                              TEXT_ANCHOR_LEFT,
                              TEXT_DIR_LTR,
                              &left,
                              &right);
    CHECK_EQ_INT(count_lit_pixels(img), 0);
    CHECK_EQ_INT(left, IMG_W + 100);
    CHECK_EQ_INT(right - left, text_width);  // logical width is position-independent

    // Completely off screen to the left (RIGHT anchor puts right=-50, entirely before x=0): no
    // pixels painted; bounds still reflect the real width.
    clear_image(img);
    text_renderer_draw_string(txt,
                              img,
                              "Hello",
                              -50,
                              BASELINE,
                              COLOR_WHITE,
                              TEXT_ANCHOR_RIGHT,
                              TEXT_DIR_LTR,
                              &left,
                              &right);
    CHECK_EQ_INT(count_lit_pixels(img), 0);
    CHECK_EQ_INT(right, -50);
    CHECK_EQ_INT(right - left, text_width);  // same logical width

    // Vertical bottom clipping: baseline well past the bottom of the image — must not crash.
    clear_image(img);
    text_renderer_draw_string(
        txt, img, "Hello", 0, IMG_H + 20, COLOR_WHITE, TEXT_ANCHOR_LEFT, TEXT_DIR_LTR, NULL, NULL);
    CHECK(true);

    // Vertical top clipping: baseline at y=1 means most cap height is above the image row 0 — must
    // not crash.
    clear_image(img);
    text_renderer_draw_string(
        txt, img, "Hello", 0, 1, COLOR_WHITE, TEXT_ANCHOR_LEFT, TEXT_DIR_LTR, NULL, NULL);
    CHECK(true);

    image_destroy(img);
    text_renderer_destroy(txt);
  }

  TEST_CASE("RTL detection") {
    text_renderer_t* txt = text_renderer_create(NULL, 20);

    // LTR languages.
    CHECK(!text_renderer_is_rtl(txt, "Hello"));
    CHECK(!text_renderer_is_rtl(txt, "Hola"));
    CHECK(!text_renderer_is_rtl(txt, "こんにちは"));

    // RTL languages.
    CHECK(text_renderer_is_rtl(txt, "مرحبا"));
    CHECK(text_renderer_is_rtl(txt, "שלום"));

    // Whitespace before RTL text must not confuse detection.
    CHECK(text_renderer_is_rtl(txt, "  مرحبا"));
    CHECK(text_renderer_is_rtl(txt, "\tשלום"));

    // NULL and empty input must return false.
    CHECK(!text_renderer_is_rtl(NULL, "مرحبا"));
    CHECK(!text_renderer_is_rtl(txt, NULL));
    CHECK(!text_renderer_is_rtl(txt, ""));
    CHECK(!text_renderer_is_rtl(txt, "  "));

    text_renderer_destroy(txt);
  }
}
