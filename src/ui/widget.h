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

#ifndef MINIBAR_WIDGETS_WIDGET_H_
#define MINIBAR_WIDGETS_WIDGET_H_

#include <stdbool.h>

#include "ui/dialog_factory.h"
#include "ui/launcher_factory.h"

struct config_s;
typedef struct config_s config_t;
struct image_s;
typedef struct image_s image_t;
struct menu_items_s;
typedef struct menu_items_s menu_items_t;
struct text_renderer_s;
typedef struct text_renderer_s text_renderer_t;

enum widget_cluster_t {
  WIDGET_CLUSTER_CENTER = 0,
  WIDGET_CLUSTER_LEFT = 1,
  WIDGET_CLUSTER_RIGHT = 2,
};

typedef struct widget_s widget_t;

/// @brief Widget base class.
struct widget_s {
  /// @brief Destroy the widget and free all associated resources.
  /// @param self Widget instance.
  void (*destroy)(widget_t* self);

  /// @brief Update widget state.
  /// @param self Widget instance.
  /// @returns true if the state has changed since the last call and a redraw is needed.
  bool (*update)(widget_t* self);

  /// @brief Draw the widget into an image.
  /// @param self Widget instance.
  /// @param img The target image to paint to.
  /// @param x_pos The x coordinate where to paint the widget.
  /// @returns true if the widget was drawn (i.e. is visible).
  bool (*draw)(widget_t* self, image_t* img, int x_pos);

  /// @brief Get menu items for this widget (optional, NULL if not implemented).
  /// @param self Widget instance.
  /// @returns a menu_items_t instance for this widget, or NULL if there are no menu iems. The
  /// instance is owned by the widget and is valid until the next call to this method (or the widget
  /// is destroyed).
  const menu_items_t* (*get_menu_items)(widget_t* self);

  /// @brief Refresh configuration-derived state (optional, NULL if not implemented).
  ///
  /// Called by the bar when the application configuration has changed. Widgets that cache values
  /// derived from the configuration (e.g. parsed menu items or resolved commands) must refresh
  /// them here.
  /// @param self Widget instance.
  void (*reconfigure)(widget_t* self);

  /// @brief Handle a click on the widget (optional, NULL if not implemented).
  /// @param self Widget instance.
  void (*on_click)(widget_t* self);

  /// @brief Handle text typed while the widget's menu is open (optional, NULL if not implemented).
  /// @param self Widget instance.
  /// @param text The typed UTF-8 text (non-empty).
  /// @returns true if the text was consumed.
  bool (*on_text)(widget_t* self, const char* text);

  // Provided as part of the widget construction.
  const config_t* cfg;                  ///< Shared application configuration.
  text_renderer_t* txt;                 ///< Shared text renderer.
  enum widget_cluster_t cluster;        ///< Which cluster the widget belongs to.
  dialog_factory_t dialog_factory;      ///< Confirmation dialog factory (set by bar).
  launcher_factory_t launcher_factory;  ///< Launcher factory (set by bar for the launch widget).

  // Provided by the widget to the bar (updated by draw()).
  int x1;          ///< The leftmost extent of the widget.
  int x2;          ///< The rightmost extent of the widget.
  bool clickable;  ///< true if the widget is currently clickable.
};

/// @brief Compute the y baseline for vertically centered text within an image.
/// @param self Widget instance.
/// @param img The image being drawn into.
/// @returns The y baseline position for text_draw_string().
int widget_text_base_y_pos(widget_t* self, image_t* img);

#endif  // MINIBAR_WIDGETS_WIDGET_H_
