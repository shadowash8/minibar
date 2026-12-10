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
#include <stdint.h>

#include <input/events.h>
#include <ui/control.h>
#include <ui/dialog_factory.h>
#include <ui/launcher_factory.h>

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

/// @brief A navigation request for custom menu content (see menu_content_t).
enum menu_content_nav_t {
  MENU_CONTENT_NAV_PREV = 0,  ///< Go to the previous page (e.g. left arrow key).
  MENU_CONTENT_NAV_NEXT,      ///< Go to the next page (e.g. right arrow key).
  MENU_CONTENT_NAV_HOME,      ///< Go back to the initial page (e.g. home key).
};

/// @brief Custom content that a widget draws at the top of its menu (above the menu items).
///
/// Coordinates are in pixels relative to the top left corner of the content area.
///
/// The content may have focusable elements (see focus()). The keyboard focus then moves between the
/// elements of the content and the menu items with the up and down keys, as if the elements were
/// menu items above the other items.
typedef struct menu_content_s {
  /// @brief Reset the content state (called when the menu is opened).
  /// @param self Widget instance.
  void (*reset)(widget_t* self);

  /// @brief Measure the content (the size must not change while the menu is open).
  /// @param self Widget instance.
  /// @param txt The text renderer of the menu.
  /// @param[out] width The width of the content.
  /// @param[out] height The height of the content.
  void (*measure)(widget_t* self, text_renderer_t* txt, int* width, int* height);

  /// @brief Draw the content.
  /// @param self Widget instance.
  /// @param img The menu image to draw into.
  /// @param txt The text renderer of the menu.
  /// @param x The left edge of the content area in @p img.
  /// @param y The top edge of the content area in @p img.
  /// @param width The width of the content area (at least the measured width).
  /// @param mouse_x Pointer x-coordinate, or -1 if the pointer is not over the content.
  /// @param mouse_y Pointer y-coordinate, or -1 if the pointer is not over the content.
  void (*draw)(widget_t* self,
               image_t* img,
               text_renderer_t* txt,
               int x,
               int y,
               int width,
               int mouse_x,
               int mouse_y);

  /// @brief Compute a hash of everything that draw() depends on (optional, NULL if not
  /// implemented).
  ///
  /// If NULL, the menu assumes that the content depends on the exact pointer position and redraws
  /// on every pointer movement over the content.
  /// @param self Widget instance.
  /// @param mouse_x Pointer x-coordinate, or -1 if the pointer is not over the content.
  /// @param mouse_y Pointer y-coordinate, or -1 if the pointer is not over the content.
  /// @returns the visual hash (see base/hash_utils.h).
  uint64_t (*visual_hash)(widget_t* self, int mouse_x, int mouse_y);

  /// @brief Handle a click on the content.
  /// @param self Widget instance.
  /// @param x Pointer x-coordinate.
  /// @param y Pointer y-coordinate.
  /// @returns true if the menu should be closed.
  bool (*click)(widget_t* self, int x, int y);

  /// @brief Handle a navigation request (from the keyboard or the mouse wheel).
  /// @param self Widget instance.
  /// @param nav The requested navigation.
  void (*navigate)(widget_t* self, enum menu_content_nav_t nav);

  /// @brief Move the keyboard focus within the content (optional, NULL if the content has no
  /// focusable elements).
  ///
  /// The focused element must be reflected by visual_hash().
  /// @param self Widget instance.
  /// @param direction 1 to move the focus down, -1 to move it up, or 0 to remove the focus from
  /// the content. If no element has the focus, 1 focuses the first element and -1 the last one.
  /// @returns true if the focus moved to an element, false if there is no element in that
  /// direction (the focus is then unchanged) or the focus was removed.
  bool (*focus)(widget_t* self, int direction);

  /// @brief Activate the focused element (optional, NULL if the content has no focusable
  /// elements).
  /// @param self Widget instance.
  /// @param remove true for the delete key (e.g. to remove the element), false for the enter key.
  /// @returns true if the menu should be closed.
  bool (*activate)(widget_t* self, bool remove);
} menu_content_t;

/// @brief A request from a widget to show the on-screen display (OSD), e.g. when the volume has
/// changed. The bar takes the request after updating the widgets (see bar_update()).
typedef struct {
  bool pending;             ///< true if the OSD shall be shown (cleared when the bar takes it).
  control_target_t target;  ///< What changed.
  int level;                ///< The new level, in percent (0-100).
  bool muted;               ///< true if the device is muted.
} widget_osd_request_t;

/// @brief Widget base class.
struct widget_s {
  /// @brief Destroy the widget and free all associated resources.
  /// @param self Widget instance.
  void (*destroy)(widget_t* self);

  /// @brief Update the widget state (optional, NULL if the widget has no polled state).
  ///
  /// Called once per frame. The widget is responsible for throttling expensive work (e.g. system
  /// queries) itself, see base/throttle.h. Any visible change must be reflected by visual_hash().
  /// @param self Widget instance.
  /// @param now_ms The current monotonic time in milliseconds (see time_now_ms()).
  void (*update)(widget_t* self, uint64_t now_ms);

  /// @brief Draw the widget into an image.
  /// @param self Widget instance.
  /// @param img The target image to paint to.
  /// @param x_pos The x coordinate where to paint the widget.
  /// @returns true if the widget was drawn (i.e. is visible).
  bool (*draw)(widget_t* self, image_t* img, int x_pos);

  /// @brief Compute a hash of everything that draw() depends on.
  ///
  /// The bar only redraws when the combined hash of all widgets changes, so the hash must cover
  /// every piece of widget state that affects the output of draw(): visible text, icon selection,
  /// colors, visibility, and the inputs of x1/x2, mouse_x/mouse_y and has_menu. Values refreshed
  /// by reconfigure() need not be included (the bar invalidates on reconfiguration).
  /// Must be cheap: it is called once per frame (see base/hash_utils.h).
  /// @param self Widget instance.
  /// @returns the visual hash.
  uint64_t (*visual_hash)(widget_t* self);

  /// @brief Get menu items for this widget (optional, NULL if not implemented).
  ///
  /// Called when the menu is opened and then once per frame while it is open, so that the items
  /// (captions, enabled flags, symbols) follow the widget state. The menu only re-lays out and
  /// redraws when the items changed. The implementation must therefore be cheap: build the items
  /// from cached state and throttle any expensive refresh (e.g. a network scan) internally.
  /// @param self Widget instance.
  /// @returns a menu_items_t instance for this widget, or NULL if there are no menu items. The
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

  /// @brief Handle a change of the widget's selection state (optional, NULL if not implemented).
  ///
  /// A widget is selected while the pointer hovers it. Widgets can use this to prepare for an
  /// interaction (e.g. to warm up an audio stream before the first cue).
  /// @param self Widget instance.
  /// @param selected True when the widget becomes selected, false when it is deselected.
  void (*on_selected)(widget_t* self, bool selected);

  /// @brief Handle a mouse button click on the widget (optional, NULL if not implemented).
  ///
  /// Coordinates are relative to the widget's bounding box: x=0 at x1, and y=0 at the top of the
  /// bar.
  /// @param self Widget instance.
  /// @param button The mouse button that was pressed.
  /// @param x Pointer x-coordinate relative to the widget.
  /// @param y Pointer y-coordinate relative to the top of the bar.
  /// @returns true if the click was consumed (no menu should be opened for the widget).
  bool (*on_click)(widget_t* self, enum mouse_button_t button, int x, int y);

  /// @brief Called after the widget's menu has been opened (optional, NULL if not implemented).
  ///
  /// This is called after the menu items have been queried with get_menu_items(), so the widget can
  /// safely update its item state until the menu is closed.
  /// @param self Widget instance.
  void (*on_menu_open)(widget_t* self);

  /// @brief Called after the widget's menu has been closed (optional, NULL if not implemented).
  /// @param self Widget instance.
  void (*on_menu_closed)(widget_t* self);

  /// @brief Handle text typed while the widget's menu is open (optional, NULL if not implemented).
  /// @param self Widget instance.
  /// @param text The typed UTF-8 text (non-empty).
  /// @returns true if the text was consumed.
  bool (*on_text)(widget_t* self, const char* text);

  /// @brief Handle scrolling (e.g. the mouse wheel) over the widget (optional, NULL if not
  /// implemented).
  /// @param self Widget instance.
  /// @param steps The number of scroll steps: positive when scrolling up (away from the user),
  /// negative when scrolling down.
  ///
  /// Any resulting state change must be reflected by visual_hash().
  void (*on_scroll)(widget_t* self, int steps);

  /// @brief Custom content at the top of the widget's menu (optional, NULL if none).
  const menu_content_t* menu_content;

  // Provided as part of the widget construction.
  const config_t* cfg;                  ///< Shared application configuration.
  text_renderer_t* txt;                 ///< Shared text renderer.
  enum widget_cluster_t cluster;        ///< Which cluster the widget belongs to.
  dialog_factory_t dialog_factory;      ///< Confirmation dialog factory (set by bar).
  launcher_factory_t launcher_factory;  ///< Launcher factory (set by bar for the launch widget).

  // Provided by the widget to the bar (updated by draw()).
  int x1;  ///< The leftmost extent of the widget.
  int x2;  ///< The rightmost extent of the widget.

  // Provided by the bar (updated on pointer events).
  int mouse_x;  ///< Pointer x relative to x1 (negative when the pointer is to the left of x1).
  int mouse_y;  ///< Pointer y relative to the top of the bar, or -1 if not over this widget.

  /// @brief true if the widget can display a menu when clicked.
  ///
  /// A widget that advertises that it has a menu must implement get_menu_items() and return menu
  /// items. Clicking a widget with a menu opens its menu.
  bool has_menu;

  // Provided by the widget to the bar (taken and cleared by the bar).
  widget_osd_request_t osd_request;  ///< A request to show the OSD.
};

/// @brief Compute the y baseline for vertically centered text within an image.
/// @param self Widget instance.
/// @param img The image being drawn into.
/// @returns The y baseline position for text_draw_string().
int widget_text_base_y_pos(widget_t* self, image_t* img);

#endif  // MINIBAR_WIDGETS_WIDGET_H_
