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

#include <wayland/popup_frame.h>

#include <wayland-client.h>

#include <gfx/box_shadow.h>
#include <gfx/gfx.h>

//-------------------------------------------------------------------------------------------------
// Public API.
//-------------------------------------------------------------------------------------------------

void popup_frame_init(popup_frame_t* self, box_shadow_t* shadow, unsigned corners) {
  *self = (popup_frame_t){.shadow = shadow, .corners = corners};
}

bool popup_frame_set_content_size(popup_frame_t* self, int width, int height) {
  const popup_frame_t old = *self;
  box_shadow_extents(
      self->shadow, self->corners, &self->left, &self->right, &self->top, &self->bottom);
  self->width = width;
  self->height = height;
  self->surface_width = width + self->left + self->right;
  self->surface_height = height + self->top + self->bottom;
  return self->width != old.width || self->height != old.height ||
         self->surface_width != old.surface_width || self->surface_height != old.surface_height;
}

void popup_frame_set_surface_size(popup_frame_t* self, int width, int height) {
  const int content_width = width - self->left - self->right;
  const int content_height = height - self->top - self->bottom;
  self->surface_width = width;
  self->surface_height = height;
  self->width = content_width > 0 ? content_width : 0;
  self->height = content_height > 0 ? content_height : 0;
}

image_t popup_frame_content(const popup_frame_t* self, image_t* img) {
  return image_view(img, self->left, self->top, self->width, self->height);
}

void popup_frame_finish(const popup_frame_t* self, image_t* img) {
  image_t content = popup_frame_content(self, img);
  gfx_round_corners(&content, box_shadow_corner_radius(self->shadow), self->corners);
  box_shadow_draw(self->shadow, img, self->corners);
}

void popup_frame_set_input_region(const popup_frame_t* self,
                                  struct wl_compositor* compositor,
                                  struct wl_surface* surface,
                                  bool accept) {
  struct wl_region* region = wl_compositor_create_region(compositor);
  if (region == NULL) {
    return;
  }
  if (accept) {
    wl_region_add(region, self->left, self->top, self->width, self->height);
  }
  wl_surface_set_input_region(surface, region);
  wl_region_destroy(region);
}

void popup_frame_to_content(const popup_frame_t* self, int* x, int* y) {
  *x -= self->left;
  *y -= self->top;
}
