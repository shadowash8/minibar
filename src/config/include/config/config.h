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

#ifndef MINIBAR_CONFIG_H_
#define MINIBAR_CONFIG_H_

#include <stdbool.h>
#include <stdint.h>

#include <base/color.h>

/// @brief Screen edge that the bar is placed at.
enum bar_position_t {
  BAR_POSITION_TOP,     ///< At the top of the output.
  BAR_POSITION_BOTTOM,  ///< At the bottom of the output.
};

/// @brief Application configuration.
///
/// Every value is validated when the configuration is loaded: numbers are always within the range
/// that is documented for the key (see doc/config.md), and strings are never NULL. Users of the
/// configuration can rely on that and need not check the values again.
///
/// The fields are grouped by section rather than by size (there is only one instance).
///
/// @note The colors are premultiplied by alpha (see color_t), although the user gives them without
/// premultiplied alpha in the configuration file. They are converted when they are loaded.
// NOLINTNEXTLINE(clang-analyzer-optin.performance.Padding)
typedef struct config_s {
  const char* main_icon_theme;  ///< Icon themes in priority order ("main.icon_theme").
  const char* main_font;        ///< Font specification for the bar and the popups ("main.font").
  color_t main_color_shadow;    ///< Bar and popup shadow color ("main.color_shadow").

  int bar_height;                    ///< Bar height in pixels ("bar.height").
  enum bar_position_t bar_position;  ///< Bar placement ("bar.position").
  int bar_shadow_size;          ///< Size of the shadow that the bar casts, in pixels, 0 for none
                                ///< ("bar.shadow_size").
  color_t bar_color_bg_top;     ///< Background gradient top color ("bar.color_bg_top").
  color_t bar_color_bg_bottom;  ///< Background gradient bottom color ("bar.color_bg_bottom").
  color_t bar_color_fg;         ///< Foreground text color ("bar.color_fg").
  color_t bar_color_focus;      ///< Widget focus color ("bar.color_focus").

  int popup_scale;                ///< Popup scale in percent ("popup.scale").
  color_t popup_color_bg_top;     ///< Popup background gradient top ("popup.color_bg_top").
  color_t popup_color_bg_bottom;  ///< Popup background gradient bottom ("popup.color_bg_bottom").
  color_t popup_color_fg;         ///< Popup text color ("popup.color_fg").
  color_t popup_color_focus;      ///< Menu hover highlight color ("popup.color_focus").
  color_t popup_color_cover;      ///< Color of the popup cover ("popup.color_cover").
  int popup_corner_radius;        ///< Popup corner radius in pixels, 0 for square corners
                                  ///< ("popup.corner_radius").
  int popup_shadow_size;  ///< Popup shadow size in pixels, 0 for none ("popup.shadow_size").
  bool popup_detached;    ///< Float menus detached from the bar with rounded corners on all sides
                          ///< and padding from the bar and display edges ("popup.detached").

  const char* launch_icon;  ///< Custom launch widget icon name or file path ("launch.icon").
  const char* launch_menu;  ///< Launch menu definition ("launch.menu").

  bool workspace_enabled;  ///< Show the workspace indicator ("workspace.enabled").
  int workspace_scale;     ///< Indicator scale in percent ("workspace.scale").

  const char* clock_format;  ///< strftime format string for the clock ("clock.format").
  const char* clock_tool;    ///< Calendar tool command ("clock.tool").

  bool tray_enabled;  ///< Show the status notifier tray ("tray.enabled").

  bool notifications_enabled;            ///< Act as notification daemon ("notifications.enabled").
  color_t notifications_color_critical;  ///< Bell color for unread critical notifications
                                         ///< ("notifications.color_critical").
  bool notifications_show_banners;       ///< Show new notifications as banners
                                         ///< ("notifications.show_banners").
  int notifications_banner_timeout;      ///< Banner duration in seconds, 0 for no limit
                                         ///< ("notifications.banner_timeout").

  int brightness_step;           ///< Brightness step in percent ("brightness.step").
  bool brightness_show_percent;  ///< Show the brightness percentage ("brightness.show_percent").

  int audio_step;           ///< Volume step in percent ("audio.step").
  int audio_max_volume;     ///< Highest volume in percent ("audio.max_volume").
  bool audio_show_percent;  ///< Show the volume percentage ("audio.show_percent").
  bool audio_cue_enabled;   ///< Play a cue when the volume changes ("audio.cue_enabled").
  const char* audio_tool;   ///< Volume control tool command ("audio.tool").

  const char* bluetooth_tool;  ///< Bluetooth config tool command ("bluetooth.tool").

  color_t network_color_no_internet;  ///< Network connected but no internet color
                                      ///< ("network.color_no_internet").
  bool network_show_ssid;             ///< Show WiFi SSID ("network.show_ssid").
  const char* network_tool;           ///< Network config tool command ("network.tool").

  color_t battery_color_charging;  ///< Battery charging color ("battery.color_charging").
  color_t battery_color_low;       ///< Battery low color ("battery.color_low").
  bool battery_show_percent;       ///< Show battery charge percentage ("battery.show_percent").

  const char* session_lock_tool;  ///< Screen lock tool command ("session.lock_tool").

  int launcher_visible_rows;  ///< Launcher number of visible rows ("launcher.visible_rows").
  int launcher_max_results;   ///< Launcher max number of search results ("launcher.max_results").
  int launcher_icon_scale;    ///< Launcher icon size in percent of the default icon size
                              ///< ("launcher.icon_scale").
  int launcher_recent_apps;   ///< Launcher number of recently used app icons
                              ///< ("launcher.recent_apps").

  bool polkit_enabled;  ///< Act as polkit authentication agent ("polkit.enabled").

  bool osd_enabled;  ///< Show the on-screen display ("osd.enabled").

  struct {
    int fd;          ///< inotify event queue file descriptor for the user config dir. Stays
                     ///< the same when the configuration is reloaded.
    int wd;          ///< inotify watch descriptor for the user config dir.
    char* filename;  ///< Basename of the user config file (for event filtering).
  } watch;
} config_t;

/// @brief Load configuration from a file.
/// @returns A pointer to the loaded configuration, or NULL on failure.
config_t* config_load(void);

/// @brief Destroy a configuration object and frees all associated resources.
/// @param self The configuration to destroy.
void config_destroy(config_t* self);

/// @brief Check for pending inotify events on the watched config directory.
/// @param self The configuration to inspect.
/// @returns true if an event affecting the user config file was observed. The event queue is
/// drained.
bool config_watch_triggered(config_t* self);

/// @brief Reload the configuration in-place.
/// @param self The configuration to reload.
void config_reload(config_t* self);

#endif  // MINIBAR_CONFIG_H_
