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

#ifndef MINIBAR_WIDGETS_NOTIFY_WIDGET_H_
#define MINIBAR_WIDGETS_NOTIFY_WIDGET_H_

#include <ui/widget.h>

struct notify_store_s;
typedef struct notify_store_s notify_store_t;

/// @brief Create a notifications widget.
///
/// The widget shows a bell and the number of unread notifications, and its menu lists the
/// notifications. Clicking a notification activates it (see notify_store_activate()). The menu also
/// turns "do not disturb" on and off (the bell is then dimmed), so the widget is always visible
/// (with a store). It is drawn left-aligned at the x position passed to draw() (i.e. it extends to
/// the right).
/// @param cfg Application configuration.
/// @param txt Shared text renderer.
/// @param cluster The cluster to which the widget belongs.
/// @param store The notification store to show (may be NULL, in which case the widget is never
///              visible).
/// @returns A pointer to the new widget, or NULL on failure.
widget_t* notify_widget_create(const config_t* cfg,
                               text_renderer_t* txt,
                               enum widget_cluster_t cluster,
                               notify_store_t* store);

#endif  // MINIBAR_WIDGETS_NOTIFY_WIDGET_H_
