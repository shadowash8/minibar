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

#ifndef MINIBAR_COVER_H_
#define MINIBAR_COVER_H_

#include <stdbool.h>
#include <stdint.h>

struct wl_compositor;
struct wl_output;
struct wl_shm;
struct wl_surface;
struct wp_viewporter;
struct zwlr_layer_shell_v1;

/// @brief A full-screen, single color overlay that covers one output.
///
/// The cover is placed in the overlay layer, covers the entire output (including exclusive zones
/// such as panels) and receives all pointer input that is not handled by surfaces above it. It
/// never takes keyboard focus. Create it before the surfaces that shall be shown above it.
///
/// The cover uses a single pixel buffer that is scaled to the output size, so it requires very
/// little memory. It can fade in and out, driven by frame callbacks on its own surface.
typedef struct cover_s cover_t;

/// @brief Callback that is called when a cover has faded out (see cover_fade_out()).
/// @param context The context given to cover_fade_out().
/// @param cover The cover, which may be destroyed by the callback.
typedef void (*cover_faded_callback_t)(void* context, cover_t* cover);

/// @brief Create a cover for an output.
/// @param compositor The Wayland compositor.
/// @param layer_shell The layer shell.
/// @param viewporter The viewporter, used for scaling the single pixel buffer.
/// @param shm The Wayland SHM global.
/// @param output The output to cover.
/// @param color The cover color (in RGBA8888 format, not premultiplied). A fully transparent cover
/// still receives pointer input.
/// @param fade_in_ms Duration of the fade-in in milliseconds (0 shows the cover immediately).
/// @param input_skip_height Height of an area at the top or bottom edge of the output that does not
/// receive pointer input (e.g. a bar that shall remain clickable), or 0.
/// @param input_skip_bottom True if the area that does not receive pointer input is at the bottom
/// edge of the output, false if it is at the top edge.
/// @returns A new cover, or NULL on failure.
cover_t* cover_create(struct wl_compositor* compositor,
                      struct zwlr_layer_shell_v1* layer_shell,
                      struct wp_viewporter* viewporter,
                      struct wl_shm* shm,
                      struct wl_output* output,
                      uint32_t color,
                      int fade_in_ms,
                      int input_skip_height,
                      bool input_skip_bottom);

/// @brief Destroy a cover.
/// @param self The cover (may be NULL).
void cover_destroy(cover_t* self);

/// @brief Get the Wayland surface of the cover.
/// @param self The cover (may be NULL).
/// @returns The surface, or NULL if @p self is NULL.
struct wl_surface* cover_get_surface(const cover_t* self);

/// @brief Fade the cover in again (e.g. a cover that is fading out), from its current opacity.
///
/// Also makes the cover receive pointer input again, and cancels the callback of a fade-out.
/// @param self The cover (may be NULL).
/// @param duration_ms Duration of a full fade in milliseconds (0 shows the cover immediately).
void cover_fade_in(cover_t* self, int duration_ms);

/// @brief Fade the cover out, from its current opacity.
///
/// The cover stops receiving pointer input immediately, so that the surfaces below it can be used
/// while it fades out.
/// @param self The cover (may be NULL).
/// @param duration_ms Duration of a full fade in milliseconds (0 hides the cover immediately).
/// @param callback Called when the cover has faded out (may be NULL). The callback may destroy the
/// cover. It may be called before this function returns.
/// @param context Context for @p callback.
void cover_fade_out(cover_t* self, int duration_ms, cover_faded_callback_t callback, void* context);

#endif  // MINIBAR_COVER_H_
