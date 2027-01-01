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
// THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING
// BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND
// NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM,
// DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
// OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
//-------------------------------------------------------------------------------------------------

#ifndef MINIBAR_ICON_CACHE_H_
#define MINIBAR_ICON_CACHE_H_

#include <gfx/image.h>

struct icon_theme_s;
typedef struct icon_theme_s icon_theme_t;

/// @brief Opaque type for a bounded application icon cache.
typedef struct icon_cache_s icon_cache_t;

/// @brief Create an icon cache with its own icon theme.
///
/// Icons are decoded lazily and scaled to @p pixel_size. Missing icons are cached as misses, and
/// entries are evicted with a least-recently-used policy.
///
/// @param pixel_size The icon size in pixels.
/// @param themes Icon theme names in priority order, separated by `|` (see icon_theme_create()).
/// May be NULL.
/// @returns A new icon cache, or NULL on failure.
icon_cache_t* icon_cache_create(int pixel_size, const char* themes);

/// @brief Create an icon cache that shares an existing icon theme.
///
/// The cache takes a reference to @p theme and releases it when the cache is destroyed.
///
/// @param pixel_size The icon size in pixels.
/// @param theme The icon theme to use (must not be NULL).
/// @returns A new icon cache, or NULL on failure.
icon_cache_t* icon_cache_create_with_theme(int pixel_size, icon_theme_t* theme);

/// @brief Destroy an icon cache and every image it owns.
/// @param self The icon cache (may be NULL).
void icon_cache_destroy(icon_cache_t* self);

/// @brief Get the pixel size that icons are scaled to.
/// @param self The icon cache (may be NULL).
/// @returns the icon size in pixels, or 0 if @p self is NULL.
int icon_cache_pixel_size(const icon_cache_t* self);

/// @brief Look up an application icon.
///
/// The icon is loaded on first use. If @p icon is NULL, empty, or cannot be loaded, a generic
/// `application-x-executable` icon is returned when available.
///
/// @param self The icon cache.
/// @param icon The desktop entry's Icon value (may be NULL).
/// @returns A borrowed image owned by the cache, or NULL if no icon is available.
const image_t* icon_cache_get(icon_cache_t* self, const char* icon);

/// @brief Look up an icon without falling back to a generic executable icon.
///
/// The icon is loaded on first use and misses are cached.
///
/// @param self The icon cache.
/// @param icon The icon name or file path (may be NULL).
/// @returns A borrowed image owned by the cache, or NULL if @p icon is NULL, empty, or not found.
const image_t* icon_cache_try_get(icon_cache_t* self, const char* icon);

#endif  // MINIBAR_ICON_CACHE_H_
