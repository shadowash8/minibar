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

#ifndef MINIBAR_MENU_H_
#define MINIBAR_MENU_H_

#include <stdbool.h>
#include <stdint.h>
#include <wayland-client.h>

#include "bar.h"
#include "config.h"
#include "gfx/text_renderer.h"
#include "menu_items.h"
#include "widgets/widget.h"

struct zwlr_layer_shell_v1;

typedef struct menu_s menu_t;

/// @brief Pre-computed layout dimensions for a menu.
typedef struct {
  int font_size;    ///< Size of the font (pixels).
  int item_height;  ///< Height of one menu item (pixels).
  int pad_x;        ///< Horizontal text padding within an item (pixels).
  int pad_y;        ///< Vertical text padding within an item (pixels).
  int menu_width;   ///< Total menu width (pixels).
  int menu_height;  ///< Total menu height (pixels).
} menu_layout_t;

/// @brief Compute the layout dimensions for a menu from items and font metrics.
/// @param txt Text renderer for measuring captions.
/// @param items The menu items to measure.
/// @returns A layout description.
menu_layout_t menu_compute_layout(text_renderer_t* txt, const menu_items_t* items);

/// @brief Create a new menu surface as a layer-shell overlay.
///
/// The menu is positioned at (x, y) in output-logical pixels, below the bar.
///
/// @param compositor The Wayland compositor global.
/// @param layer_shell The layer-shell global.
/// @param output The output to display the menu on.
/// @param shm The SHM global.
/// @param x Output-logical x position (left margin).
/// @param y Output-logical y position (top margin, typically bar height).
/// @param width Menu width in output-logical pixels.
/// @param height Menu height in output-logical pixels.
/// @param txt Shared text renderer for menu text (larger font).
/// @param cfg Application configuration (for menu colors).
/// @param items Array of menu items (NULL-caption-terminated).
/// @param widget The widget that owns this menu.
/// @returns A pointer to the new menu, or NULL on failure.
menu_t* menu_create(struct wl_compositor* compositor,
                    struct zwlr_layer_shell_v1* layer_shell,
                    struct wl_output* output,
                    struct wl_shm* shm,
                    int x,
                    int y,
                    int width,
                    int height,
                    text_renderer_t* txt,
                    const config_t* cfg,
                    const menu_items_t* items,
                    widget_t* widget);

/// @brief Destroy a menu and release all associated resources.
/// @param self The menu to destroy (may be NULL).
void menu_destroy(menu_t* self);

/// @brief Get the widget that this menu belongs to.
/// @param self The menu instance.
/// @returns The widget instance, or NULL.
widget_t* menu_get_widget(menu_t* self);

/// @brief Get the Wayland surface backing this menu.
/// @param self The menu instance.
/// @returns The wl_surface pointer, or NULL.
struct wl_surface* menu_get_surface(menu_t* self);

/// @brief Check whether the menu is currently open (alive).
/// @param self The menu instance (may be NULL).
/// @returns true if the menu exists and is ready.
bool menu_is_open(menu_t* self);

/// @brief Render the current menu content into its buffer and commit.
///
/// Called from the frame callback and on initial configure.
///
/// @param self The menu instance.
void menu_render(menu_t* self);

/// @brief Called when the pointer enters the menu surface.
/// @param self The menu instance.
/// @param x Pointer x-coordinate relative to the menu surface.
/// @param y Pointer y-coordinate relative to the menu surface.
void menu_pointer_enter(menu_t* self, int x, int y);

/// @brief Called when the pointer leaves the menu surface.
/// @param self The menu instance.
void menu_pointer_leave(menu_t* self);

/// @brief Called when the pointer moves over the menu surface.
/// @param self The menu instance.
/// @param x Pointer x-coordinate relative to the menu surface.
/// @param y Pointer y-coordinate relative to the menu surface.
void menu_pointer_move(menu_t* self, int x, int y);

/// @brief Called when a mouse button is pressed or released on the menu surface.
/// @param self The menu instance.
/// @param button The mouse button id.
/// @param press true for press, false for release.
void menu_pointer_click(menu_t* self, enum mouse_button_t button, bool press);

#endif  // MINIBAR_MENU_H_
