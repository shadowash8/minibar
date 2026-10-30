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

#ifndef MINIBAR_ICON_THEME_H_
#define MINIBAR_ICON_THEME_H_

/// @brief Opaque type for a freedesktop.org icon theme lookup context.
typedef struct icon_theme_s icon_theme_t;

/// @brief Create an icon theme lookup context.
///
/// The search order is: the `hicolor` theme, then every other installed theme, and finally the
/// `pixmaps` directories. XDG data directories are read from the environment when the context is
/// created.
///
/// @returns A new icon theme context, or NULL on failure.
icon_theme_t* icon_theme_create(void);

/// @brief Destroy an icon theme lookup context.
/// @param self The icon theme context (may be NULL).
void icon_theme_destroy(icon_theme_t* self);

/// @brief Find a PNG icon by desktop-entry icon value.
///
/// If @p icon is an absolute path, it is returned as-is when it refers to a regular file.
/// Otherwise @p icon is treated as a theme icon name and resolved to the best size variant for
/// @p pixel_size.
///
/// @param self The icon theme context.
/// @param icon The desktop entry's Icon value.
/// @param pixel_size The desired icon size in pixels.
/// @returns A newly allocated absolute path that the caller must free, or NULL if the icon cannot
/// be found.
char* icon_theme_find(icon_theme_t* self, const char* icon, int pixel_size);

#endif  // MINIBAR_ICON_THEME_H_
