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

#ifndef MINIBAR_DIALOG_INTERNAL_H_
#define MINIBAR_DIALOG_INTERNAL_H_

#include <dialog/dialog.h>

#include <stdbool.h>
#include <stdint.h>

#include <base/color.h>
#include <ui/slide.h>
#include <wayland/popup_frame.h>
#include <wayland/shm.h>

struct wl_callback;
struct wp_viewport;
struct zwlr_layer_surface_v1;

/// @brief The computed geometry of a dialog.
typedef struct {
  int font_size;
  int row_h;
  int button_h;
  int pad_x;
  int pad_y;
  int button_pad;
  int dialog_width;
  int dialog_height;
  int btn1_x;
  int btn1_w;
  int btn2_x;
  int btn2_w;
  int button_y;
} dialog_layout_t;

/// @brief The content description of a dialog.
///
/// The content is either @p content_rows rows or, if @p content_rows is zero, @p content_h pixels
/// high.
typedef struct {
  int content_w;
  int content_rows;
  int content_h;
  const char* btn1_text;
  const char* btn2_text;
  enum dialog_response_t btn1_response;
  enum dialog_response_t btn2_response;
} dialog_content_t;

/// @brief Dialog type specific operations.
typedef struct dialog_ops_s {
  bool modal;
  void (*draw_content)(dialog_t* self, image_t* img, const dialog_layout_t* layout);
  bool (*key)(dialog_t* self, const key_event_t* event);
  bool (*activate_primary)(dialog_t* self);
  uint64_t (*visual_hash)(const dialog_t* self, uint64_t h);
  void (*respond)(dialog_t* self, enum dialog_response_t response);
  void (*destroy)(dialog_t* self);
} dialog_ops_t;

/// @brief The common state of a dialog.
///
/// A concrete dialog embeds this struct as its first member.
struct dialog_s {
  const dialog_ops_t* ops;

  struct wl_compositor* compositor;
  struct zwlr_layer_shell_v1* layer_shell;
  struct wl_output* output;
  struct wl_shm* shm;

  int x;
  int y;
  popup_frame_t frame;  // The content size and the shadow around it.

  text_renderer_t* txt;
  const config_t* cfg;
  int content_w;
  int content_rows;
  int content_h;
  const char* btn1_text;
  const char* btn2_text;
  enum dialog_response_t btn1_response;
  enum dialog_response_t btn2_response;

  struct wl_surface* surf;
  struct wp_viewport* viewport;
  struct zwlr_layer_surface_v1* layer;
  int scale_120;
  int logical_width;
  int logical_height;
  bool configured;
  slide_t slide;

  struct wl_callback* frame_callback;

  shm_pool_t* shm_pool;
  int pool_width;
  int pool_height;

  int mouse_x;
  int mouse_y;
  uint64_t last_drawn_hash;
  int focused_button;
  bool responded;
};

/// @brief Initialize the common state of a dialog and create its Wayland surface.
/// @param self The dialog to initialize.
/// @param ops The type specific operations.
/// @param content The content description.
/// @param compositor The Wayland compositor.
/// @param layer_shell The wlr-layer-shell protocol object.
/// @param viewporter The viewporter global.
/// @param output The output to show the dialog on.
/// @param shm The Wayland SHM object.
/// @param center_x X-coordinate for the center of the dialog (logical).
/// @param center_y Y-coordinate for the center of the dialog (logical).
/// @param scale_120 Output scale factor in 1/120th units (120 = 1.0x).
/// @param txt Text renderer for drawing the dialog.
/// @param shadow Shared box shadow drawer (owned by the caller, must remain valid for the
/// lifetime of the object). May be NULL, in which case there is no shadow.
/// @param cfg Configuration object.
/// @returns true on success, false on failure.
bool dialog_init(dialog_t* self,
                 const dialog_ops_t* ops,
                 const dialog_content_t* content,
                 struct wl_compositor* compositor,
                 struct zwlr_layer_shell_v1* layer_shell,
                 struct wp_viewporter* viewporter,
                 struct wl_output* output,
                 struct wl_shm* shm,
                 int center_x,
                 int center_y,
                 int scale_120,
                 text_renderer_t* txt,
                 box_shadow_t* shadow,
                 const config_t* cfg);

/// @brief Compute the layout of a dialog.
/// @param self The dialog.
/// @returns the computed layout.
dialog_layout_t dialog_layout(const dialog_t* self);

/// @brief Get the line height of the dialog font.
/// @param txt The text renderer.
/// @returns the line height in pixels.
int dialog_line_height(text_renderer_t* txt);

/// @brief Get the y-coordinate of a content row.
/// @param layout The dialog layout.
/// @param row The row index.
/// @returns the y-coordinate in pixels.
int dialog_row_y(const dialog_layout_t* layout, int row);

/// @brief Get the text baseline within a row of the given height.
/// @param layout The dialog layout.
/// @param h The row height.
/// @returns the baseline offset in pixels.
int dialog_baseline(const dialog_layout_t* layout, int h);

/// @brief Draw a text string centered in a content row.
/// @param self The dialog.
/// @param img The image to draw into.
/// @param layout The dialog layout.
/// @param row The content row.
/// @param text The text to draw.
/// @param color The text color.
void dialog_draw_centered(dialog_t* self,
                          image_t* img,
                          const dialog_layout_t* layout,
                          int row,
                          const char* text,
                          color_t color);

#endif  // MINIBAR_DIALOG_INTERNAL_H_
