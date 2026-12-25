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

#ifndef MINIBAR_BANNER_BANNER_H_
#define MINIBAR_BANNER_BANNER_H_

#include <stdbool.h>
#include <stdint.h>

#include <input/events.h>

struct box_shadow_s;
typedef struct box_shadow_s box_shadow_t;
struct config_s;
typedef struct config_s config_t;
struct notify_store_s;
typedef struct notify_store_s notify_store_t;
struct text_renderer_s;
typedef struct text_renderer_s text_renderer_t;

struct wl_compositor;
struct wl_output;
struct wl_shm;
struct wl_surface;
struct wp_alpha_modifier_v1;
struct wp_viewporter;
struct zwlr_layer_shell_v1;

/// @brief Opaque type for the notification banners (popups) of a bar.
///
/// The banners show the notifications that the store wants to be shown as popups (see
/// notify_store_get_popup()), stacked next to the bar, newest first. Each banner is a separate
/// layer surface in the top layer, without keyboard interactivity. A banner ends its popup when
/// its time is up (while the pointer is over a banner, no popup ends). Clicking a banner activates
/// the notification, and clicking its close button (or right-clicking the banner) dismisses it.
typedef struct banners_s banners_t;

/// @brief Create the notification banners.
/// @param compositor The Wayland compositor.
/// @param layer_shell The layer shell.
/// @param viewporter The viewporter global.
/// @param shm The shared memory interface.
/// @param cfg Application configuration.
/// @param shadow Shared box shadow drawer (owned by the caller, must remain valid for the
/// lifetime of the object). May be NULL, in which case there is no shadow.
/// @param store The notification store.
/// @returns The banners, or NULL on failure.
banners_t* banners_create(struct wl_compositor* compositor,
                          struct zwlr_layer_shell_v1* layer_shell,
                          struct wp_viewporter* viewporter,
                          struct wl_shm* shm,
                          const config_t* cfg,
                          box_shadow_t* shadow,
                          notify_store_t* store);

/// @brief Set the Wayland alpha modifier global used for fades.
/// @param self The banners.
/// @param alpha_modifier The alpha modifier global, or NULL to disable fades.
void banners_set_alpha_modifier(banners_t* self, struct wp_alpha_modifier_v1* alpha_modifier);

/// @brief Destroy the notification banners (the popups in the store are not ended).
/// @param self The banners (may be NULL).
void banners_destroy(banners_t* self);

/// @brief Follow the popups in the store, fade out popups whose time is up and draw changed
/// banners.
///
/// Called on every iteration of the main loop. Requests a wake-up (see wake_at()) for the next
/// popup that ends (or fades out). If the compositor supports the alpha modifier, the popups fade
/// out instead of being destroyed when their time is up.
/// @param self The banners.
/// @param output The output to show the banners on (NULL hides them).
/// @param output_width The width of the output, in logical surface pixels.
/// @param txt The text renderer.
/// @param theme_generation Changes when the text renderer or the theme have changed (all banners
/// are then laid out and drawn again).
/// @param scale_120 Output scale factor in 1/120th units (120 = 1.0x).
/// @param now_ms The current monotonic time in milliseconds (see time_now_ms()).
void banners_update(banners_t* self,
                    struct wl_output* output,
                    int output_width,
                    text_renderer_t* txt,
                    uint32_t theme_generation,
                    int scale_120,
                    uint64_t now_ms);

/// @brief Check whether a surface belongs to one of the banners.
/// @param self The banners (may be NULL).
/// @param surface The surface.
/// @returns true if @p surface is a banner surface.
bool banners_owns_surface(const banners_t* self, const struct wl_surface* surface);

/// @brief Check whether the pointer is over a banner.
/// @param self The banners (may be NULL).
/// @returns true if the pointer is over a banner.
bool banners_has_pointer(const banners_t* self);

/// @brief Handle the pointer entering a banner surface.
/// @param self The banners.
/// @param surface The banner surface.
/// @param x The pointer x coordinate (surface local, logical).
/// @param y The pointer y coordinate (surface local, logical).
void banners_pointer_enter(banners_t* self, struct wl_surface* surface, double x, double y);

/// @brief Handle the pointer leaving a banner surface.
/// @param self The banners.
void banners_pointer_leave(banners_t* self);

/// @brief Handle pointer movement over a banner surface.
/// @param self The banners.
/// @param x The pointer x coordinate (surface local, logical).
/// @param y The pointer y coordinate (surface local, logical).
void banners_pointer_move(banners_t* self, double x, double y);

/// @brief Handle a pointer button over a banner surface.
/// @param self The banners.
/// @param button The button.
/// @param press true if the button was pressed, false if it was released.
void banners_pointer_click(banners_t* self, enum mouse_button_t button, bool press);

#endif  // MINIBAR_BANNER_BANNER_H_
