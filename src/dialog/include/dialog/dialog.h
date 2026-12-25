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

#ifndef MINIBAR_DIALOG_H_
#define MINIBAR_DIALOG_H_

#include <stdbool.h>
#include <stdint.h>

#include <ui/dialog_factory.h>

struct box_shadow_s;
typedef struct box_shadow_s box_shadow_t;
struct config_s;
typedef struct config_s config_t;
struct key_event_s;
typedef struct key_event_s key_event_t;
struct text_renderer_s;
typedef struct text_renderer_s text_renderer_t;

struct wl_compositor;
struct wl_output;
struct wl_shm;
struct wl_surface;
struct wp_viewporter;
struct zwlr_layer_shell_v1;

/// @brief Opaque type for a dialog.
typedef struct dialog_s dialog_t;

/// @brief Callback for password dialogs.
///
/// Invoked with the entered text when the user submits the input (the dialog stays open, and
/// input is disabled until the next call to dialog_set_prompt()), or with NULL when the dialog is
/// cancelled or destroyed. The text is wiped after the callback returns, so it must be copied if
/// it is needed later.
///
/// @param user_data User data passed to dialog_create_password().
/// @param text The entered text, or NULL if the dialog was cancelled.
typedef void (*dialog_password_callback_t)(void* user_data, const char* text);

/// @brief Create a new dialog.
/// @param compositor The Wayland compositor.
/// @param layer_shell The wlr-layer-shell protocol object.
/// @param viewporter The viewporter global.
/// @param output The output to show the dialog on.
/// @param shm The Wayland SHM object.
/// @param center_x X-coordinate for the center of the dialog (logical).
/// @param center_y Y-coordinate for the center of the dialog (logical).
/// @param scale_120 Output scale factor in 1/120th units (120 = 1.0x).
/// @param txt Text renderer for drawing the question and buttons.
/// @param shadow Shared box shadow drawer (owned by the caller, must remain valid for the
/// lifetime of the object). May be NULL, in which case there is no shadow.
/// @param cfg Configuration object.
/// @param kind The kind of dialog (determines button labels and responses).
/// @param question The question string to display.
/// @param callback Callback invoked when a button is clicked.
/// @param user_data User data passed to @p callback.
/// @returns A new dialog, or NULL on failure.
dialog_t* dialog_create(struct wl_compositor* compositor,
                        struct zwlr_layer_shell_v1* layer_shell,
                        struct wp_viewporter* viewporter,
                        struct wl_output* output,
                        struct wl_shm* shm,
                        int center_x,
                        int center_y,
                        int scale_120,
                        text_renderer_t* txt,
                        box_shadow_t* shadow,
                        const config_t* cfg,
                        enum dialog_kind_t kind,
                        const char* question,
                        dialog_callback_t callback,
                        void* user_data);

/// @brief Create a new password (authentication) dialog.
///
/// The dialog shows a message, the identity that is authenticating, a masked entry field and
/// "Cancel" / "Authenticate" buttons. Input is disabled until dialog_set_prompt() is called.
///
/// @param compositor The Wayland compositor.
/// @param layer_shell The wlr-layer-shell protocol object.
/// @param viewporter The viewporter global.
/// @param output The output to show the dialog on.
/// @param shm The Wayland SHM object.
/// @param center_x X-coordinate for the center of the dialog (logical).
/// @param center_y Y-coordinate for the center of the dialog (logical).
/// @param scale_120 Output scale factor in 1/120th units (120 = 1.0x).
/// @param txt Text renderer for drawing the text and buttons.
/// @param shadow Shared box shadow drawer (owned by the caller, must remain valid for the
/// lifetime of the object). May be NULL, in which case there is no shadow.
/// @param cfg Configuration object.
/// @param message The message to display (copied).
/// @param username The name of the user that is authenticating (copied).
/// @param callback Callback invoked when the input is submitted or the dialog is cancelled.
/// @param user_data User data passed to @p callback.
/// @returns A new dialog, or NULL on failure.
dialog_t* dialog_create_password(struct wl_compositor* compositor,
                                 struct zwlr_layer_shell_v1* layer_shell,
                                 struct wp_viewporter* viewporter,
                                 struct wl_output* output,
                                 struct wl_shm* shm,
                                 int center_x,
                                 int center_y,
                                 int scale_120,
                                 text_renderer_t* txt,
                                 box_shadow_t* shadow,
                                 const config_t* cfg,
                                 const char* message,
                                 const char* username,
                                 dialog_password_callback_t callback,
                                 void* user_data);

/// @brief Create a new about dialog.
///
/// The dialog shows the minibar icon, name and version, information about the computer (name,
/// operating system, kernel, processor, memory, disk and graphics card) and a "Close" button. All
/// text uses the same font; the labels and the version are dimmed.
///
/// @param compositor The Wayland compositor.
/// @param layer_shell The wlr-layer-shell protocol object.
/// @param viewporter The viewporter global.
/// @param output The output to show the dialog on.
/// @param shm The Wayland SHM object.
/// @param center_x X-coordinate for the center of the dialog (logical).
/// @param center_y Y-coordinate for the center of the dialog (logical).
/// @param scale_120 Output scale factor in 1/120th units (120 = 1.0x).
/// @param txt Text renderer for drawing the text and the button.
/// @param shadow Shared box shadow drawer (owned by the caller, must remain valid for the
/// lifetime of the object). May be NULL, in which case there is no shadow.
/// @param cfg Configuration object.
/// @returns A new dialog, or NULL on failure.
dialog_t* dialog_create_about(struct wl_compositor* compositor,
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

/// @brief Destroy a dialog.
/// @param self The dialog to destroy (may be NULL).
void dialog_destroy(dialog_t* self);

/// @brief Set the input prompt of a password dialog, and enable input.
///
/// Any previously entered text is cleared. Does nothing for other dialog kinds.
/// @param self The dialog instance.
/// @param prompt The prompt text (e.g. "Password:").
/// @param echo true if the input may be shown, false if it should be masked.
void dialog_set_prompt(dialog_t* self, const char* prompt, bool echo);

/// @brief Set the status message of a password dialog.
///
/// Does nothing for other dialog kinds.
/// @param self The dialog instance.
/// @param text The message, or NULL/empty to clear the message.
/// @param is_error true if the message is an error.
void dialog_set_status(dialog_t* self, const char* text, bool is_error);

/// @brief Get the Wayland surface for the dialog.
/// @param self The dialog instance.
/// @returns The Wayland surface, or NULL if @p self is NULL.
struct wl_surface* dialog_get_surface(dialog_t* self);

/// @brief Check if a dialog is modal.
///
/// A modal dialog (e.g. a password dialog) must not be cancelled by clicking outside of it.
/// @param self The dialog instance (may be NULL).
/// @returns true if @p self is a modal dialog.
bool dialog_is_modal(const dialog_t* self);

/// @brief Forward a pointer-enter event to the dialog.
/// @param self The dialog instance.
/// @param x Pointer x-coordinate relative to the dialog surface (logical).
/// @param y Pointer y-coordinate relative to the dialog surface (logical).
void dialog_pointer_enter(dialog_t* self, double x, double y);

/// @brief Forward a pointer-leave event to the dialog.
/// @param self The dialog instance.
void dialog_pointer_leave(dialog_t* self);

/// @brief Forward a pointer-move event to the dialog.
/// @param self The dialog instance.
/// @param x Pointer x-coordinate relative to the dialog surface (logical).
/// @param y Pointer y-coordinate relative to the dialog surface (logical).
void dialog_pointer_move(dialog_t* self, double x, double y);

/// @brief Forward a pointer-click event to the dialog.
///
/// If the click is on one of the dialog buttons, the dialog callback is invoked.
///
/// @param self The dialog instance.
/// @returns true if the dialog should be closed.
bool dialog_pointer_click(dialog_t* self);

/// @brief Forward a key event to the dialog.
///
/// For question dialogs, the left/right arrow keys move the button focus and enter activates
/// the focused button (invoking the callback). For password dialogs, keys edit the input and enter
/// submits it. For about dialogs, enter requests the dialog to be closed. Escape requests
/// the dialog to be closed in all cases.
///
/// @param self The dialog instance.
/// @param event The key event.
/// @returns true if the dialog should be closed.
bool dialog_key(dialog_t* self, const key_event_t* event);

#endif  // MINIBAR_DIALOG_H_
