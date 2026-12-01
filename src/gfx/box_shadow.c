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

#include <gfx/box_shadow.h>

#include <math.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

#ifdef __SSE2__
#include <emmintrin.h>
#elif defined(__ARM_NEON)
#include <arm_neon.h>
#endif

#include <gfx/gfx.h>

#include "gfx_internal.h"

//-------------------------------------------------------------------------------------------------
// Private.
//-------------------------------------------------------------------------------------------------

struct box_shadow_s {
  int size;           // Shadow size in pixels (>= 0).
  int corner_radius;  // Corner radius of the content in pixels (>= 0).
  uint32_t color;     // Shadow color (RGBA8888, not premultiplied).

  // The cached shadow of a minimal popup (see box_shadow_draw()), or NULL if it has not been
  // rendered yet, and the properties that it was rendered for.
  image_t* patch;
  unsigned patch_corners;
  int patch_radius;
};

static inline float minf(float a, float b) {
  return a < b ? a : b;
}

static inline float maxf(float a, float b) {
  return a > b ? a : b;
}

// A premultiplied shadow color.
typedef struct {
  float b;
  float g;
  float r;
  float a;
} shadow_color_t;

static shadow_color_t premultiply(uint32_t color) {
  const uint32_t a = color & 0xffU;
  return (shadow_color_t){
      .b = (float)((((color >> 8) & 0xffU) * a) + 127U) / 255.0F,
      .g = (float)((((color >> 16) & 0xffU) * a) + 127U) / 255.0F,
      .r = (float)((((color >> 24) & 0xffU) * a) + 127U) / 255.0F,
      .a = (float)a,
  };
}

// x^2 falloff of the shadow at the distance d from the edge of the content: the full color for the
// first pixel outside the edge (d = 0.5), and zero one pixel beyond the outermost shadow pixel
// (d = size + 0.5).
static float falloff(int size, float inv_size, float d) {
  const float f1 = minf(maxf(((float)size + 0.5F - d) * inv_size, 0.0F), 1.0F);
  return f1 * f1;
}

// Signed distance from a point to the edge of a rectangle with rounded corners (negative inside).
// Only the corner of the quadrant that contains the point is used.
static float rounded_rect_distance(float px,
                                   float py,
                                   float cx,
                                   float cy,
                                   float half_w,
                                   float half_h,
                                   float radius) {
  const float qx = fabsf(px - cx) - (half_w - radius);
  const float qy = fabsf(py - cy) - (half_h - radius);
  const float ox = maxf(qx, 0.0F);
  const float oy = maxf(qy, 0.0F);
  const float outside = sqrtf((ox * ox) + (oy * oy));
  const float inside = minf(maxf(qx, qy), 0.0F);
  return outside + inside - radius;
}

// Draw the shadow by evaluating every pixel (slow).
static void render_shadow(const box_shadow_t* self, image_t* img, unsigned corners) {
  int left;
  int right;
  int top;
  int bottom;
  box_shadow_extents(self, corners, &left, &right, &top, &bottom);
  const int size = self->size;
  const uint32_t color = self->color;

  const int x0 = left;
  const int y0 = top;
  const int width = img->width - left - right;
  const int height = img->height - top - bottom;
  if (size <= 0 || width <= 0 || height <= 0) {
    return;
  }

  // The same radius clamping as in gfx_round_corners().
  int radius = self->corner_radius;
  if (radius > width / 2) {
    radius = width / 2;
  }
  if (radius > height / 2) {
    radius = height / 2;
  }

  const shadow_color_t premul = premultiply(color);

  const float half_w = 0.5F * (float)width;
  const float half_h = 0.5F * (float)height;
  const float cx = (float)x0 + half_w;
  const float cy = (float)y0 + half_h;
  const float inv_size = 1.0F / (float)size;

  for (int y = 0; y < img->height; ++y) {
    uint8_t* row = &img->pixels[(ptrdiff_t)y * img->byte_stride];
    const float py = (float)y + 0.5F;
    const bool top_half = py < cy;
    const unsigned left_corner = top_half ? GFX_CORNER_TOP_LEFT : GFX_CORNER_BOTTOM_LEFT;
    const unsigned right_corner = top_half ? GFX_CORNER_TOP_RIGHT : GFX_CORNER_BOTTOM_RIGHT;
    const bool row_in_content = y >= y0 && y < y0 + height;
    const bool row_in_corner = y < y0 + radius || y >= y0 + height - radius;

    for (int x = 0; x < img->width; ++x) {
      const bool in_content = row_in_content && x >= x0 && x < x0 + width;
      const float px = (float)x + 0.5F;
      const unsigned corner = px < cx ? left_corner : right_corner;
      const bool rounded = (corners & corner) != 0U && radius > 0;

      // The shadow is never drawn behind the content. The only content pixels that get a share of
      // the shadow are the anti-aliased edge pixels of the rounded corners, so skip the rest.
      if (in_content) {
        if (!row_in_corner) {
          x = x0 + width - 1;
          continue;
        }
        if (x >= x0 + radius && x < x0 + width - radius) {
          x = x0 + width - radius - 1;
          continue;
        }
        if (!rounded) {
          continue;
        }
      }

      const float r = rounded ? (float)radius : 0.0F;
      const float d = rounded_rect_distance(px, py, cx, cy, half_w, half_h, r);

      // The part of the pixel that is not covered by the content (the complement of the coverage
      // in gfx_round_corners()): one outside of the edge, and zero inside of it.
      const float uncovered = in_content ? minf(d + 0.5F, 1.0F) : 1.0F;
      if (uncovered <= 0.0F) {
        continue;
      }

      const float f = falloff(size, inv_size, d) * uncovered;

      uint8_t* pixel = &row[(ptrdiff_t)x * 4];
      const uint32_t s[4] = {(uint32_t)((premul.b * f) + 0.5F),
                             (uint32_t)((premul.g * f) + 0.5F),
                             (uint32_t)((premul.r * f) + 0.5F),
                             (uint32_t)((premul.a * f) + 0.5F)};
      if (!in_content) {
        // The shadow area holds no content: replace the pixel.
        store32(pixel, pack_pixel(s[0], s[1], s[2], s[3]));
      } else {
        // Add the shadow to the uncovered part of the (premultiplied) edge pixel.
        for (int c = 0; c < 4; ++c) {
          const uint32_t sum = (uint32_t)pixel[c] + s[c];
          pixel[c] = (uint8_t)(sum > 255U ? 255U : sum);
        }
      }
    }
  }
}

static inline uint32_t saturate_lanes(uint32_t v) {
  uint32_t ovf = (v >> 8) & 0x00010001U;     // 1 in each lane that overflowed
  return (v | (ovf * 0xffU)) & 0x00ff00ffU;  // set low byte to 0xff on overflow
}

static inline uint32_t add_colors_saturating(uint32_t a, uint32_t b) {
  // "Fake" 32-bit SIMD.
  uint32_t even = (a & 0x00ff00ffU) + (b & 0x00ff00ffU);
  uint32_t odd = ((a >> 8) & 0x00ff00ffU) + ((b >> 8) & 0x00ff00ffU);
  return saturate_lanes(even) | (saturate_lanes(odd) << 8);
}

// Add a row of pixels to another (saturating).
static void add_row_saturating(uint8_t* dst, const uint8_t* src, int count) {
  for (int i = 0; i < count; ++i) {
    store32(dst, add_colors_saturating(load32(dst), load32(src)));
    src += 4;
    dst += 4;
  }
}

static inline void copy_4_pixels(uint8_t* dst, const uint8_t* src) {
#ifdef __SSE2__
  _mm_storeu_si128((__m128i*)dst, _mm_loadu_si128((const __m128i*)src));
#elif defined(__ARM_NEON)
  vst1q_u8(dst, vld1q_u8(src));
#else
  // This gets optimized by the compiler since the size is known. E.g. GCC expands it to a
  // 128-bit SIMD load+store operation.
  memcpy(dst, src, 16);
#endif
}

static inline void copy_row(uint8_t* dst, const uint8_t* src, int count) {
  // Fast path if we are copying at least four pixels.
  if (count >= 4) {
    int k = 0;
    for (; k + 4 <= count; k += 4) {
      copy_4_pixels(&dst[(ptrdiff_t)k * 4], &src[(ptrdiff_t)k * 4]);
    }
    if (k < count) {
      // We do an overlapping copy of the last four pixels, even if there are only 1, 2, or 3 pixels
      // left in the tail.
      copy_4_pixels(&dst[(ptrdiff_t)(count - 4) * 4], &src[(ptrdiff_t)(count - 4) * 4]);
    }
    return;
  }

  // Slow path if we are copying less than four pixels.
  for (int k = 0; k < count; ++k) {
    dst[0] = src[0];
    dst[1] = src[1];
    dst[2] = src[2];
    dst[3] = src[3];
    src += 4;
    dst += 4;
  }
}

//-------------------------------------------------------------------------------------------------
// Public API.
//-------------------------------------------------------------------------------------------------

box_shadow_t* box_shadow_create(void) {
  return calloc(1, sizeof(box_shadow_t));
}

void box_shadow_destroy(box_shadow_t* self) {
  if (self == NULL) {
    return;
  }
  image_destroy(self->patch);
  free(self);
}

void box_shadow_configure(box_shadow_t* self, int size, int corner_radius, uint32_t color) {
  if (self == NULL) {
    return;
  }
  if (size < 0) {
    size = 0;
  }
  if (corner_radius < 0) {
    corner_radius = 0;
  }
  if (size == self->size && corner_radius == self->corner_radius && color == self->color) {
    return;
  }

  self->size = size;
  self->corner_radius = corner_radius;
  self->color = color;

  // The cached shadow is no longer valid.
  image_destroy(self->patch);
  self->patch = NULL;
}

int box_shadow_corner_radius(const box_shadow_t* self) {
  return (self != NULL) ? self->corner_radius : 0;
}

void box_shadow_extents(const box_shadow_t* self,
                        unsigned corners,
                        int* left,
                        int* right,
                        int* top,
                        int* bottom) {
  if (left == NULL || right == NULL || top == NULL || bottom == NULL) {
    return;
  }
  const int size = (self != NULL) ? self->size : 0;

  *left = size;
  *right = size;
  *top = ((corners & GFX_CORNERS_TOP) != 0U) ? size : 0;
  *bottom = ((corners & GFX_CORNERS_BOTTOM) != 0U) ? size : 0;
}

void box_shadow_draw(box_shadow_t* self, image_t* img, unsigned corners) {
  if (self == NULL || img == NULL || img->pixels == NULL) {
    return;
  }

  int left;
  int right;
  int top;
  int bottom;
  box_shadow_extents(self, corners, &left, &right, &top, &bottom);
  const int width = img->width - left - right;
  const int height = img->height - top - bottom;
  if (self->size <= 0 || width <= 0 || height <= 0) {
    return;
  }

  // The same radius clamping as in gfx_round_corners().
  int radius = self->corner_radius;
  if (radius > width / 2) {
    radius = width / 2;
  }
  if (radius > height / 2) {
    radius = height / 2;
  }

  // The shadow is cached as a "patch": the shadow of a minimal popup, whose content is one pixel
  // wider and higher than its rounded corners. Its center row and column thus hold the pixels of
  // the straight edges, and its content pixels hold the share of the shadow in the anti-aliased
  // edge pixels of the rounded corners (as it is rendered on transparent content).
  if (self->patch == NULL || self->patch_corners != corners || self->patch_radius != radius) {
    const int content_size = (2 * radius) + 1;
    image_destroy(self->patch);
    self->patch = image_create(left + right + content_size, top + bottom + content_size, NULL, 0);
    if (self->patch == NULL) {
      render_shadow(self, img, corners);
      return;
    }
    memset(self->patch->pixels, 0, (size_t)self->patch->byte_stride * (size_t)self->patch->height);
    render_shadow(self, self->patch, corners);
    self->patch_corners = corners;
    self->patch_radius = radius;
  }
  const image_t* patch = self->patch;

  // Draw the patch with its center row and column stretched to the size of the image.
  const int left_width = left + radius;
  const int right_width = right + radius;
  const int center_row = top + radius;
  for (int y = 0; y < img->height; ++y) {
    int src_y = center_row;
    if (y < center_row) {
      src_y = y;
    } else if (y >= (img->height - bottom - radius)) {
      src_y = patch->height - (img->height - y);
    }
    const uint8_t* src = &patch->pixels[(ptrdiff_t)src_y * patch->byte_stride];
    const uint8_t* src_right = &src[(ptrdiff_t)(patch->width - right_width) * 4];
    uint8_t* dst = &img->pixels[(ptrdiff_t)y * img->byte_stride];
    uint8_t* dst_right = &dst[(ptrdiff_t)(img->width - right_width) * 4];

    if (y < top || y >= (img->height - bottom)) {
      // Above or below the content: the row holds no content, so replace the pixels.
      copy_row(dst, src, left_width);
      fill_row(&dst[(ptrdiff_t)left_width * 4],
               load32(&src[(ptrdiff_t)left_width * 4]),
               img->width - left_width - right_width);
      copy_row(dst_right, src_right, right_width);
    } else {
      // Replace the pixels to the left and to the right of the content.
      copy_row(dst, src, left);
      copy_row(&dst_right[(ptrdiff_t)radius * 4], &src_right[(ptrdiff_t)radius * 4], right);

      // The shadow is never drawn behind the content: it is only added to the (premultiplied)
      // edge pixels of the rounded corners.
      if (src_y != center_row) {
        add_row_saturating(&dst[(ptrdiff_t)left * 4], &src[(ptrdiff_t)left * 4], radius);
        add_row_saturating(dst_right, src_right, radius);
      }
    }
  }
}

void box_shadow_draw_edge(const box_shadow_t* self, image_t* img, bool down) {
  if (self == NULL || img == NULL || img->pixels == NULL || self->size <= 0) {
    return;
  }

  const shadow_color_t premul = premultiply(self->color);
  const float inv_size = 1.0F / (float)self->size;
  for (int y = 0; y < img->height; ++y) {
    const int distance = down ? y : img->height - 1 - y;
    const float f = falloff(self->size, inv_size, (float)distance + 0.5F);
    const uint32_t pixel = pack_pixel((uint32_t)((premul.b * f) + 0.5F),
                                      (uint32_t)((premul.g * f) + 0.5F),
                                      (uint32_t)((premul.r * f) + 0.5F),
                                      (uint32_t)((premul.a * f) + 0.5F));
    uint8_t* row = &img->pixels[(ptrdiff_t)y * img->byte_stride];
    for (int x = 0; x < img->width; ++x) {
      store32(&row[(ptrdiff_t)x * 4], pixel);
    }
  }
}
