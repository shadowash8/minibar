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

#ifndef MINIBAR_CONFIRMATION_DIALOG_H_
#define MINIBAR_CONFIRMATION_DIALOG_H_

#include <stdbool.h>
#include <stdint.h>
#include <wayland-client.h>

#include "config.h"
#include "dialog_factory.h"
#include "gfx/text_renderer.h"

struct zwlr_layer_shell_v1;

/// @brief Opaque type for a confirmation dialog.
typedef struct confirmation_dialog_s confirmation_dialog_t;

/// @brief Create a new confirmation dialog.
/// @param compositor The Wayland compositor.
/// @param layer_shell The wlr-layer-shell protocol object.
/// @param output The output to show the dialog on.
/// @param shm The Wayland SHM object.
/// @param center_x X-coordinate for the center of the dialog.
/// @param center_y Y-coordinate for the center of the dialog.
/// @param txt Text renderer for drawing the question and buttons.
/// @param cfg Configuration object.
/// @param kind The kind of dialog (determines button labels and responses).
/// @param question The question string to display.
/// @param callback Callback invoked when a button is clicked.
/// @param user_data User data passed to @p callback.
/// @returns A new confirmation dialog, or NULL on failure.
confirmation_dialog_t* confirmation_dialog_create(struct wl_compositor* compositor,
                                                  struct zwlr_layer_shell_v1* layer_shell,
                                                  struct wl_output* output,
                                                  struct wl_shm* shm,
                                                  int center_x,
                                                  int center_y,
                                                  text_renderer_t* txt,
                                                  const config_t* cfg,
                                                  enum dialog_kind_t kind,
                                                  const char* question,
                                                  dialog_callback_t callback,
                                                  void* user_data);

/// @brief Destroy a confirmation dialog.
/// @param self The dialog to destroy (may be NULL).
void confirmation_dialog_destroy(confirmation_dialog_t* self);

/// @brief Get the Wayland surface for the dialog.
/// @param self The dialog instance.
/// @returns The Wayland surface, or NULL if @p self is NULL.
struct wl_surface* confirmation_dialog_get_surface(confirmation_dialog_t* self);

/// @brief Forward a pointer-enter event to the dialog.
/// @param self The dialog instance.
/// @param x Pointer x-coordinate relative to the dialog surface.
/// @param y Pointer y-coordinate relative to the dialog surface.
void confirmation_dialog_pointer_enter(confirmation_dialog_t* self, int x, int y);

/// @brief Forward a pointer-leave event to the dialog.
/// @param self The dialog instance.
void confirmation_dialog_pointer_leave(confirmation_dialog_t* self);

/// @brief Forward a pointer-move event to the dialog.
/// @param self The dialog instance.
/// @param x Pointer x-coordinate relative to the dialog surface.
/// @param y Pointer y-coordinate relative to the dialog surface.
void confirmation_dialog_pointer_move(confirmation_dialog_t* self, int x, int y);

/// @brief Forward a pointer-click event to the dialog.
///
/// If the click is on one of the dialog buttons, the dialog callback is invoked.
///
/// @param self The dialog instance.
/// @returns true if a button was clicked (and the dialog should be closed).
bool confirmation_dialog_pointer_click(confirmation_dialog_t* self);

#endif  // MINIBAR_CONFIRMATION_DIALOG_H_
