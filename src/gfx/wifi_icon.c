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

static inline float clamp(float x) {
  if (x < 0.0F) {
    return 0.0F;
  }
  if (x > 1.0F) {
    return 1.0F;
  }
  return x;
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

icon_t* make_wifi_icon(int width, int height, int num_bars) {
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
  const float point_size_adjust = 0.02F * (float)height;

  // Evaluate the shape for each pixel of the icon.
  for (int y = 0; y < height; ++y) {
    uint8_t* dst = &icon->pixels[y * width];
    for (int x = 0; x < width; ++x) {
      // Calculate the minimum distance to the different shape parts.
      const float d_0 = sdf_point(x, y, cx, cy) - point_size_adjust;
      const float d_1 = sdf_arc45(x, y, cx, cy, r1 * 1.1F);
      const float d_2 = sdf_arc45(x, y, cx, cy, r1 * 2.1F);
      const float d_3 = sdf_arc45(x, y, cx, cy, r1 * 3.1F);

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

      // Convert the distance to a gray scale value, based on the shape thickness.
      // Note: We add 0.5 to offset the edge to gray scale 128. This gives correct thickness across
      // different icon size.
      const float c_bright = clamp((thickness + 0.5F) - d_bright);
      const float c_dim = clamp((thickness + 0.5F) - d_dim);
      const float c = clamp(c_bright + 0.4F * c_dim);

      *dst++ = (uint8_t)(255.0F * c);
    }
  }

  return icon;
}
