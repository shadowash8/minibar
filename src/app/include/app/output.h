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

#ifndef MINIBAR_APP_OUTPUT_H_
#define MINIBAR_APP_OUTPUT_H_

#include <stdbool.h>
#include <stdint.h>

#include <bar/bar.h>
#include <ui/control.h>

struct bar_s;
typedef struct bar_s bar_t;

struct config_s;
typedef struct config_s config_t;

struct notify_store_s;

struct wl_compositor;
struct wl_output;
struct wl_shm;
struct wl_surface;
struct wp_alpha_modifier_v1;
struct wp_fractional_scale_manager_v1;
struct wp_viewporter;
struct zwlr_layer_shell_v1;
struct zwlr_output_manager_v1;

struct output_s;
typedef struct output_s output_t;

typedef struct output_manager_s output_manager_t;

/// @brief Create an output manager.
/// @param cfg Application configuration (borrowed by the manager).
/// @param notifications Notification store shown by the bars (may be NULL; borrowed by the
///                      manager).
/// @returns A new output manager, or NULL on failure.
output_manager_t* output_manager_create(const config_t* cfg, struct notify_store_s* notifications);

/// @brief Destroy an output manager and all outputs it owns.
/// @param self The output manager (may be NULL).
void output_manager_destroy(output_manager_t* self);

/// @brief Set the Wayland globals required for creating output surfaces.
///
/// This may be called multiple times as globals are discovered. Surfaces are created once all
/// required globals are available.
/// @param self The output manager.
/// @param compositor The Wayland compositor global.
/// @param layer_shell The layer-shell global.
/// @param shm The SHM global.
void output_manager_set_globals(output_manager_t* self,
                                struct wl_compositor* compositor,
                                struct zwlr_layer_shell_v1* layer_shell,
                                struct wl_shm* shm);

/// @brief Set the viewporter global, which is required for covering outputs and scaling surfaces.
/// @param self The output manager.
/// @param viewporter The viewporter global.
void output_manager_set_viewporter(output_manager_t* self, struct wp_viewporter* viewporter);

/// @brief Set the fractional scale manager global, used to track per-surface fractional scales.
/// @param self The output manager.
/// @param fractional_scale_mgr The fractional scale manager global, or NULL if unsupported.
void output_manager_set_fractional_scale_manager(
    output_manager_t* self,
    struct wp_fractional_scale_manager_v1* fractional_scale_mgr);

/// @brief Set the alpha modifier global, which is used for surface fades.
/// @param self The output manager.
/// @param alpha_modifier The alpha modifier global, or NULL to disable surface fades.
void output_manager_set_alpha_modifier(output_manager_t* self,
                                       struct wp_alpha_modifier_v1* alpha_modifier);

/// @brief Check if a surface is a cover surface.
/// @param self The output manager.
/// @param surface The surface.
/// @returns true if @p surface belongs to a cover.
bool output_manager_is_cover_surface(output_manager_t* self, struct wl_surface* surface);

/// @brief Add a Wayland output and start tracking it.
/// @param self The output manager.
/// @param wl_output The Wayland output object (ownership is transferred to the manager).
/// @param name The registry name of the output.
void output_manager_handle_output(output_manager_t* self,
                                  struct wl_output* wl_output,
                                  uint32_t name);

/// @brief Remove a Wayland output by registry name.
/// @param self The output manager.
/// @param name The registry name of the output.
void output_manager_handle_output_remove(output_manager_t* self, uint32_t name);

/// @brief Start tracking a wlr output manager.
/// @param self The output manager.
/// @param manager The output manager global (ownership is transferred to the manager).
void output_manager_handle_output_manager(output_manager_t* self,
                                          struct zwlr_output_manager_v1* manager);

/// @brief Get the primary output.
/// @param self The output manager.
/// @returns The primary output, or NULL if there are no outputs.
output_t* output_manager_primary(output_manager_t* self);

/// @brief Get the output that currently has pointer focus.
/// @param self The output manager.
/// @returns The focused output, or NULL.
output_t* output_manager_focused(output_manager_t* self);

/// @brief Set the output that currently has pointer focus.
/// @param self The output manager.
/// @param output The focused output, or NULL to clear focus.
void output_manager_set_focused(output_manager_t* self, output_t* output);

/// @brief Find the output whose bar surface matches a Wayland surface.
/// @param self The output manager.
/// @param surface The Wayland surface to look up.
/// @returns The matching output, or NULL.
output_t* output_manager_output_for_surface(output_manager_t* self, struct wl_surface* surface);

/// @brief Map a Wayland surface (bar, menu, dialog or launcher) to its owning bar.
/// @param self The output manager.
/// @param surface The Wayland surface to look up.
/// @returns The owning bar, or NULL.
bar_t* output_manager_bar_for_surface(output_manager_t* self, struct wl_surface* surface);

/// @brief Get the bar that is focused or has a focused overlay.
/// @param self The output manager.
/// @returns The active bar, or NULL.
bar_t* output_manager_active_bar(output_manager_t* self);

/// @brief Update the bars, and redraw those whose visual state has changed.
///
/// The bars are drawn on demand, so this must be called on every iteration of the main loop: after
/// events have been handled, and when a requested wake-up is due (see base/wake.h). A bar that is
/// redrawn is paced by the display refresh until it is idle again.
/// @param self The output manager.
void output_manager_tick(output_manager_t* self);

/// @brief Reconfigure all bars after a configuration change.
/// @param self The output manager.
void output_manager_reconfigure_all(output_manager_t* self);

/// @brief Toggle a UI item.
///
/// If the item is open on any output it is closed, otherwise it is opened on the primary output,
/// ready for keyboard navigation.
/// @param self The output manager.
/// @param item The UI item to toggle.
void output_manager_toggle(output_manager_t* self, enum bar_item_t item);

/// @brief Apply a control command (e.g. from a media key) to the bar on the primary output.
/// @param self The output manager.
/// @param control The command.
void output_manager_control(output_manager_t* self, const control_t* control);

/// @brief Get an output's bar.
/// @param self The output (may be NULL).
/// @returns The bar, or NULL.
bar_t* output_get_bar(output_t* self);

/// @brief Get an output's Wayland output object.
/// @param self The output (may be NULL).
/// @returns The Wayland output, or NULL.
struct wl_output* output_get_wl_output(output_t* self);

/// @brief Get an output's width in physical pixels.
/// @param self The output (may be NULL).
/// @returns The width in physical pixels.
int output_get_width(output_t* self);

/// @brief Get an output's render width in logical pixels.
/// @param self The output (may be NULL).
/// @returns The render width in logical pixels.
int output_get_render_width(output_t* self);

/// @brief Get an output's scale factor.
/// @param self The output (may be NULL).
/// @returns The scale factor.
int output_get_scale(output_t* self);

#endif  // MINIBAR_APP_OUTPUT_H_
