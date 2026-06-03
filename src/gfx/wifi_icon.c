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

#include "wifi_icon.h"

#include <math.h>
#include <stddef.h>
#include "src/gfx/icon.h"

//-------------------------------------------------------------------------------------------------
// Helpers for signed distance field (SDF) evaluation.
//-------------------------------------------------------------------------------------------------

static inline int iabs(int a) {
  return a < 0 ? -a : a;
}

static inline float sdf_arc45(int x, int y, int cx, int cy, float arc_r) {
  // The arc center is in (cx, cy).
  const int dx = iabs(x - cx);
  const int dy = cy - y;

  if (dx <= dy) {
    // Distance to the circle.
    const float r = sqrtf((float)(dx * dx + dy * dy));
    return fabsf(r - arc_r);
  }

  // Distance to the edge point on the arc.
  const float SQRT2_INV = 0.707106781186547524400844F;
  const float e = SQRT2_INV * arc_r;
  const float dxf = ((float)dx) - e;
  const float dyf = ((float)dy) - e;
  return sqrtf(dxf * dxf + dyf * dyf);
}

static inline float sdf_point(int x, int y, int px, int py) {
  const int dx = x - px;
  const int dy = y - py;
  return sqrtf((float)(dx * dx + dy * dy));
}

//-------------------------------------------------------------------------------------------------
// Public API.
//-------------------------------------------------------------------------------------------------

icon_t* make_wifi_icon(int width, int height) {
  // Create the icon object.
  icon_t* icon = icon_create(width, height);
  if (icon == NULL) {
    return NULL;
  }

  // Define shape parameters depending on the icon size.
  const int cx = width >> 1;
  const int cy = (height * 13) >> 4;
  const float r1 = 0.2F * (float)height;
  const float thickness = 0.05F * (float)height;

  for (int y = 0; y < height; ++y) {
    uint8_t* dst = &icon->pixels[y * width];
    for (int x = 0; x < width; ++x) {
      // Calculate the minimum distance to the shape.
      const float d_point = 0.7F * sdf_point(x, y, cx, cy);
      const float d_arc1 = sdf_arc45(x, y, cx, cy, r1 * 1.1F);
      const float d_arc2 = sdf_arc45(x, y, cx, cy, r1 * 2.1F);
      const float d_arc3 = sdf_arc45(x, y, cx, cy, r1 * 3.1F);
      const float d = fminf(fminf(d_point, d_arc1), fminf(d_arc2, d_arc3));

      // Convert the distance to a grey scale value, based on the shape thickness.
      // Note: We add 0.5 to offset the edge to gray scale 128. This gives correct thickness across
      // different icon size.
      float c = (thickness + 0.5F) - d;
      if (c < 0.0F) {
        c = 0.0F;
      } else if (c > 1.0F) {
        c = 1.0F;
      }
      *dst++ = (uint8_t)(255.0F * c);
    }
  }

  return icon;
}
