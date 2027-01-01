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

#ifndef MINIBAR_WIDGETS_LAUNCH_WIDGET_H_
#define MINIBAR_WIDGETS_LAUNCH_WIDGET_H_

#include <ui/widget.h>

/// @brief Create a launch widget.
/// @param cfg Application configuration.
/// @param txt Shared text renderer.
/// @param cluster The cluster to which the widget belongs.
/// @returns A pointer to the new widget, or NULL on failure.
widget_t* launch_widget_create(const config_t* cfg,
                               text_renderer_t* txt,
                               enum widget_cluster_t cluster);

/// @brief Open the quick-launch dialog (the launcher) with an empty search query.
/// @param widget A launch widget created by launch_widget_create() (may be NULL).
void launch_widget_open_search(widget_t* widget);

/// @brief Open the home-file fuzzy search launcher.
/// @param widget A launch widget created by launch_widget_create() (may be NULL).
void launch_widget_open_files(widget_t* widget);

#endif  // MINIBAR_WIDGETS_LAUNCH_WIDGET_H_
