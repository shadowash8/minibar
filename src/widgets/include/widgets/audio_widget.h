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

#ifndef MINIBAR_WIDGETS_AUDIO_WIDGET_H_
#define MINIBAR_WIDGETS_AUDIO_WIDGET_H_

#include <stdbool.h>

#include <ui/control.h>
#include <ui/widget.h>

/// @brief Create an audio volume widget.
///
/// The widget shows the volume and mute state of the default audio output, and offers a menu for
/// adjusting them. It is hidden while no audio backend is available (see audio_mixer.h).
///
/// @param cfg Application configuration.
/// @param txt Shared text renderer.
/// @param cluster The cluster to which the widget belongs.
/// @returns A pointer to the new widget, or NULL on failure.
widget_t* audio_widget_create(const config_t* cfg,
                              text_renderer_t* txt,
                              enum widget_cluster_t cluster);

/// @brief Apply a control command (e.g. from a media key) to the audio output or input.
///
/// The volume is kept within the configured range ("audio.max_volume"), "up" and "down" change it
/// by the configured step ("audio.step"), and changes of the output volume play the volume cue,
/// just like changes made in the widget's menu.
/// @param widget The audio widget.
/// @param control The command (CONTROL_TARGET_VOLUME or CONTROL_TARGET_MIC).
/// @returns true if the command was applied, false if the device is not available.
bool audio_widget_control(widget_t* widget, const control_t* control);

#endif  // MINIBAR_WIDGETS_AUDIO_WIDGET_H_
