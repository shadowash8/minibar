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

#ifndef MINIBAR_LAUNCHER_H_
#define MINIBAR_LAUNCHER_H_

#include <stdbool.h>
#include <wayland-client.h>

#include "bar.h"
#include "config/config.h"
#include "desktop/desktop_database.h"
#include "input/events.h"
#include "text/text_renderer.h"

struct zwlr_layer_shell_v1;

/// @brief Opaque type for the application launcher overlay.
typedef struct launcher_s launcher_t;

/// @brief Create a new launcher overlay.
///
/// The launcher borrows @p db and never refreshes or destroys it. The caller must keep the database
/// alive for the entire lifetime of the launcher.
///
/// @param compositor The Wayland compositor global.
/// @param layer_shell The layer-shell global.
/// @param output The output to display the launcher on.
/// @param shm The SHM global.
/// @param output_width Output width in logical pixels.
/// @param output_height Output height in logical pixels.
/// @param bar_height Bar height in logical pixels.
/// @param txt Shared text renderer for menu text.
/// @param cfg Application configuration (for menu colors).
/// @param db Borrowed desktop entry database.
/// @param initial_query Initial search text (may be NULL or empty).
/// @returns A new launcher, or NULL on failure.
launcher_t* launcher_create(struct wl_compositor* compositor,
                            struct zwlr_layer_shell_v1* layer_shell,
                            struct wl_output* output,
                            struct wl_shm* shm,
                            int output_width,
                            int output_height,
                            int bar_height,
                            text_renderer_t* txt,
                            const config_t* cfg,
                            desktop_database_t* db,
                            const char* initial_query);

/// @brief Destroy a launcher and release all associated resources.
/// @param self The launcher to destroy (may be NULL).
void launcher_destroy(launcher_t* self);

/// @brief Get the Wayland surface backing this launcher.
/// @param self The launcher instance.
/// @returns The wl_surface pointer, or NULL.
struct wl_surface* launcher_get_surface(launcher_t* self);

/// @brief Called when the pointer enters the launcher surface.
/// @param self The launcher instance.
/// @param x Pointer x-coordinate relative to the launcher surface.
/// @param y Pointer y-coordinate relative to the launcher surface.
void launcher_pointer_enter(launcher_t* self, int x, int y);

/// @brief Called when the pointer leaves the launcher surface.
/// @param self The launcher instance.
void launcher_pointer_leave(launcher_t* self);

/// @brief Called when the pointer moves over the launcher surface.
/// @param self The launcher instance.
/// @param x Pointer x-coordinate relative to the launcher surface.
/// @param y Pointer y-coordinate relative to the launcher surface.
void launcher_pointer_move(launcher_t* self, int x, int y);

/// @brief Called when a mouse button is pressed or released on the launcher surface.
/// @param self The launcher instance.
/// @param button The mouse button id.
/// @param press true for press, false for release.
/// @returns true if a result was launched and the launcher should be closed.
bool launcher_pointer_click(launcher_t* self, enum mouse_button_t button, bool press);

/// @brief Called when a key is pressed while the launcher is open.
/// @param self The launcher instance.
/// @param event The translated key event.
/// @returns true if the launcher should be closed (escape or a result was launched).
bool launcher_key(launcher_t* self, const key_event_t* event);

#endif  // MINIBAR_LAUNCHER_H_
