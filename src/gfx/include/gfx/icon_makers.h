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

#ifndef MINIBAR_GFX_ICON_MAKERS_H_
#define MINIBAR_GFX_ICON_MAKERS_H_

#include <stdbool.h>

#include <gfx/mask.h>

/// @brief Visual style of an icon.
typedef enum {
  ICON_STYLE_ACTIVE,       ///< Fully active (bright, no slash).
  ICON_STYLE_OFF,          ///< Present but turned off (dimmed, no slash).
  ICON_STYLE_DISCONNECTED  ///< On but not connected (bright, with a slash).
} icon_style_t;

/// @brief Make a network icon.
/// @param width Width of the icon (pixels).
/// @param height Height of the icon (pixels).
/// @param style Icon style.
/// @returns an icon (or NULL on failure).
mask_t* make_network_icon(int width, int height, icon_style_t style);

/// @brief Make a Wifi icon.
/// @param width Width of the icon (pixels).
/// @param height Height of the icon (pixels).
/// @param num_bars Number of bars (0-3).
/// @param style Icon style.
/// @returns an icon (or NULL on failure).
mask_t* make_wifi_icon(int width, int height, int num_bars, icon_style_t style);

/// @brief Make a power icon.
/// @param width Width of the icon (pixels).
/// @param height Height of the icon (pixels).
/// @returns an icon (or NULL on failure).
mask_t* make_power_icon(int width, int height);

/// @brief Make a restart icon (a clockwise circular arrow).
/// @param width Width of the icon (pixels).
/// @param height Height of the icon (pixels).
/// @returns an icon (or NULL on failure).
mask_t* make_restart_icon(int width, int height);

/// @brief Make a suspend icon (a circle with a pause symbol).
/// @param width Width of the icon (pixels).
/// @param height Height of the icon (pixels).
/// @returns an icon (or NULL on failure).
mask_t* make_suspend_icon(int width, int height);

/// @brief Make a disc icon.
/// @param width Width of the icon (pixels).
/// @param height Height of the icon (pixels).
/// @param cx Center x (pixels).
/// @param cy Center y (pixels).
/// @param r Radius (pixels).
/// @returns an icon (or NULL on failure).
mask_t* make_disc_icon(int width, int height, int cx, int cy, float r);

/// @brief Make an "m" icon.
/// @param width Width of the icon (pixels).
/// @param height Height of the icon (pixels).
/// @returns an icon (or NULL on failure).
mask_t* make_m_icon(int width, int height);

/// @brief Make a blank icon (fully transparent).
/// @param width Width of the icon (pixels).
/// @param height Height of the icon (pixels).
/// @returns an icon (or NULL on failure).
mask_t* make_blank_icon(int width, int height);

/// @brief Make an on/off toggle icon.
/// @param width Width of the icon (pixels).
/// @param height Height of the icon (pixels).
/// @param on Set this to true if the toggle should be active.
/// @returns an icon (or NULL on failure).
mask_t* make_onoff_icon(int width, int height, bool on);

/// @brief Make a check mark icon.
/// @param width Width of the icon (pixels).
/// @param height Height of the icon (pixels).
/// @returns an icon (or NULL on failure).
mask_t* make_check_icon(int width, int height);

/// @brief Create an icon for a menu item that opens a submenu.
///
/// The icon is a chevron that points to the right.
/// @param width Width of the icon in pixels.
/// @param height Height of the icon in pixels.
/// @returns a new mask, or NULL on failure.
mask_t* make_submenu_icon(int width, int height);

/// @brief Make a search (looking glass) icon.
/// @param width Width of the icon (pixels).
/// @param height Height of the icon (pixels).
/// @returns an icon (or NULL on failure).
mask_t* make_search_icon(int width, int height);

/// @brief Make a lock (padlock) icon.
/// @param width Width of the icon (pixels).
/// @param height Height of the icon (pixels).
/// @returns an icon (or NULL on failure).
mask_t* make_lock_icon(int width, int height);

/// @brief Make a bell icon (for notifications).
/// @param width Width of the icon (pixels).
/// @param height Height of the icon (pixels).
/// @param style Icon style (e.g. ICON_STYLE_OFF while "do not disturb" is on).
/// @returns an icon (or NULL on failure).
mask_t* make_bell_icon(int width, int height, icon_style_t style);

/// @brief Make a microphone (audio input) icon.
/// @param width Width of the icon (pixels).
/// @param height Height of the icon (pixels).
/// @param style Icon style. Use @c ICON_STYLE_OFF to show a muted (dimmed) microphone.
/// @returns an icon (or NULL on failure).
mask_t* make_microphone_icon(int width, int height, icon_style_t style);

/// @brief Make a speaker (audio volume) icon.
/// @param width Width of the icon (pixels). For best results this should be slightly larger than
/// the height (e.g. 4:3), which leaves room for the sound waves.
/// @param height Height of the icon (pixels).
/// @param num_waves Number of sound waves (0-3).
/// @param style Icon style. Use @c ICON_STYLE_OFF to show a muted (dimmed) speaker.
/// @returns an icon (or NULL on failure).
mask_t* make_speaker_icon(int width, int height, int num_waves, icon_style_t style);

/// @brief Make a brightness (sun) icon.
///
/// The icon is a circle with eight rays radiating outwards. Level 0 has an empty (outlined) circle,
/// level 1 has the left half of the circle filled, and level 2 has a fully filled circle. The
/// levels map to the brightness percentage of the widget (see the brightness widget).
/// @param width Width of the icon (pixels).
/// @param height Height of the icon (pixels).
/// @param level The brightness level (0-2).
/// @returns an icon (or NULL on failure).
mask_t* make_brightness_icon(int width, int height, int level);

/// @brief Make a bluetooth icon.
///
/// The icon is a stylized bind rune that consists of five strokes.
/// @param width Width of the icon (pixels).
/// @param height Height of the icon (pixels).
/// @param style Icon style. Use @c ICON_STYLE_OFF to show that bluetooth is turned off (a dimmed
/// rune).
/// @returns an icon (or NULL on failure).
mask_t* make_bluetooth_icon(int width, int height, icon_style_t style);

#endif  // MINIBAR_GFX_ICON_MAKERS_H_
