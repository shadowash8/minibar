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

#include <gfx/icon_makers.h>
#include <gfx/mask.h>

#include <math.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

// Brightness factor for dimmed (off) icon parts.
#define ICON_DIM_FACTOR 0.4F

//-------------------------------------------------------------------------------------------------
// Helpers for signed distance field (SDF) evaluation.
//-------------------------------------------------------------------------------------------------

static int iabs(int a) {
  return a < 0 ? -a : a;
}

static float clamp(float x) {
  if (x < 0.0F) {
    return 0.0F;
  }
  if (x > 1.0F) {
    return 1.0F;
  }
  return x;
}

static float sdf_point(int x, int y, int px, int py) {
  const int dx = x - px;
  const int dy = y - py;
  return sqrtf((float)((dx * dx) + (dy * dy)));
}

static float sdf_box(int x, int y, float cx, float cy, float w, float h) {
  const float qx = fabsf((float)x - cx) - (w * 0.5F);
  const float qy = fabsf((float)y - cy) - (h * 0.5F);
  const float ox = qx > 0.0F ? qx : 0.0F;
  const float oy = qy > 0.0F ? qy : 0.0F;
  return sqrtf((ox * ox) + (oy * oy));
}

static float sdf_line(int x, int y, float x1, float y1, float x2, float y2) {
  const float px = (float)x - x1;
  const float py = (float)y - y1;
  const float dx = x2 - x1;
  const float dy = y2 - y1;
  const float t = ((px * dx) + (py * dy)) / ((dx * dx) + (dy * dy));
  const float tc = fminf(fmaxf(t, 0.0F), 1.0F);
  const float rx = px - (tc * dx);
  const float ry = py - (tc * dy);
  return sqrtf((rx * rx) + (ry * ry));
}

static float sdf_disc(int x, int y, float cx, float cy, float r) {
  const float dx = (float)x - cx;
  const float dy = (float)y - cy;
  return sqrtf((dx * dx) + (dy * dy)) - r;
}

static float sdf_capsule_h(int x, int y, float x1, float x2, float cy, float r) {
  // Signed distance to a horizontal capsule (a line segment with rounded ends). Negative inside.
  const float px = (float)x;
  const float py = (float)y;
  const float cx = fminf(fmaxf(px, x1), x2);
  const float dx = px - cx;
  const float dy = py - cy;
  return sqrtf((dx * dx) + (dy * dy)) - r;
}

static float sdf_arc90(int x, int y, int cx, int cy, float arc_r) {
  // The arc center is in (cx, cy).
  const int dx = iabs(x - cx);
  const int dy = cy - y;

  if (dx <= dy) {
    // Distance to the circle.
    const float r = sqrtf((float)((dx * dx) + (dy * dy)));
    return fabsf(r - arc_r);
  }

  // Distance to the edge point on the arc.
  const float SQRT2_INV = 0.707106781186547524400844F;
  const float e = SQRT2_INV * arc_r;
  const float dxf = ((float)dx) - e;
  const float dyf = ((float)dy) - e;
  return sqrtf((dxf * dxf) + (dyf * dyf));
}

static float sdf_arc180(int x, int y, float cx, float cy, float arc_r) {
  // The arc center is in (cx, cy).
  const float dx = fabsf((float)x - cx);
  const float dy = cy - (float)y;

  if (dy >= 0.0F) {
    // Distance to the circle.
    const float r = sqrtf((dx * dx) + (dy * dy));
    return fabsf(r - arc_r);
  }

  // Distance to the edge point on the arc.
  const float dxf = dx - arc_r;
  return sqrtf((dxf * dxf) + (dy * dy));
}

static float sdf_arc_inv90(int x, int y, int cx, int cy, float arc_r) {
  // The arc center is in (cx, cy).
  const int dx = iabs(x - cx);
  const int dy = cy - y;

  if (dx >= dy || dy > cy) {
    // Distance to the circle.
    const float r = sqrtf((float)((dx * dx) + (dy * dy)));
    return fabsf(r - arc_r);
  }

  // Distance to the edge point on the arc.
  const float SQRT2_INV = 0.707106781186547524400844F;
  const float e = SQRT2_INV * arc_r;
  const float dxf = ((float)dx) - e;
  const float dyf = ((float)dy) - e;
  return sqrtf((dxf * dxf) + (dyf * dyf));
}

//-------------------------------------------------------------------------------------------------
// Public API.
//-------------------------------------------------------------------------------------------------

mask_t* make_network_icon(int width, int height, icon_style_t style) {
  // Create the icon object.
  mask_t* icon = mask_create(width, height);
  if (icon == NULL) {
    return NULL;
  }

  // Define shape parameters depending on the icon size.
  const float box1_cx = 0.5F * (float)width;
  const float box1_cy = 0.2F * (float)height;
  const float box2_cx = 0.2F * (float)width;
  const float box2_cy = 0.8F * (float)height;
  const float box3_cx = 0.8F * (float)width;
  const float box3_cy = 0.8F * (float)height;
  const float box_w = 0.25F * (float)width;
  const float box_h = 0.2F * (float)height;
  const float line_y = 0.5F * (float)height;
  const float thickness = 0.04F * (float)height;

  // Evaluate the shape for each pixel of the icon.
  for (int y = 0; y < height; ++y) {
    uint8_t* dst = &icon->pixels[(ptrdiff_t)y * width];
    for (int x = 0; x < width; ++x) {
      // Calculate the minimum distance to the different shape parts.
      const float d_box1 = sdf_box(x, y, box1_cx, box1_cy, box_w, box_h);
      const float d_box2 = sdf_box(x, y, box2_cx, box2_cy, box_w, box_h);
      const float d_box3 = sdf_box(x, y, box3_cx, box3_cy, box_w, box_h);
      const float d_line1 = sdf_line(x, y, 0.0F, line_y, (float)width, line_y);
      const float d_line2 = sdf_line(x, y, box1_cx, box1_cy, box1_cx, line_y);
      const float d_line3 = sdf_line(x, y, box2_cx, box2_cy, box2_cx, line_y);
      const float d_line4 = sdf_line(x, y, box3_cx, box3_cy, box3_cx, line_y);

      // The whole network shape (boxes and lines).
      const float d_shape = fminf(fminf(fminf(d_box1, d_box2), fminf(d_box3, d_line1)),
                                  fminf(fminf(d_line2, d_line3), d_line4));

      // Convert the distance to a gray scale value, based on the shape thickness.
      // Note: We add 0.5 to offset the edge to gray scale 128. This gives correct thickness across
      // different icon size.
      float c = clamp((thickness + 0.5F) - d_shape);
      if (style == ICON_STYLE_OFF) {
        c *= ICON_DIM_FACTOR;
      } else if (style == ICON_STYLE_DISCONNECTED) {
        // Draw a slash over the bright icon.
        const float d_slash = sdf_line(x, y, 0.0F, (float)height, (float)width, 0.0F);
        c = fmaxf(c, clamp((thickness + 0.5F) - d_slash));
      }

      *dst++ = (uint8_t)(255.0F * c);
    }
  }

  return icon;
}

mask_t* make_wifi_icon(int width, int height, int num_bars, icon_style_t style) {
  // Create the icon object.
  mask_t* icon = mask_create(width, height);
  if (icon == NULL) {
    return NULL;
  }

  // Define shape parameters depending on the icon size.
  const int cx = width >> 1;
  const int cy = (height * 13) >> 4;
  const float r1 = 0.2F * (float)height;
  const float thickness = 0.05F * (float)height;
  const float point_size_adjust = 0.02F * (float)height;

  // Evaluate the shape for each pixel of the icon.
  for (int y = 0; y < height; ++y) {
    uint8_t* dst = &icon->pixels[(ptrdiff_t)y * width];
    for (int x = 0; x < width; ++x) {
      // Calculate the minimum distance to the different shape parts.
      const float d_0 = sdf_point(x, y, cx, cy) - point_size_adjust;
      const float d_1 = sdf_arc90(x, y, cx, cy, r1 * 1.1F);
      const float d_2 = sdf_arc90(x, y, cx, cy, r1 * 2.1F);
      const float d_3 = sdf_arc90(x, y, cx, cy, r1 * 3.1F);

      float c;
      if (style == ICON_STYLE_OFF) {
        // Dim the whole icon.
        const float d = fminf(fminf(d_0, d_1), fminf(d_2, d_3));
        c = ICON_DIM_FACTOR * clamp((thickness + 0.5F) - d);
      } else if (style == ICON_STYLE_DISCONNECTED) {
        // Draw a bright slash over the full icon.
        const float d = fminf(fminf(d_0, d_1), fminf(d_2, d_3));
        const float d_slash = sdf_line(x, y, 0.0F, (float)height, (float)width, 0.0F);
        c = fmaxf(clamp((thickness + 0.5F) - d), clamp((thickness + 0.5F) - d_slash));
      } else {
        // Calculate the minimum distance to the bright and dim parts.
        float d_bright = d_0;
        float d_dim = 1.0e20F;
        if (num_bars >= 1) {
          d_bright = fminf(d_bright, d_1);
        } else {
          d_dim = fminf(d_dim, d_1);
        }
        if (num_bars >= 2) {
          d_bright = fminf(d_bright, d_2);
        } else {
          d_dim = fminf(d_dim, d_2);
        }
        if (num_bars >= 3) {
          d_bright = fminf(d_bright, d_3);
        } else {
          d_dim = fminf(d_dim, d_3);
        }

        const float c_bright = clamp((thickness + 0.5F) - d_bright);
        const float c_dim = clamp((thickness + 0.5F) - d_dim);
        c = clamp(c_bright + (ICON_DIM_FACTOR * c_dim));
      }

      *dst++ = (uint8_t)(255.0F * c);
    }
  }

  return icon;
}

mask_t* make_power_icon(int width, int height) {
  // Create the icon object.
  mask_t* icon = mask_create(width, height);
  if (icon == NULL) {
    return NULL;
  }

  // Define shape parameters depending on the icon size.
  const int cx = width >> 1;
  const int cy = (height * 8) >> 4;
  const float r = 0.4F * (float)height;
  const float line_y1 = (float)cy - r - (0.05F * (float)height);
  const float line_y2 = (float)cy - (0.05F * (float)height);
  const float thickness = 0.05F * (float)height;

  // Evaluate the shape for each pixel of the icon.
  for (int y = 0; y < height; ++y) {
    uint8_t* dst = &icon->pixels[(ptrdiff_t)y * width];
    for (int x = 0; x < width; ++x) {
      // Calculate the minimum distance to the different shape parts.
      const float d_line = sdf_line(x, y, (float)cx, line_y1, (float)cx, line_y2);
      const float d_circle = sdf_arc_inv90(x, y, cx, cy, r);

      // Closest distance.
      const float d = fminf(d_line, d_circle);

      // Convert the distance to a gray scale value, based on the shape thickness.
      // Note: We add 0.5 to offset the edge to gray scale 128. This gives correct thickness across
      // different icon size.
      const float c = clamp((thickness + 0.5F) - d);

      *dst++ = (uint8_t)(255.0F * c);
    }
  }

  return icon;
}

mask_t* make_restart_icon(int width, int height) {
  // Create the icon object.
  mask_t* icon = mask_create(width, height);
  if (icon == NULL) {
    return NULL;
  }

  // Define shape parameters depending on the icon size. The icon is a clockwise circular arrow: an
  // arc with a 90 degree gap to the right, with an arrow head at the upper end of the arc.
  const float SQRT2_INV = 0.707106781186547524400844F;
  const int cx = width >> 1;
  const int cy = height >> 1;
  const float r = 0.36F * (float)height;
  const float thickness = 0.05F * (float)height;

  // The arrow head is a triangle: its base is centered on the upper end of the arc (along the
  // radius), and its tip is in the clockwise tangent direction (down and to the right).
  const float head_x = (float)cx + (SQRT2_INV * r);
  const float head_y = (float)cy - (SQRT2_INV * r);
  const float head_half_w = 0.22F * (float)height;
  const float head_len = 0.28F * (float)height;
  const float head_edge_len = sqrtf((head_half_w * head_half_w) + (head_len * head_len));

  // Evaluate the shape for each pixel of the icon.
  for (int y = 0; y < height; ++y) {
    uint8_t* dst = &icon->pixels[(ptrdiff_t)y * width];
    for (int x = 0; x < width; ++x) {
      // Distance to the arc (rotated 90 degrees clockwise, so that the gap is to the right).
      const float d_arc = sdf_arc_inv90(cx + (y - cy), cy - (x - cx), cx, cy, r);

      // Signed distance to the arrow head (negative inside), using coordinates along the tangent
      // (u) and the radius (v) of the arc end.
      const float dx = (float)x - head_x;
      const float dy = (float)y - head_y;
      const float u = SQRT2_INV * (dx + dy);
      const float v = SQRT2_INV * (dx - dy);
      const float d_edge =
          ((fabsf(v) * head_len) + (u * head_half_w) - (head_half_w * head_len)) / head_edge_len;
      const float d_head = fmaxf(-u, d_edge);

      // Convert the distances to a gray scale value, based on the shape thickness.
      // Note: We add 0.5 to offset the edge to gray scale 128. This gives correct thickness across
      // different icon size.
      const float c = fmaxf(clamp((thickness + 0.5F) - d_arc), clamp(0.5F - d_head));

      *dst++ = (uint8_t)(255.0F * c);
    }
  }

  return icon;
}

mask_t* make_suspend_icon(int width, int height) {
  // Create the icon object.
  mask_t* icon = mask_create(width, height);
  if (icon == NULL) {
    return NULL;
  }

  // Define shape parameters depending on the icon size. The icon is a circular ring with a pause
  // symbol (two vertical bars) in the middle.
  const float cx = 0.5F * (float)(width - 1);
  const float cy = 0.5F * (float)(height - 1);
  const float r = 0.45F * (float)height;
  const float thickness = 0.05F * (float)height;
  const float bar_dx = 0.13F * (float)height;
  const float bar_dy = 0.16F * (float)height;

  // Evaluate the shape for each pixel of the icon.
  for (int y = 0; y < height; ++y) {
    uint8_t* dst = &icon->pixels[(ptrdiff_t)y * width];
    for (int x = 0; x < width; ++x) {
      // Calculate the minimum distance to the different shape parts.
      const float d_ring = fabsf(sdf_disc(x, y, cx, cy, r));
      const float d_bar1 = sdf_line(x, y, cx - bar_dx, cy - bar_dy, cx - bar_dx, cy + bar_dy);
      const float d_bar2 = sdf_line(x, y, cx + bar_dx, cy - bar_dy, cx + bar_dx, cy + bar_dy);
      const float d = fminf(d_ring, fminf(d_bar1, d_bar2));

      // Convert the distance to a gray scale value, based on the shape thickness.
      // Note: We add 0.5 to offset the edge to gray scale 128. This gives correct thickness across
      // different icon size.
      const float c = clamp((thickness + 0.5F) - d);

      *dst++ = (uint8_t)(255.0F * c);
    }
  }

  return icon;
}

mask_t* make_disc_icon(int width, int height, int cx, int cy, float r) {
  // Create the icon object.
  mask_t* icon = mask_create(width, height);
  if (icon == NULL) {
    return NULL;
  }

  // Evaluate the shape for each pixel of the icon.
  for (int y = 0; y < height; ++y) {
    uint8_t* dst = &icon->pixels[(ptrdiff_t)y * width];
    for (int x = 0; x < width; ++x) {
      // Calculate the minimum distance to the disc center.
      const float d = sdf_point(x, y, cx, cy);

      // Convert the distance to a gray scale value, based on the disc radius.
      // Note: We add 0.5 to offset the edge to gray scale 128. This gives correct thickness across
      // different icon size.
      const float c = clamp((r + 0.5F) - d);

      *dst++ = (uint8_t)(255.0F * c);
    }
  }

  return icon;
}

mask_t* make_m_icon(int width, int height) {
  // Create the icon object.
  mask_t* icon = mask_create(width, height);
  if (icon == NULL) {
    return NULL;
  }

  // Define shape parameters depending on the icon size.
  //
  //        a1  a2
  //      |_-_ _-_
  //      |   |   |
  //      |   |   |
  //     l1  l2   l3
  //
  const float l1_x = (float)width * 0.1F;
  const float l1_y1 = (float)height * 0.1F;
  const float l1_y2 = (float)height * 0.9F;
  const float l2_x = (float)width * 0.5F;
  const float ar = (l2_x - l1_x) * 0.5F;
  const float a1_x = (l1_x + l2_x) * 0.5F;
  const float a1_y = l1_y1 + ar;
  const float l2_y1 = a1_y;
  const float l2_y2 = l1_y2;
  const float l3_x = (float)width * 0.9F;
  const float l3_y1 = l2_y1;
  const float l3_y2 = l2_y2;
  const float a2_x = (l2_x + l3_x) * 0.5F;
  const float a2_y = a1_y;
  const float thickness = 0.08F * (float)height;

  // Evaluate the shape for each pixel of the icon.
  for (int y = 0; y < height; ++y) {
    uint8_t* dst = &icon->pixels[(ptrdiff_t)y * width];
    for (int x = 0; x < width; ++x) {
      // Calculate the minimum distance to the different shape parts.
      const float d_l1 = sdf_line(x, y, l1_x, l1_y1, l1_x, l1_y2);
      const float d_l2 = sdf_line(x, y, l2_x, l2_y1, l2_x, l2_y2);
      const float d_l3 = sdf_line(x, y, l3_x, l3_y1, l3_x, l3_y2);
      const float d_a1 = sdf_arc180(x, y, a1_x, a1_y, ar);
      const float d_a2 = sdf_arc180(x, y, a2_x, a2_y, ar);

      // Closest distance.
      const float d = fminf(fminf(d_l1, d_l2), fminf(d_l3, fminf(d_a1, d_a2)));

      // Convert the distance to a gray scale value, based on the shape thickness.
      // Note: We add 0.5 to offset the edge to gray scale 128. This gives correct thickness across
      // different icon size.
      const float c = clamp((thickness + 0.5F) - d);

      *dst++ = (uint8_t)(255.0F * c);
    }
  }

  return icon;
}

mask_t* make_blank_icon(int width, int height) {
  // Create the icon object.
  mask_t* icon = mask_create(width, height);
  if (icon == NULL) {
    return NULL;
  }

  // Clear all the pixels.
  memset(icon->pixels, 0, (size_t)icon->width * (size_t)icon->height);

  return icon;
}

mask_t* make_onoff_icon(int width, int height, bool on) {
  // Create the icon object.
  mask_t* icon = mask_create(width, height);
  if (icon == NULL) {
    return NULL;
  }

  // Define shape parameters depending on the icon size.
  const float cy = 0.5F * (float)height;
  const float bar_r = 0.45F * (float)height;  // Radius of the track.
  const float btn_r = 0.8F * bar_r;           // The button is slightly smaller than the track.
  float bar_x1 = bar_r;
  float bar_x2 = (float)width - bar_r;
  if (bar_x2 < bar_x1) {
    bar_x1 = bar_x2 = 0.5F * (float)width;
  }

  // The button is positioned to the left (off) or to the right (on).
  const float btn_cx = on ? bar_x2 : bar_x1;

  // Evaluate the shape for each pixel of the icon.
  for (int y = 0; y < height; ++y) {
    uint8_t* dst = &icon->pixels[(ptrdiff_t)y * width];
    for (int x = 0; x < width; ++x) {
      // The background track (semi-grey) and the button (full-bright).
      const float d_bar = sdf_capsule_h(x, y, bar_x1, bar_x2, cy, bar_r);
      const float d_btn = sdf_disc(x, y, btn_cx, cy, btn_r);

      // Convert the distance to a gray scale value.
      // Note: We add 0.5 to offset the edge to gray scale 128. This gives correct thickness across
      // different icon size.
      const float c_bright = clamp(0.5F - d_btn);
      const float c_dim = clamp(0.5F - d_bar);
      const float c = clamp(c_bright + (0.4F * c_dim));

      *dst++ = (uint8_t)(255.0F * c);
    }
  }

  return icon;
}

mask_t* make_check_icon(int width, int height) {
  // Create the icon object.
  mask_t* icon = mask_create(width, height);
  if (icon == NULL) {
    return NULL;
  }

  // Define shape parameters depending on the icon size. The check mark consists of two strokes that
  // meet in a vertex (v1 = short stroke start, v2 = vertex, v3 = long stroke end).
  const float v1_x = 0.15F * (float)width;
  const float v1_y = 0.55F * (float)height;
  const float v2_x = 0.4F * (float)width;
  const float v2_y = 0.8F * (float)height;
  const float v3_x = 0.85F * (float)width;
  const float v3_y = 0.2F * (float)height;
  const float thickness = 0.06F * (float)height;

  // Evaluate the shape for each pixel of the icon.
  for (int y = 0; y < height; ++y) {
    uint8_t* dst = &icon->pixels[(ptrdiff_t)y * width];
    for (int x = 0; x < width; ++x) {
      // Calculate the minimum distance to the different shape parts.
      const float d_short = sdf_line(x, y, v1_x, v1_y, v2_x, v2_y);
      const float d_long = sdf_line(x, y, v2_x, v2_y, v3_x, v3_y);
      const float d = fminf(d_short, d_long);

      // Convert the distance to a gray scale value, based on the shape thickness.
      // Note: We add 0.5 to offset the edge to gray scale 128. This gives correct thickness across
      // different icon size.
      const float c = clamp((thickness + 0.5F) - d);

      *dst++ = (uint8_t)(255.0F * c);
    }
  }

  return icon;
}

mask_t* make_submenu_icon(int width, int height) {
  // Create the icon object.
  mask_t* icon = mask_create(width, height);
  if (icon == NULL) {
    return NULL;
  }

  // Define shape parameters depending on the icon size. The icon is a chevron that points to the
  // right.
  const float v1_x = 0.35F * (float)width;
  const float v1_y = 0.2F * (float)height;
  const float v2_x = 0.65F * (float)width;
  const float v2_y = 0.5F * (float)height;
  const float v3_x = 0.35F * (float)width;
  const float v3_y = 0.8F * (float)height;
  const float thickness = 0.06F * (float)height;

  // Evaluate the shape for each pixel of the icon.
  for (int y = 0; y < height; ++y) {
    uint8_t* dst = &icon->pixels[(ptrdiff_t)y * width];
    for (int x = 0; x < width; ++x) {
      // Calculate the minimum distance to the different shape parts.
      const float d_upper = sdf_line(x, y, v1_x, v1_y, v2_x, v2_y);
      const float d_lower = sdf_line(x, y, v2_x, v2_y, v3_x, v3_y);
      const float d = fminf(d_upper, d_lower);

      // Convert the distance to a gray scale value, based on the shape thickness.
      const float c = clamp((thickness + 0.5F) - d);

      *dst++ = (uint8_t)(255.0F * c);
    }
  }

  return icon;
}

mask_t* make_search_icon(int width, int height) {
  // Create the icon object.
  mask_t* icon = mask_create(width, height);
  if (icon == NULL) {
    return NULL;
  }

  // Define shape parameters depending on the icon size. The looking glass consists of a circular
  // ring (the lens) and a straight handle pointing down-right at a 45 degree angle.
  const float cx = 0.42F * (float)width;
  const float cy = 0.42F * (float)height;
  const float r = 0.28F * (float)height;
  const float thickness = 0.07F * (float)height;
  const float SQRT1_2 = 0.707106781186547524400844F;
  const float handle_x1 = cx + (SQRT1_2 * r);
  const float handle_y1 = cy + (SQRT1_2 * r);
  const float handle_len = 0.3F * (float)height;
  const float handle_x2 = handle_x1 + (SQRT1_2 * handle_len);
  const float handle_y2 = handle_y1 + (SQRT1_2 * handle_len);

  // Evaluate the shape for each pixel of the icon.
  for (int y = 0; y < height; ++y) {
    uint8_t* dst = &icon->pixels[(ptrdiff_t)y * width];
    for (int x = 0; x < width; ++x) {
      // Calculate the minimum distance to the different shape parts.
      const float d_ring = fabsf(sdf_disc(x, y, cx, cy, r));
      const float d_handle = sdf_line(x, y, handle_x1, handle_y1, handle_x2, handle_y2);

      // Closest distance.
      const float d = fminf(d_ring, d_handle);

      // Convert the distance to a gray scale value, based on the shape thickness.
      // Note: We add 0.5 to offset the edge to gray scale 128. This gives correct thickness across
      // different icon size.
      const float c = clamp((thickness + 0.5F) - d);

      *dst++ = (uint8_t)(255.0F * c);
    }
  }

  return icon;
}

mask_t* make_lock_icon(int width, int height) {
  // Create the icon object.
  mask_t* icon = mask_create(width, height);
  if (icon == NULL) {
    return NULL;
  }

  // Define shape parameters depending on the icon size. The padlock consists of a filled
  // rectangular body and a shackle (a half circle on top of two vertical legs).
  const float thickness = 0.05F * (float)height;
  const float body_x1 = 0.2F * (float)width;
  const float body_x2 = 0.8F * (float)width;
  const float body_y1 = 0.46F * (float)height;
  const float body_y2 = 0.9F * (float)height;
  const float body_cx = 0.5F * (body_x1 + body_x2);
  const float body_cy = 0.5F * (body_y1 + body_y2);
  const float body_w = (body_x2 - body_x1) - (2.0F * thickness);
  const float body_h = (body_y2 - body_y1) - (2.0F * thickness);
  const float shackle_cx = 0.5F * (float)width;
  const float shackle_r = 0.18F * (float)width;
  const float shackle_cy = (0.11F * (float)height) + thickness + shackle_r;
  const float leg_x1 = shackle_cx - shackle_r;
  const float leg_x2 = shackle_cx + shackle_r;

  // Evaluate the shape for each pixel of the icon.
  for (int y = 0; y < height; ++y) {
    uint8_t* dst = &icon->pixels[(ptrdiff_t)y * width];
    for (int x = 0; x < width; ++x) {
      // Calculate the minimum distance to the different shape parts.
      const float d_body = sdf_box(x, y, body_cx, body_cy, body_w, body_h);
      const float d_arc = sdf_arc180(x, y, shackle_cx, shackle_cy, shackle_r);
      const float d_leg1 = sdf_line(x, y, leg_x1, shackle_cy, leg_x1, body_cy);
      const float d_leg2 = sdf_line(x, y, leg_x2, shackle_cy, leg_x2, body_cy);
      const float d = fminf(fminf(d_body, d_arc), fminf(d_leg1, d_leg2));

      // Convert the distance to a gray scale value, based on the shape thickness.
      // Note: We add 0.5 to offset the edge to gray scale 128. This gives correct thickness across
      // different icon size.
      const float c = clamp((thickness + 0.5F) - d);

      *dst++ = (uint8_t)(255.0F * c);
    }
  }

  return icon;
}

mask_t* make_bell_icon(int width, int height, icon_style_t style) {
  // Create the icon object.
  mask_t* icon = mask_create(width, height);
  if (icon == NULL) {
    return NULL;
  }

  // Define shape parameters depending on the icon size. The bell consists of a dome (a half
  // circle) with flared sides, a rim, a small knob on top and a clapper below the rim.
  const float thickness = 0.05F * (float)height;
  const float cx = 0.5F * (float)width;
  const float dome_r = 0.24F * (float)width;
  const float dome_cy = 0.4F * (float)height;
  const float rim_y = 0.7F * (float)height;
  const float side_x1 = 0.18F * (float)width;
  const float side_x2 = 0.82F * (float)width;
  const float rim_x1 = 0.12F * (float)width;
  const float rim_x2 = 0.88F * (float)width;
  const float knob_y1 = dome_cy - dome_r - (0.08F * (float)height);
  const float knob_y2 = dome_cy - dome_r;
  const float clapper_cy = 0.88F * (float)height;
  const float clapper_r = 0.04F * (float)height;
  const float slash_x1 = 0.1F * (float)width;
  const float slash_x2 = 0.9F * (float)width;
  const float slash_y1 = 0.92F * (float)height;
  const float slash_y2 = 0.08F * (float)height;

  // Evaluate the shape for each pixel of the icon.
  for (int y = 0; y < height; ++y) {
    uint8_t* dst = &icon->pixels[(ptrdiff_t)y * width];
    for (int x = 0; x < width; ++x) {
      // Calculate the minimum distance to the different shape parts.
      const float d_dome = sdf_arc180(x, y, cx, dome_cy, dome_r);
      const float d_side1 = sdf_line(x, y, cx - dome_r, dome_cy, side_x1, rim_y);
      const float d_side2 = sdf_line(x, y, cx + dome_r, dome_cy, side_x2, rim_y);
      const float d_rim = sdf_line(x, y, rim_x1, rim_y, rim_x2, rim_y);
      const float d_knob = sdf_line(x, y, cx, knob_y1, cx, knob_y2);
      const float d_clapper = fmaxf(sdf_disc(x, y, cx, clapper_cy, clapper_r), 0.0F);
      float d =
          fminf(fminf(fminf(d_dome, d_side1), fminf(d_side2, d_rim)), fminf(d_knob, d_clapper));
      if (style == ICON_STYLE_OFF) {
        d = fminf(d, sdf_line(x, y, slash_x1, slash_y1, slash_x2, slash_y2));
      }

      // Convert the distance to a gray scale value, based on the shape thickness.
      float c = clamp((thickness + 0.5F) - d);
      if (style == ICON_STYLE_OFF) {
        c *= ICON_DIM_FACTOR;
      }

      *dst++ = (uint8_t)(255.0F * c);
    }
  }

  return icon;
}

mask_t* make_microphone_icon(int width, int height, icon_style_t style) {
  // Create the icon object.
  mask_t* icon = mask_create(width, height);
  if (icon == NULL) {
    return NULL;
  }

  // Define shape parameters depending on the icon size. The microphone consists of a capsule (the
  // head), a U-shaped holder around its lower part, a stem and a base.
  const float thickness = 0.05F * (float)height;
  const float cx = 0.5F * (float)width;
  const float head_r = 0.13F * (float)height;
  const float head_y1 = (0.08F * (float)height) + head_r;
  const float head_y2 = (0.55F * (float)height) - head_r;
  const float holder_r = 0.25F * (float)height;
  const int holder_cy = (int)(0.42F * (float)height);
  const float stem_y1 = (float)holder_cy + holder_r;
  const float base_y = 0.9F * (float)height;
  const float base_hw = 0.18F * (float)height;

  // Evaluate the shape for each pixel of the icon.
  for (int y = 0; y < height; ++y) {
    uint8_t* dst = &icon->pixels[(ptrdiff_t)y * width];
    for (int x = 0; x < width; ++x) {
      // Calculate the minimum distance to the different shape parts. The holder is the lower half
      // of a circle (an upper half circle, mirrored vertically).
      const float d_head = fabsf(sdf_line(x, y, cx, head_y1, cx, head_y2) - head_r);
      const float d_holder = sdf_arc180(x, (2 * holder_cy) - y, cx, (float)holder_cy, holder_r);
      const float d_stem = sdf_line(x, y, cx, stem_y1, cx, base_y);
      const float d_base = sdf_line(x, y, cx - base_hw, base_y, cx + base_hw, base_y);
      const float d = fminf(fminf(d_head, d_holder), fminf(d_stem, d_base));

      // Convert the distance to a gray scale value, based on the shape thickness.
      float c = clamp((thickness + 0.5F) - d);
      if (style == ICON_STYLE_OFF) {
        c *= ICON_DIM_FACTOR;
      }

      *dst++ = (uint8_t)(255.0F * c);
    }
  }

  return icon;
}

mask_t* make_speaker_icon(int width, int height, int num_waves, icon_style_t style) {
  // Create the icon object.
  mask_t* icon = mask_create(width, height);
  if (icon == NULL) {
    return NULL;
  }

  // Define shape parameters depending on the icon size.
  const float thickness = 0.05F * (float)height;
  const float cy = 0.5F * (float)height;
  const float box_x1 = 0.05F * (float)width;
  const float box_x2 = 0.21F * (float)width;
  const float box_hh = 0.11F * (float)height;  // Half height of the driver box.
  const float cone_x2 = 0.42F * (float)width;
  const float cone_hh = 0.32F * (float)height;  // Half height of the cone mouth.
  const int wave_cx = (int)(0.5F * (float)width);
  const int wave_cy = (int)cy;
  const float wave_r1 = 0.14F * (float)height;
  const float wave_r2 = 0.32F * (float)height;
  const float wave_r3 = 0.50F * (float)height;
  const float cross_x1 = 0.6F * (float)width;
  const float cross_x2 = 0.8F * (float)width;
  const float cross_y1 = 0.5F * ((float)height + cross_x1 - cross_x2);
  const float cross_y2 = cross_y1 + cross_x2 - cross_x1;
  const float slash_x1 = (width >= height) ? 0.5F * (float)(width - height) : 0.0F;
  const float slash_x2 = (width >= height) ? 0.5F * (float)(width + height) : (float)width;
  const float slash_y1 = (height >= width) ? 0.5F * (float)(height + width) : (float)height;
  const float slash_y2 = (height >= width) ? 0.5F * (float)(height - width) : 0.0F;

  // The slanted edge of the cone, from (box_x2, box_hh) to (cone_x2, cone_hh) in folded (|y - cy|)
  // coordinates, and its outward normal.
  const float slant_dx = cone_x2 - box_x2;
  const float slant_dh = cone_hh - box_hh;
  const float slant_len = sqrtf((slant_dx * slant_dx) + (slant_dh * slant_dh));

  // Evaluate the shape for each pixel of the icon.
  for (int y = 0; y < height; ++y) {
    uint8_t* dst = &icon->pixels[(ptrdiff_t)y * width];
    for (int x = 0; x < width; ++x) {
      const float px = (float)x;
      const float fy = fabsf((float)y - cy);

      // The speaker body: a box (the driver) and a trapezoid (the cone).
      const float d_box =
          sdf_box(x, y, (box_x1 + box_x2) * 0.5F, cy, box_x2 - box_x1, box_hh * 2.0F);
      const float d_slant = (((px - box_x2) * -slant_dh) + ((fy - box_hh) * slant_dx)) / slant_len;
      const float d_cone = fmaxf(fmaxf(box_x2 - px, px - cone_x2), d_slant);
      const float d_body = fminf(d_box, fmaxf(d_cone, 0.0F));

      // Convert the distance to a gray scale value, based on the shape thickness.
      float c;
      if (style == ICON_STYLE_OFF) {
        // Dim the whole icon (body and cross).
        const float d_cross_l1 = sdf_line(x, y, cross_x1, cross_y1, cross_x2, cross_y2);
        const float d_cross_l2 = sdf_line(x, y, cross_x1, cross_y2, cross_x2, cross_y1);
        const float d = fminf(d_body, fminf(d_cross_l1, d_cross_l2));
        c = ICON_DIM_FACTOR * clamp((thickness + 0.5F) - d);
      } else {
        // The sound waves: 90 degree arcs opening to the right (sdf_arc90 arcs open upwards, so
        // swap the axes).
        const float d_1 = sdf_arc90(y, -x, wave_cy, -wave_cx, wave_r1);
        const float d_2 = sdf_arc90(y, -x, wave_cy, -wave_cx, wave_r2);
        const float d_3 = sdf_arc90(y, -x, wave_cy, -wave_cx, wave_r3);

        float d_bright = d_body;
        float d_dim = 1.0e20F;
        if (num_waves >= 1) {
          d_bright = fminf(d_bright, d_1);
        } else {
          d_dim = fminf(d_dim, d_1);
        }
        if (num_waves >= 2) {
          d_bright = fminf(d_bright, d_2);
        } else {
          d_dim = fminf(d_dim, d_2);
        }
        if (num_waves >= 3) {
          d_bright = fminf(d_bright, d_3);
        } else {
          d_dim = fminf(d_dim, d_3);
        }

        const float c_bright = clamp((thickness + 0.5F) - d_bright);
        const float c_dim = clamp((thickness + 0.5F) - d_dim);
        c = clamp(c_bright + (ICON_DIM_FACTOR * c_dim));

        if (style == ICON_STYLE_DISCONNECTED) {
          const float d_slash = sdf_line(x, y, slash_x1, slash_y1, slash_x2, slash_y2);
          c = fmaxf(c, clamp((thickness + 0.5F) - d_slash));
        }
      }

      *dst++ = (uint8_t)(255.0F * c);
    }
  }

  return icon;
}

mask_t* make_brightness_icon(int width, int height, int level) {
  if (level < 0) {
    level = 0;
  } else if (level > 2) {
    level = 2;
  }

  // Create the icon object.
  mask_t* icon = mask_create(width, height);
  if (icon == NULL) {
    return NULL;
  }

  // Define shape parameters depending on the icon size. The icon is an outlined circle (or a solid
  // disc at the highest level) with eight rays radiating outwards at 45 degree intervals.
  const float h = (float)height;
  const float cx = 0.5F * (float)(width - 1);
  const float cy = 0.5F * (h - 1.0F);
  const float r = 0.22F * h;
  const float outline_thickness = 0.036F * h;
  const float ray_r1 = 0.35F * h;
  const float ray_r2 = 0.45F * h;
  const float ray_thickness = 0.036F * h;

  // Pre-calculate the ray end points.
  const int NUM_RAYS = 8;
  const float ANGLE_STEP = 0.78539816339744830962F;  // Pi / 4.
  float ray_x1[NUM_RAYS];
  float ray_y1[NUM_RAYS];
  float ray_x2[NUM_RAYS];
  float ray_y2[NUM_RAYS];
  for (int k = 0; k < NUM_RAYS; ++k) {
    const float angle = (float)k * ANGLE_STEP;
    const float dx = cosf(angle);
    const float dy = sinf(angle);
    ray_x1[k] = cx + (dx * ray_r1);
    ray_y1[k] = cy + (dy * ray_r1);
    ray_x2[k] = cx + (dx * ray_r2);
    ray_y2[k] = cy + (dy * ray_r2);
  }

  // Evaluate the shape for each pixel of the icon.
  for (int y = 0; y < height; ++y) {
    uint8_t* dst = &icon->pixels[(ptrdiff_t)y * width];
    for (int x = 0; x < width; ++x) {
      // The rays.
      float d_rays = 1.0e20F;
      for (int k = 0; k < NUM_RAYS; ++k) {
        d_rays = fminf(d_rays, sdf_line(x, y, ray_x1[k], ray_y1[k], ray_x2[k], ray_y2[k]));
      }
      const float c_rays = clamp((ray_thickness + 0.5F) - d_rays);

      // The circle outline is used for the two lower levels, while the highest level is a solid
      // disc of the same radius.
      const float d_disc = sdf_disc(x, y, cx, cy, r);
      float c_outline = 0.0F;
      if (level < 2) {
        c_outline = clamp((outline_thickness + 0.5F) - fabsf(d_disc));
      }

      // The circle fill: none, the left half, or the entire disc.
      const float disc_cov = clamp(0.5F - d_disc);
      float c_fill = 0.0F;
      if (level == 1) {
        c_fill = disc_cov * clamp((cx + 0.5F) - (float)x);
      } else if (level == 2) {
        c_fill = disc_cov;
      }

      const float c = fmaxf(c_rays, fmaxf(c_outline, c_fill));

      *dst++ = (uint8_t)(255.0F * c);
    }
  }

  return icon;
}

mask_t* make_bluetooth_icon(int width, int height, icon_style_t style) {
  // Create the icon object.
  mask_t* icon = mask_create(width, height);
  if (icon == NULL) {
    return NULL;
  }

  // Define shape parameters depending on the icon size. The rune consists of a vertical stem and
  // four diagonal strokes: two that form the right hand side "B" shape and two "arms" that extend
  // to the left of the stem.
  const float cx = 0.5F * (float)(width - 1);
  const float top = 0.08F * (float)height;
  const float bottom = 0.92F * (float)(height - 1);
  const float arm = 0.25F * (bottom - top);
  const float left = cx - arm;
  const float right = cx + arm;
  const float upper = top + arm;
  const float lower = bottom - arm;
  const float thickness = 0.04F * (float)height;

  // The slash that is shown for a disconnected icon.
  const float slash_x1 = cx - (1.4F * arm);
  const float slash_x2 = cx + (1.4F * arm);

  // Evaluate the shape for each pixel of the icon.
  for (int y = 0; y < height; ++y) {
    uint8_t* dst = &icon->pixels[(ptrdiff_t)y * width];
    for (int x = 0; x < width; ++x) {
      // Calculate the minimum distance to the different shape parts.
      float d = sdf_line(x, y, cx, top, cx, bottom);
      d = fminf(d, sdf_line(x, y, cx, top, right, upper));
      d = fminf(d, sdf_line(x, y, right, upper, left, lower));
      d = fminf(d, sdf_line(x, y, left, upper, right, lower));
      d = fminf(d, sdf_line(x, y, right, lower, cx, bottom));

      // Convert the distance to a gray scale value, based on the shape thickness.
      // Note: We add 0.5 to offset the edge to gray scale 128. This gives correct thickness across
      // different icon size.
      float c = clamp((thickness + 0.5F) - d);
      if (style == ICON_STYLE_OFF) {
        // Dim the rune.
        c *= ICON_DIM_FACTOR;
      } else if (style == ICON_STYLE_DISCONNECTED) {
        // Draw a slash across the bright rune.
        const float d_slash = sdf_line(x, y, slash_x1, bottom, slash_x2, top);
        c = fmaxf(c, clamp((thickness + 0.5F) - d_slash));
      }

      *dst++ = (uint8_t)(255.0F * c);
    }
  }

  return icon;
}
