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

#ifndef MINIBAR_WORKSPACE_WIDGET_H_
#define MINIBAR_WORKSPACE_WIDGET_H_

#include <ui/widget.h>

struct wl_output;

/// @brief Create a workspace indicator widget.
///
/// The widget shows one rectangle per workspace of the bar's output: the active workspace is
/// filled and the inactive workspaces are outlined. It is only visible when the workspace
/// indicator is enabled in the configuration and the compositor supports `ext-workspace-v1`.
///
/// @param cfg Application configuration.
/// @param cluster The cluster to which the widget belongs.
/// @returns A pointer to the new widget, or NULL on failure.
widget_t* workspace_widget_create(const config_t* cfg, enum widget_cluster_t cluster);

/// @brief Set the output whose workspaces the widget shows.
/// @param widget The workspace widget.
/// @param output The Wayland output (may be NULL).
void workspace_widget_set_output(widget_t* widget, struct wl_output* output);

#endif  // MINIBAR_WORKSPACE_WIDGET_H_
