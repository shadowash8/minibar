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

#include <stddef.h>
#include <wayland-client.h>

#include <gfx/box_shadow.h>
#include <gfx/gfx.h>
#include <wayland/scale.h>

//-------------------------------------------------------------------------------------------------
// Public API.
//-------------------------------------------------------------------------------------------------

void popup_frame_init(popup_frame_t* self, box_shadow_t* shadow, unsigned corners) {
  *self = (popup_frame_t){
      .shadow = shadow,
      .corners = corners,
      .scale_120 = WAYLAND_SCALE_UNIT,
  };
}

void popup_frame_set_scale(popup_frame_t* self, int scale_120) {
  self->scale_120 = wayland_scale_normalize(scale_120);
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

bool popup_frame_set_content_size_aligned(popup_frame_t* self,
                                          int width,
                                          int height,
                                          int* logical_width,
                                          int* logical_height) {
  const popup_frame_t old = *self;
  const int scale_120 = wayland_scale_normalize(self->scale_120);
  (void)popup_frame_set_content_size(self, width, height);
  const int lw = wayland_scale_surface_size_to_logical(self->surface_width, scale_120);
  const int lh = wayland_scale_surface_size_to_logical(self->surface_height, scale_120);
  popup_frame_set_logical_surface_size(self, lw, lh);
  if (logical_width != NULL) {
    *logical_width = lw;
  }
  if (logical_height != NULL) {
    *logical_height = lh;
  }
  return self->width != old.width || self->height != old.height ||
         self->surface_width != old.surface_width || self->surface_height != old.surface_height ||
         self->left != old.left || self->top != old.top || self->right != old.right ||
         self->bottom != old.bottom;
}

void popup_frame_set_surface_size(popup_frame_t* self, int width, int height) {
  const int content_width = width - self->left - self->right;
  const int content_height = height - self->top - self->bottom;
  self->surface_width = width;
  self->surface_height = height;
  self->width = content_width > 0 ? content_width : 0;
  self->height = content_height > 0 ? content_height : 0;
}

void popup_frame_set_logical_surface_size(popup_frame_t* self,
                                          int logical_width,
                                          int logical_height) {
  const int scale_120 = wayland_scale_normalize(self->scale_120);
  const int buf_width = wayland_scale_to_buffer(logical_width, scale_120);
  const int buf_height = wayland_scale_to_buffer(logical_height, scale_120);
  popup_frame_set_surface_size(self, buf_width, buf_height);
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
    const int scale_120 = wayland_scale_normalize(self->scale_120);
    const int left = wayland_scale_to_logical(self->left, scale_120);
    const int top = wayland_scale_to_logical(self->top, scale_120);
    const int right = wayland_scale_to_logical(self->right, scale_120);
    const int bottom = wayland_scale_to_logical(self->bottom, scale_120);
    const int surf_w = wayland_scale_to_logical(self->surface_width, scale_120);
    const int surf_h = wayland_scale_to_logical(self->surface_height, scale_120);
    const int w = surf_w - left - right;
    const int h = surf_h - top - bottom;
    if (w > 0 && h > 0) {
      wl_region_add(region, left, top, w, h);
    }
  }
  wl_surface_set_input_region(surface, region);
  wl_region_destroy(region);
}

void popup_frame_to_content(const popup_frame_t* self, int* x, int* y) {
  *x -= self->left;
  *y -= self->top;
}
