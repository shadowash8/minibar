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

#include <input/events.h>

struct box_shadow_s;
typedef struct box_shadow_s box_shadow_t;
struct config_s;
typedef struct config_s config_t;
struct desktop_database_s;
typedef struct desktop_database_s desktop_database_t;
struct file_index_s;
typedef struct file_index_s file_index_t;
struct icon_theme_s;
typedef struct icon_theme_s icon_theme_t;
struct text_renderer_s;
typedef struct text_renderer_s text_renderer_t;

struct wl_compositor;
struct wl_output;
struct wl_shm;
struct wl_surface;
struct wp_viewporter;
struct zwlr_layer_shell_v1;

/// @brief What the launcher searches and opens.
enum launcher_mode_t {
  LAUNCHER_MODE_APPS = 0,  ///< Installed desktop applications.
  LAUNCHER_MODE_FILES,     ///< User files in the home directory.
};

/// @brief Opaque type for the application/file launcher overlay.
typedef struct launcher_s launcher_t;

/// @brief Create a new launcher overlay.
///
/// The launcher borrows @p db and never refreshes or destroys it. The caller must keep the database
/// alive for the entire lifetime of the launcher.
///
/// @param compositor The Wayland compositor global.
/// @param layer_shell The layer-shell global.
/// @param viewporter The viewporter global.
/// @param output The output to display the launcher on.
/// @param shm The SHM global.
/// @param output_width Output width in logical pixels.
/// @param output_height Output height in logical pixels.
/// @param bar_height Bar height in logical pixels.
/// @param scale_120 Output scale factor in 1/120th units (120 = 1.0x).
/// @param txt Shared text renderer for menu text.
/// @param shadow Shared box shadow drawer (owned by the caller, must remain valid for the
/// lifetime of the object). May be NULL, in which case there is no shadow.
/// @param cfg Application configuration (for menu colors).
/// @param theme Shared icon theme for application icons.
/// @param db Borrowed desktop entry database.
/// @param initial_query Initial search text (may be NULL or empty).
/// @returns A new launcher, or NULL on failure.
launcher_t* launcher_create(struct wl_compositor* compositor,
                            struct zwlr_layer_shell_v1* layer_shell,
                            struct wp_viewporter* viewporter,
                            struct wl_output* output,
                            struct wl_shm* shm,
                            int output_width,
                            int output_height,
                            int bar_height,
                            int scale_120,
                            text_renderer_t* txt,
                            box_shadow_t* shadow,
                            const config_t* cfg,
                            icon_theme_t* theme,
                            desktop_database_t* db,
                            const char* initial_query);

/// @brief Create a new home-file fuzzy search launcher overlay.
///
/// The launcher borrows @p files and never destroys it. The caller must keep @p files alive for
/// the entire lifetime of the launcher.
///
/// @param compositor The Wayland compositor global.
/// @param layer_shell The layer-shell global.
/// @param viewporter The viewporter global.
/// @param output The output to display the launcher on.
/// @param shm The SHM global.
/// @param output_width Output width in logical pixels.
/// @param output_height Output height in logical pixels.
/// @param bar_height Bar height in logical pixels.
/// @param scale_120 Output scale factor in 1/120th units (120 = 1.0x).
/// @param txt Shared text renderer for menu text.
/// @param shadow Shared box shadow drawer (may be NULL).
/// @param cfg Application configuration.
/// @param theme Shared icon theme for file type icons.
/// @param files Borrowed home file index.
/// @returns A new launcher, or NULL on failure.
launcher_t* launcher_create_files(struct wl_compositor* compositor,
                                  struct zwlr_layer_shell_v1* layer_shell,
                                  struct wp_viewporter* viewporter,
                                  struct wl_output* output,
                                  struct wl_shm* shm,
                                  int output_width,
                                  int output_height,
                                  int bar_height,
                                  int scale_120,
                                  text_renderer_t* txt,
                                  box_shadow_t* shadow,
                                  const config_t* cfg,
                                  icon_theme_t* theme,
                                  file_index_t* files);

/// @brief Get the mode of the launcher (apps or files).
/// @param self The launcher instance (may be NULL).
/// @returns the launcher mode (LAUNCHER_MODE_APPS if @p self is NULL).
enum launcher_mode_t launcher_mode(const launcher_t* self);

/// @brief Destroy a launcher and release all associated resources.
/// @param self The launcher to destroy (may be NULL).
void launcher_destroy(launcher_t* self);

/// @brief Get the Wayland surface backing this launcher.
/// @param self The launcher instance.
/// @returns The wl_surface pointer, or NULL.
struct wl_surface* launcher_get_surface(launcher_t* self);

/// @brief Called when the pointer enters the launcher surface.
/// @param self The launcher instance.
/// @param x Pointer x-coordinate relative to the launcher surface (logical).
/// @param y Pointer y-coordinate relative to the launcher surface (logical).
void launcher_pointer_enter(launcher_t* self, double x, double y);

/// @brief Called when the pointer leaves the launcher surface.
/// @param self The launcher instance.
void launcher_pointer_leave(launcher_t* self);

/// @brief Called when the pointer moves over the launcher surface.
/// @param self The launcher instance.
/// @param x Pointer x-coordinate relative to the launcher surface (logical).
/// @param y Pointer y-coordinate relative to the launcher surface (logical).
void launcher_pointer_move(launcher_t* self, double x, double y);

/// @brief Called when a mouse button is pressed or released on the launcher surface.
/// @param self The launcher instance.
/// @param button The mouse button id.
/// @param press true for press, false for release.
/// @returns true if a result was launched and the launcher should be closed.
bool launcher_pointer_click(launcher_t* self, enum mouse_button_t button, bool press);

/// @brief Called when the pointer scrolls (e.g. the mouse wheel) over the launcher surface.
/// @param self The launcher instance.
/// @param steps The number of scroll steps: positive when scrolling up, negative when scrolling
/// down.
void launcher_pointer_scroll(launcher_t* self, int steps);

/// @brief Called when a key is pressed while the launcher is open.
/// @param self The launcher instance.
/// @param event The translated key event.
/// @returns true if the launcher should be closed (escape or a result was launched).
bool launcher_key(launcher_t* self, const key_event_t* event);

#endif  // MINIBAR_LAUNCHER_H_
