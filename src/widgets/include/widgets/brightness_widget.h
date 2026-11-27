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

#ifndef MINIBAR_BRIGHTNESS_WIDGET_H_
#define MINIBAR_BRIGHTNESS_WIDGET_H_

#include <stdbool.h>

#include <ui/control.h>
#include <ui/widget.h>

/// @brief Create a brightness widget.
///
/// The widget shows the brightness of the display backlight, and offers a menu with a brightness
/// slider. Scrolling the mouse wheel over the widget changes the brightness. It is hidden while
/// the system has no backlight (e.g. on desktops). If the brightness cannot be changed, the level
/// is still shown, but there is no menu and scrolling is ignored.
///
/// @param cfg Application configuration.
/// @param txt Shared text renderer.
/// @param cluster The cluster to which the widget belongs.
/// @returns A pointer to the new widget, or NULL on failure.
widget_t* brightness_widget_create(const config_t* cfg,
                                   text_renderer_t* txt,
                                   enum widget_cluster_t cluster);

/// @brief Apply a control command (e.g. from a media key) to the brightness.
///
/// "up" and "down" change the brightness by the configured step ("brightness.step"). The
/// brightness never goes below 1 % (see brightness_set_percent()).
/// @param widget The brightness widget.
/// @param control The command (CONTROL_TARGET_BRIGHTNESS).
/// @returns true if the command was applied, false if the brightness can not be changed.
bool brightness_widget_control(widget_t* widget, const control_t* control);

#endif  // MINIBAR_BRIGHTNESS_WIDGET_H_
