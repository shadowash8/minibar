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

#include <input/events.h>
#include <ui/widget.h>

struct box_shadow_s;
typedef struct box_shadow_s box_shadow_t;
struct config_s;
typedef struct config_s config_t;
struct icon_cache_s;
typedef struct icon_cache_s icon_cache_t;
struct mask_s;
typedef struct mask_s mask_t;
struct text_renderer_s;
typedef struct text_renderer_s text_renderer_t;

struct wl_compositor;
struct wl_output;
struct wl_shm;
struct wl_surface;
struct wp_viewporter;
struct zwlr_layer_shell_v1;

typedef struct menu_s menu_t;

/// @brief The result of activating a menu item.
typedef enum {
  MENU_ACTIVATION_NONE = 0,   ///< No selectable item was activated.
  MENU_ACTIVATION_CLOSE,      ///< An item was activated; the menu should be closed.
  MENU_ACTIVATION_STAY_OPEN,  ///< An item was activated; the menu should stay open.
} menu_activation_t;

/// @brief Create a new menu surface as a layer-shell overlay.
///
/// The menu is positioned below the bar, centered on the owning widget and clamped to the output.
///
/// @param compositor The Wayland compositor global.
/// @param layer_shell The layer-shell global.
/// @param viewporter The viewporter global.
/// @param output The output to display the menu on.
/// @param shm The SHM global.
/// @param widget The widget that owns this menu.
/// @param output_width Output width in logical pixels (used for clamping).
/// @param scale_120 Output scale factor in 1/120th units (120 = 1.0x).
/// @param txt Shared text renderer for menu text (larger font).
/// @param shadow Shared box shadow drawer (owned by the caller, must remain valid for the
/// lifetime of the object). May be NULL, in which case there is no shadow.
/// @param cfg Application configuration (for menu colors).
/// @param symbol_masks Array of mask indexed by menu_symbol_t, used to render item symbols
/// (owned by the caller, must remain valid for the lifetime of the menu). May be NULL.
/// @param icons Icon cache used to resolve menu item icons (owned by the caller, must remain valid
/// for the lifetime of the menu). May be NULL, in which case item icons are not shown.
/// @returns A pointer to the new menu, or NULL on failure.
menu_t* menu_create(struct wl_compositor* compositor,
                    struct zwlr_layer_shell_v1* layer_shell,
                    struct wp_viewporter* viewporter,
                    struct wl_output* output,
                    struct wl_shm* shm,
                    widget_t* widget,
                    int output_width,
                    int scale_120,
                    text_renderer_t* txt,
                    box_shadow_t* shadow,
                    const config_t* cfg,
                    const mask_t* const* symbol_masks,
                    icon_cache_t* icons);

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

/// @brief Called when the pointer enters the menu surface.
/// @param self The menu instance.
/// @param x Pointer x-coordinate relative to the menu surface (logical).
/// @param y Pointer y-coordinate relative to the menu surface (logical).
void menu_pointer_enter(menu_t* self, double x, double y);

/// @brief Called when the pointer leaves the menu surface.
/// @param self The menu instance.
void menu_pointer_leave(menu_t* self);

/// @brief Called when the pointer moves over the menu surface.
/// @param self The menu instance.
/// @param x Pointer x-coordinate relative to the menu surface (logical).
/// @param y Pointer y-coordinate relative to the menu surface (logical).
void menu_pointer_move(menu_t* self, double x, double y);

/// @brief Called when a mouse button is pressed or released on the menu surface.
/// @param self The menu instance.
/// @param button The mouse button id.
/// @param press true for press, false for release.
/// @returns The result of the activation (whether the menu should be closed or stay open).
menu_activation_t menu_pointer_click(menu_t* self, enum mouse_button_t button, bool press);

/// @brief Called when the mouse wheel is scrolled over the menu surface.
///
/// Scrolling over a slider item changes its value by its step per scroll step.
/// Scrolling over the custom content (if any) navigates it: up to the previous page and down to
/// the next page, one page per scroll step.
/// @param self The menu instance.
/// @param steps The number of scroll steps: positive when scrolling up (away from the user),
/// negative when scrolling down.
void menu_pointer_scroll(menu_t* self, int steps);

/// @brief Called when the up-arrow key is pressed while the menu is open.
///
/// Moves the keyboard selection to the previous selectable item, skipping separators. If no item
/// is currently selected, the last selectable item is selected. The selection is clamped at the
/// first selectable item.
/// @param self The menu instance.
void menu_key_up(menu_t* self);

/// @brief Called when the down-arrow key is pressed while the menu is open.
///
/// Moves the keyboard selection to the next selectable item, skipping separators. If no item is
/// currently selected, the first selectable item is selected. The selection is clamped at the
/// last selectable item.
/// @param self The menu instance.
void menu_key_down(menu_t* self);

/// @brief Called when the enter/return key is pressed while the menu is open.
/// @param self The menu instance.
/// @returns The result of the activation (whether the menu should be closed or stay open), or
/// MENU_ACTIVATION_NONE if no selectable item was activated.
menu_activation_t menu_key_activate(menu_t* self);

/// @brief Handle the delete key: the focused element of the custom content (if any) is activated
/// for removal (see menu_content_t::activate).
/// @param self The menu (may be NULL).
/// @returns What the menu should do afterwards.
menu_activation_t menu_key_delete(menu_t* self);

/// @brief Called when the left or right arrow key is pressed while the menu is open.
///
/// Changes the value of the selected slider item (if any) by its step.
/// @param self The menu instance.
/// @param direction -1 for the left arrow key, +1 for the right arrow key.
/// @returns true if a slider item handled the key, false if no slider item is selected (the key
/// should then be forwarded to the custom content with menu_navigate()).
bool menu_key_adjust(menu_t* self, int direction);

/// @brief Go back from an open submenu to its parent menu.
/// @param self The menu instance.
/// @returns true if a submenu was closed, false if the top-level menu is already shown.
bool menu_back(menu_t* self);

/// @brief Forward a navigation request to the custom content of the menu (if any).
///
/// Used for keyboard navigation (e.g. changing the month of a calendar).
/// @param self The menu instance.
/// @param nav The requested navigation.
void menu_navigate(menu_t* self, enum menu_content_nav_t nav);

#endif  // MINIBAR_MENU_H_
