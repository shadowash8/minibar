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

#ifndef MINIBAR_OSD_OSD_H_
#define MINIBAR_OSD_OSD_H_

#include <stdbool.h>
#include <stdint.h>

#include <ui/control.h>

struct box_shadow_s;
typedef struct box_shadow_s box_shadow_t;
struct config_s;
typedef struct config_s config_t;
struct text_renderer_s;
typedef struct text_renderer_s text_renderer_t;

struct wl_compositor;
struct wl_output;
struct wl_shm;
struct wp_alpha_modifier_v1;
struct wp_viewporter;
struct zwlr_layer_shell_v1;

/// @brief Opaque type for the on-screen display (OSD).
///
/// The OSD briefly shows a level (e.g. the volume) with an icon and a level bar, centered near the
/// bottom edge of the output. It is a layer surface in the overlay layer, so that it is also shown
/// over fullscreen windows. It never takes keyboard focus, and it has an empty input region, so
/// that it never takes pointer input either. The surface only exists while the OSD is shown.
typedef struct osd_s osd_t;

/// @brief Create the on-screen display (nothing is shown until osd_show() is called).
/// @param compositor The Wayland compositor.
/// @param layer_shell The layer shell.
/// @param viewporter The viewporter global.
/// @param shm The shared memory interface.
/// @param cfg Application configuration.
/// @param shadow Shared box shadow drawer (owned by the caller, must remain valid for the
/// lifetime of the object). May be NULL, in which case there is no shadow.
/// @returns The OSD, or NULL on failure.
osd_t* osd_create(struct wl_compositor* compositor,
                  struct zwlr_layer_shell_v1* layer_shell,
                  struct wp_viewporter* viewporter,
                  struct wl_shm* shm,
                  const config_t* cfg,
                  box_shadow_t* shadow);

/// @brief Destroy the on-screen display.
/// @param self The OSD (may be NULL).
void osd_destroy(osd_t* self);

/// @brief Set the Wayland alpha modifier global used for fades.
/// @param self The OSD (may be NULL).
/// @param alpha_modifier The alpha modifier global, or NULL to disable fades.
void osd_set_alpha_modifier(osd_t* self, struct wp_alpha_modifier_v1* alpha_modifier);

/// @brief Show a level (or replace the shown level) for a while.
///
/// While the OSD is shown, a wake-up is requested for when it shall be hidden. If the compositor
/// supports the alpha modifier, the OSD fades out instead of being destroyed when the time is up.
/// @param self The OSD (may be NULL).
/// @param target What the level is (it selects the icon).
/// @param level The level, in percent (0-100).
/// @param muted true if the device is muted (the icon and the level bar are dimmed).
/// @param now_ms The current monotonic time in milliseconds (see time_now_ms()).
void osd_show(osd_t* self, control_target_t target, int level, bool muted, uint64_t now_ms);

/// @brief Show, draw and hide the OSD as needed.
///
/// Called on every iteration of the main loop. While the OSD is shown, a wake-up is requested for
/// when it shall be hidden (see wake_at()). If the compositor supports the alpha modifier, the OSD
/// fades out when the time is up and is destroyed when the fade is done.
/// @param self The OSD (may be NULL).
/// @param output The output to show the OSD on (NULL hides it).
/// @param txt The text renderer.
/// @param theme_generation Changes when the text renderer or the theme have changed.
/// @param scale_120 Output scale factor in 1/120th units (120 = 1.0x).
/// @param now_ms The current monotonic time in milliseconds (see time_now_ms()).
void osd_update(osd_t* self,
                struct wl_output* output,
                text_renderer_t* txt,
                uint32_t theme_generation,
                int scale_120,
                uint64_t now_ms);

#endif  // MINIBAR_OSD_OSD_H_
