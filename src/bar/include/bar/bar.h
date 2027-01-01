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

#ifndef MINIBAR_BAR_H_
#define MINIBAR_BAR_H_

#include <stdbool.h>

#include <dialog/dialog.h>
#include <input/events.h>
#include <menu/menu.h>
#include <ui/control.h>

struct config_s;
typedef struct config_s config_t;
struct image_s;
typedef struct image_s image_t;
struct widget_s;
typedef struct widget_s widget_t;

struct desktop_database_s;
struct file_index_s;
struct notify_store_s;
struct wl_compositor;
struct wl_output;
struct wl_shm;
struct wl_surface;
struct wp_alpha_modifier_v1;
struct wp_viewporter;
struct zwlr_layer_shell_v1;

struct bar_s;
typedef struct bar_s bar_t;

/// @brief The kind of screen cover that is shown behind a popup.
enum bar_cover_t {
  BAR_COVER_NONE = 0,  ///< No cover.
  BAR_COVER_DIM,       ///< A cover that dims all outputs (behind dialogs and the launcher).
  BAR_COVER_CLEAR,     ///< A transparent cover that leaves the bar clickable (behind menus).
};

/// @brief A bar UI item that can be toggeled on request (e.g. from a compositor key binding).
enum bar_item_t {
  BAR_ITEM_LAUNCH_MENU = 0,  ///< The launch widget's menu.
  BAR_ITEM_CLOCK_MENU,       ///< The clock widget's menu (calendar).
  BAR_ITEM_NOTIFY_MENU,      ///< The notifications widget's menu.
  BAR_ITEM_BRIGHTNESS_MENU,  ///< The brightness widget's menu.
  BAR_ITEM_AUDIO_MENU,       ///< The audio widget's menu.
  BAR_ITEM_BLUETOOTH_MENU,   ///< The bluetooth widget's menu.
  BAR_ITEM_NETWORK_MENU,     ///< The network widget's menu.
  BAR_ITEM_BATTERY_MENU,     ///< The battery widget's menu.
  BAR_ITEM_SESSION_MENU,     ///< The session widget's menu.
  BAR_ITEM_LAUNCHER,         ///< The quick-launch dialog.
  BAR_ITEM_FILE_LAUNCHER,    ///< The home-file search launcher.
};

/// @brief Callback for showing or hiding the screen cover behind popups.
/// @param context The context given to bar_set_cover_callback().
/// @param cover The kind of cover to show (BAR_COVER_NONE hides the cover).
typedef void (*bar_cover_callback_t)(void* context, enum bar_cover_t cover);

/// @brief Refresh the font used by the bar (e.g. after a DPI/scale change).
/// @param self The bar instance.
void bar_refresh_font(bar_t* self);

/// @brief Reconfigure the bar after the application configuration has changed.
///
/// Closes any open menu/dialog and applies the new configuration (theme height, font, colors and
/// widget-specific settings).
/// @param self The bar instance.
/// @returns true if the bar height changed and the layer surface needs to be resized.
bool bar_reconfigure(bar_t* self);

/// @brief Create a new bar instance from the given configuration.
/// @param cfg Application configuration.
/// @param compositor The Wayland compositor global.
/// @param layer_shell The layer-shell global.
/// @param viewporter The viewporter global.
/// @param shm The SHM global.
/// @param notifications The notification store shown by the bar (may be NULL; must outlive the
///                      bar).
/// @returns A pointer to the new bar, or NULL on failure.
bar_t* bar_create(const config_t* cfg,
                  struct wl_compositor* compositor,
                  struct zwlr_layer_shell_v1* layer_shell,
                  struct wp_viewporter* viewporter,
                  struct wl_shm* shm,
                  struct notify_store_s* notifications);

/// @brief Destroy a bar instance and frees all associated resources.
/// @param self The bar to destroy.
void bar_destroy(bar_t* self);

/// @brief Return the unscaled height of the bar in pixels.
/// @param self The bar instance.
/// @returns The bar height in pixels, before output scaling is applied.
int bar_unscaled_height(bar_t* self);

/// @brief Set the output and its dimensions (used for centering overlays).
/// @param self The bar instance.
/// @param output The Wayland output.
/// @param width Output width in logical pixels.
/// @param height Output height in logical pixels.
void bar_set_output(bar_t* self, struct wl_output* output, int width, int height);

/// @brief Set the Wayland alpha modifier global used for OSD and notification fades.
/// @param self The bar instance.
/// @param alpha_modifier The alpha modifier global, or NULL to disable fades.
void bar_set_alpha_modifier(bar_t* self, struct wp_alpha_modifier_v1* alpha_modifier);

/// @brief Update the widgets.
///
/// Lets the widgets pick up state changes and do timed work. The widgets request a wake-up of the
/// main loop for the next time that they need to be updated (see base/wake.h), so this must be
/// called on every iteration of the main loop.
///
/// @param self The bar instance.
void bar_update(bar_t* self);

/// @brief Check whether the bar needs to be redrawn.
///
/// Detects dimension/scale changes and computes the visual hash of the bar (see bar_update() for
/// keeping the state of the widgets up to date). Cheap enough to be called often.
///
/// @param self The bar instance.
/// @param width Current bar buffer width in pixels.
/// @param height Current bar buffer height in pixels.
/// @param scale_120 Current output scale factor in 1/120th units (120 = 1.0x).
/// @returns true if the visual state differs from the last drawn frame (a redraw is needed).
bool bar_check_dirty(bar_t* self, int width, int height, int scale_120);

/// @brief Draw the bar into an image. Only call after bar_check_dirty() returned true.
/// @param self The bar instance.
/// @param img The target image to draw into.
void bar_draw(bar_t* self, image_t* img);

/// @brief Called when the pointer enters the bar surface.
/// @param self The bar instance.
void bar_pointer_enter(bar_t* self);

/// @brief Called when the pointer leaves the bar surface.
/// @param self The bar instance.
void bar_pointer_leave(bar_t* self);

/// @brief Called when the pointer moves over the bar surface.
/// @param self The bar instance.
/// @param x Pointer x-coordinate relative to the surface (logical).
/// @param y Pointer y-coordinate relative to the surface (logical).
void bar_pointer_move(bar_t* self, double x, double y);

/// @brief Called when a mouse button is pressed or released over the bar surface.
///
/// Left-button clicks are forwarded to the widget under the pointer. A widget action takes
/// precedence over opening its menu.
/// @param self The bar instance.
/// @param button The mouse button id.
/// @param press true for press, false for release.
void bar_pointer_click(bar_t* self, enum mouse_button_t button, bool press);

/// @brief Called when the pointer scrolls (e.g. the mouse wheel) over the bar surface.
/// @param self The bar instance.
/// @param x Pointer x-coordinate relative to the surface (logical).
/// @param steps The number of scroll steps (positive when scrolling up).
void bar_pointer_scroll(bar_t* self, double x, int steps);

/// @brief Called when a keyboard key is pressed.
/// @param self The bar instance.
/// @param event The translated key event.
void bar_key(bar_t* self, const key_event_t* event);

/// @brief Get the widget for which the menu is open (if any).
/// @param self The bar instance.
/// @returns A pointer to the widget for the currently open menu, or NULL.
widget_t* bar_widget_for_active_menu(bar_t* self);

/// @brief Open a UI item, ready for keyboard navigation.
/// @param self The bar instance (may be NULL).
/// @param item The UI item to open.
void bar_open_item(bar_t* self, enum bar_item_t item);

/// @brief Close a UI item if it is open.
/// @param self The bar instance (may be NULL).
/// @param item The UI item to close.
/// @returns true if the item was open (and has now been closed), otherwise false.
bool bar_close_item(bar_t* self, enum bar_item_t item);

/// @brief Apply a control command (e.g. from a media key) to the widget that it targets.
/// @param self The bar instance (may be NULL).
/// @param control The command.
/// @returns true if the command was applied.
bool bar_control(bar_t* self, const control_t* control);

/// @brief Open a popup menu for a clickable widget, on the output of the bar.
///
/// An already open menu is replaced.
/// @param self The bar instance.
/// @param widget The widget whose menu items to display.
void bar_open_menu(bar_t* self, widget_t* widget);

/// @brief Close the currently open menu, if any.
/// @param self The bar instance.
void bar_close_menu(bar_t* self);

/// @brief Close any open popup (menu, dialog or launcher).
/// @param self The bar instance.
void bar_close_popups(bar_t* self);

/// @brief Check whether the bar currently has an open menu.
/// @param self The bar instance (may be NULL).
/// @returns true if a menu is open.
bool bar_has_menu(bar_t* self);

/// @brief Get the Wayland surface of the open menu, if any.
/// @param self The bar instance.
/// @returns The menu's wl_surface, or NULL.
struct wl_surface* bar_menu_surface(bar_t* self);

/// @brief Forward a pointer-enter event to the menu (also sets initial position).
/// @param self The bar instance.
/// @param x Pointer x-coordinate relative to the menu surface (logical).
/// @param y Pointer y-coordinate relative to the menu surface (logical).
void bar_menu_pointer_enter(bar_t* self, double x, double y);

/// @brief Forward a pointer-move event to the menu (updates hover highlight).
/// @param self The bar instance.
/// @param x Pointer x-coordinate relative to the menu surface (logical).
/// @param y Pointer y-coordinate relative to the menu surface (logical).
void bar_menu_pointer_move(bar_t* self, double x, double y);

/// @brief Forward a pointer-leave event to the menu (clears the menu-focused flag).
/// @param self The bar instance.
void bar_menu_pointer_leave(bar_t* self);

/// @brief Forward a pointer-button event to the menu.
/// @param self The bar instance.
/// @param button The mouse button id.
/// @param press true for press, false for release.
/// @returns The result of the activation (whether the menu should be closed or stay open).
menu_activation_t bar_menu_pointer_click(bar_t* self, enum mouse_button_t button, bool press);

/// @brief Forward a scroll event to the active menu (e.g. to operate a slider item).
/// @param self The bar instance.
/// @param steps The number of scroll steps: positive when scrolling up (away from the user),
/// negative when scrolling down.
void bar_menu_pointer_scroll(bar_t* self, int steps);

/// @brief Set or clear the menu-focused flag.
/// @param self The bar instance.
/// @param focused The new focus state.
void bar_menu_set_focused(bar_t* self, bool focused);

/// @brief Check whether the menu is currently focused (pointer is over it).
/// @param self The bar instance (may be NULL).
/// @returns true if the menu has pointer focus.
bool bar_menu_is_focused(bar_t* self);

/// @brief Open a password (authentication) dialog, centered on the bar's output.
///
/// Closes any open popup first, and shows the cover (see bar_set_cover_callback()). See
/// dialog_create_password().
/// @param self The bar instance.
/// @param message The message to display.
/// @param username The name of the user that is authenticating.
/// @param callback Callback invoked when the input is submitted or the dialog is cancelled.
/// @param user_data User data passed to @p callback.
/// @returns true if the dialog was opened.
bool bar_open_password_dialog(bar_t* self,
                              const char* message,
                              const char* username,
                              dialog_password_callback_t callback,
                              void* user_data);

/// @brief Set the input prompt of the open password dialog, and enable input.
/// @param self The bar instance.
/// @param prompt The prompt text.
/// @param echo true if the input may be shown, false if it should be masked.
void bar_dialog_set_prompt(bar_t* self, const char* prompt, bool echo);

/// @brief Set the status message of the open password dialog.
/// @param self The bar instance.
/// @param text The message, or NULL to clear it.
/// @param is_error true if the message is an error.
void bar_dialog_set_status(bar_t* self, const char* text, bool is_error);

/// @brief Close the currently open dialog, if any.
/// @param self The bar instance.
void bar_close_dialog(bar_t* self);

/// @brief Check whether the bar currently has an open dialog.
/// @param self The bar instance (may be NULL).
/// @returns true if a dialog is open.
bool bar_has_dialog(bar_t* self);

/// @brief Check whether the open dialog is modal (i.e. must not be cancelled by outside clicks).
/// @param self The bar instance (may be NULL).
/// @returns true if a modal dialog is open.
bool bar_dialog_is_modal(bar_t* self);

/// @brief Set the callback that shows or hides the screen cover behind popups.
///
/// The callback is called with the kind of cover before a popup surface is created (so that the
/// popup is stacked above the cover), and with BAR_COVER_NONE when the popup is closed.
/// @param self The bar instance.
/// @param callback The callback (may be NULL).
/// @param context Context passed to @p callback.
void bar_set_cover_callback(bar_t* self, bar_cover_callback_t callback, void* context);

/// @brief Get the Wayland surface of the open dialog, if any.
/// @param self The bar instance.
/// @returns The dialog's wl_surface, or NULL.
struct wl_surface* bar_dialog_surface(bar_t* self);

/// @brief Forward a pointer-enter event to the dialog.
/// @param self The bar instance.
/// @param x Pointer x-coordinate relative to the dialog surface (logical).
/// @param y Pointer y-coordinate relative to the dialog surface (logical).
void bar_dialog_pointer_enter(bar_t* self, double x, double y);

/// @brief Forward a pointer-leave event to the dialog.
/// @param self The bar instance.
void bar_dialog_pointer_leave(bar_t* self);

/// @brief Forward a pointer-move event to the dialog.
/// @param self The bar instance.
/// @param x Pointer x-coordinate relative to the dialog surface (logical).
/// @param y Pointer y-coordinate relative to the dialog surface (logical).
void bar_dialog_pointer_move(bar_t* self, double x, double y);

/// @brief Forward a pointer-button event to the dialog.
/// @param self The bar instance.
/// @return true if a button was clicked (and the dialog should be closed).
bool bar_dialog_pointer_click(bar_t* self);

/// @brief Set or clear the dialog-focused flag.
/// @param self The bar instance.
/// @param focused The new focus state.
void bar_dialog_set_focused(bar_t* self, bool focused);

/// @brief Check whether the dialog is currently focused (pointer is over it).
/// @param self The bar instance (may be NULL).
/// @returns true if the dialog has pointer focus.
bool bar_dialog_is_focused(bar_t* self);

/// @brief Check whether a surface is one of the notification banners (popups) of the bar.
/// @param self The bar instance (may be NULL).
/// @param surface The surface.
/// @returns true if @p surface is a banner surface.
bool bar_banners_own_surface(bar_t* self, struct wl_surface* surface);

/// @brief Check whether the pointer is over a notification banner.
/// @param self The bar instance (may be NULL).
/// @returns true if a banner has pointer focus.
bool bar_banners_have_pointer(bar_t* self);

/// @brief Forward a pointer enter event to the notification banners.
/// @param self The bar instance.
/// @param surface The banner surface that the pointer entered.
/// @param x The pointer x coordinate (surface local, logical).
/// @param y The pointer y coordinate (surface local, logical).
void bar_banners_pointer_enter(bar_t* self, struct wl_surface* surface, double x, double y);

/// @brief Forward a pointer leave event to the notification banners.
/// @param self The bar instance.
void bar_banners_pointer_leave(bar_t* self);

/// @brief Forward a pointer motion event to the notification banners.
/// @param self The bar instance.
/// @param x The pointer x coordinate (surface local, logical).
/// @param y The pointer y coordinate (surface local, logical).
void bar_banners_pointer_move(bar_t* self, double x, double y);

/// @brief Forward a pointer button event to the notification banners.
/// @param self The bar instance.
/// @param button The button.
/// @param press true if the button was pressed, false if it was released.
void bar_banners_pointer_click(bar_t* self, enum mouse_button_t button, bool press);

/// @brief Open the launcher overlay.
///
/// Closes any open popup first, and shows the cover (see bar_set_cover_callback()). The database is
/// borrowed by the launcher and must remain valid until the launcher is closed.
/// @param self The bar instance.
/// @param db The desktop database to query.
/// @param initial_query Initial search text (may be NULL or empty).
void bar_open_launcher(bar_t* self, struct desktop_database_s* db, const char* initial_query);

/// @brief Open the launcher overlay in home-file search mode.
///
/// Closes any open popup first, and shows the cover (see bar_set_cover_callback()). The file
/// index is borrowed by the launcher and must remain valid until the launcher is closed.
/// @param self The bar instance.
/// @param files The file index to query.
void bar_open_file_launcher(bar_t* self, struct file_index_s* files);

/// @brief Close the launcher overlay, if any.
/// @param self The bar instance.
void bar_close_launcher(bar_t* self);

/// @brief Check whether the bar currently has an open launcher.
/// @param self The bar instance (may be NULL).
/// @returns true if the launcher is open.
bool bar_has_launcher(bar_t* self);

/// @brief Get the Wayland surface of the open launcher, if any.
/// @param self The bar instance.
/// @returns The launcher's wl_surface, or NULL.
struct wl_surface* bar_launcher_surface(bar_t* self);

/// @brief Forward a pointer-enter event to the launcher.
/// @param self The bar instance.
/// @param x Pointer x-coordinate relative to the launcher surface (logical).
/// @param y Pointer y-coordinate relative to the launcher surface (logical).
void bar_launcher_pointer_enter(bar_t* self, double x, double y);

/// @brief Forward a pointer-leave event to the launcher.
/// @param self The bar instance.
void bar_launcher_pointer_leave(bar_t* self);

/// @brief Forward a pointer-move event to the launcher.
/// @param self The bar instance.
/// @param x Pointer x-coordinate relative to the launcher surface (logical).
/// @param y Pointer y-coordinate relative to the launcher surface (logical).
void bar_launcher_pointer_move(bar_t* self, double x, double y);

/// @brief Forward a pointer-button event to the launcher.
/// @param self The bar instance.
/// @param button The mouse button id.
/// @param press true for press, false for release.
/// @return true if a result was launched (and the launcher should be closed).
bool bar_launcher_pointer_click(bar_t* self, enum mouse_button_t button, bool press);

/// @brief Forward a scroll event to the launcher.
/// @param self The bar instance.
/// @param steps The number of scroll steps: positive when scrolling up, negative when scrolling
/// down.
void bar_launcher_pointer_scroll(bar_t* self, int steps);

/// @brief Set or clear the launcher-focused flag.
/// @param self The bar instance.
/// @param focused The new focus state.
void bar_launcher_set_focused(bar_t* self, bool focused);

/// @brief Check whether the launcher is currently focused (pointer is over it).
/// @param self The bar instance (may be NULL).
/// @returns true if the launcher has pointer focus.
bool bar_launcher_is_focused(bar_t* self);

/// @brief Forward a key event to the launcher.
/// @param self The bar instance.
/// @param event The translated key event.
/// @returns true if the launcher should be closed.
bool bar_launcher_key(bar_t* self, const key_event_t* event);

#endif  // MINIBAR_BAR_H_
