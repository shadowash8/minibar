//-------------------------------------------------------------------------------------------------
// Copyright (c) 2020-2025 Daniel Eklöf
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

#include <assert.h>
#include <errno.h>
#include <getopt.h>
#include <libintl.h>
#include <linux/input.h>
#include <locale.h>
#include <poll.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/signalfd.h>
#include <unistd.h>
#include <viewporter.h>
#include <wayland-client.h>
#include <wayland-cursor.h>
#include <wlr-layer-shell-unstable-v1.h>
#include <wlr-output-management-unstable-v1.h>

#include <alpha-modifier-v1.h>
#include <app/output.h>
#include <bar/bar.h>
#include <base/deferred.h>
#include <base/fd_watch.h>
#include <base/i18n.h>
#include <base/job.h>
#include <base/time_utils.h>
#include <base/wake.h>
#include <config/config.h>
#include <fractional-scale-v1.h>
#include <input/events.h>
#include <input/key_repeat.h>
#include <input/keyboard.h>
#include <system/ipc.h>
#include <system/workspace.h>
#include <text/text_renderer.h>
#include <ui/control.h>
#include <ui/widget.h>
#include <version.h>

#ifdef HAS_DBUS
#include <notify/notify_server.h>
#include <polkit/polkit_agent.h>
#endif

#define LOG_MODULE "minibar"
#define LOG_ENABLE_DBG 0
#include <base/log.h>

// Top-level globals.
static config_t* s_cfg;
static struct wl_display* s_display;
static struct wl_registry* s_registry;
static struct wl_compositor* s_compositor;
static struct wl_shm* s_shm;
static struct wp_viewporter* s_viewporter;
static struct wp_fractional_scale_manager_v1* s_fractional_scale_mgr;
static struct wp_alpha_modifier_v1* s_alpha_modifier;
static struct zwlr_layer_shell_v1* s_layer_shell;
static output_manager_t* s_output_mgr;
static struct wl_seat* s_seat;
static struct wl_pointer* s_pointer;
static struct wl_keyboard* s_keyboard;
static keyboard_t* s_input;
static key_repeat_t* s_key_repeat;
static struct wl_cursor_theme* s_cursor_theme;
static struct wl_cursor* s_default_cursor;
static struct wl_surface* s_cursor_surface;

static bool s_have_argb8888 = false;

static double s_last_mouse_x = 0.0;
static double s_last_mouse_y = 0.0;

// True while the pointer is over a cover surface (shown behind popups).
static bool s_pointer_on_cover;

// Surface currently holding keyboard focus (i.e. a menu/dialog/launcher surface with keyboard
// grab). Only compared, never dereferenced: it may be stale if the surface was destroyed.
static struct wl_surface* s_keyboard_surface;

// Surface that had keyboard focus when the currently repeating key was pressed.
static struct wl_surface* s_repeat_surface;

// Let the compositor process pending UI changes before deferred work with external side effects
// (e.g. launching a program) is run.
static void deferred_barrier(void* context) {
  struct wl_display* display = context;
  if (wl_display_roundtrip(display) < 0) {
    LOG_ERRNO("failed to process pending Wayland requests");
  }
}

//-------------------------------------------------------------------------------------------------
// Polkit authentication agent.
//-------------------------------------------------------------------------------------------------

#ifdef HAS_DBUS
static polkit_agent_t* s_polkit_agent;

// The bar that shows the authentication dialog, or NULL if no authentication dialog is open.
static bar_t* s_polkit_bar;

static void polkit_dialog_callback(void* user_data, const char* text) {
  (void)user_data;
  if (text == NULL) {
    // The dialog was cancelled or destroyed (e.g. by the user, or because the output was
    // removed), so it must not be closed again.
    s_polkit_bar = NULL;
    polkit_agent_cancel(s_polkit_agent);
    return;
  }
  polkit_agent_respond(s_polkit_agent, text);
}

static bool polkit_show(void* user_data, const char* message, const char* username) {
  (void)user_data;
  // Prefer the bar that the user interacts with, and fall back to the primary output's bar.
  bar_t* bar = output_manager_active_bar(s_output_mgr);
  if (bar == NULL) {
    bar = output_get_bar(output_manager_primary(s_output_mgr));
  }
  if (bar == NULL ||
      !bar_open_password_dialog(bar, message, username, &polkit_dialog_callback, NULL)) {
    return false;
  }
  s_polkit_bar = bar;
  keyboard_reset_compose(s_input);
  return true;
}

static void polkit_prompt(void* user_data, const char* prompt, bool echo) {
  (void)user_data;
  bar_dialog_set_prompt(s_polkit_bar, prompt, echo);
}

static void polkit_status(void* user_data, const char* text, bool is_error) {
  (void)user_data;
  bar_dialog_set_status(s_polkit_bar, text, is_error);
}

static void polkit_close(void* user_data) {
  (void)user_data;
  bar_t* bar = s_polkit_bar;
  s_polkit_bar = NULL;
  bar_close_dialog(bar);
}

static void polkit_agent_start(void) {
  if (!s_cfg->polkit_enabled) {
    return;
  }
  static const polkit_agent_callbacks_t callbacks = {
      .show = &polkit_show,
      .prompt = &polkit_prompt,
      .status = &polkit_status,
      .close = &polkit_close,
  };
  s_polkit_agent = polkit_agent_create(&callbacks, NULL);
}

static void polkit_agent_stop(void) {
  polkit_agent_t* agent = s_polkit_agent;
  s_polkit_agent = NULL;
  s_polkit_bar = NULL;
  polkit_agent_destroy(agent);
}
#endif

//-------------------------------------------------------------------------------------------------
// Desktop notifications.
//-------------------------------------------------------------------------------------------------

#ifdef HAS_DBUS
// The notification server (its store is shown by the bars), or NULL if notifications are
// disabled or unavailable.
static notify_server_t* s_notify_server;
#endif

static void shm_format(void* data, struct wl_shm* wl_shm, uint32_t format) {
  (void)data;
  (void)wl_shm;
  if (format == WL_SHM_FORMAT_ARGB8888) {
    s_have_argb8888 = true;
  }
}

static const struct wl_shm_listener shm_listener = {
    .format = &shm_format,
};

// Get the bar owning the keyboard-focused surface, or NULL if that surface is gone.
static bar_t* keyboard_bar(void) {
  return s_keyboard_surface != NULL
             ? output_manager_bar_for_surface(s_output_mgr, s_keyboard_surface)
             : NULL;
}

static bar_t* get_active_bar(void) {
  return output_manager_active_bar(s_output_mgr);
}

static void pointer_handle_enter(void* data,
                                 struct wl_pointer* pointer,
                                 uint32_t serial,
                                 struct wl_surface* surface,
                                 wl_fixed_t sx,
                                 wl_fixed_t sy) {
  (void)data;

  LOG_DBG("pointer enter: %.1f, %.1f", wl_fixed_to_double(sx), wl_fixed_to_double(sy));

  s_pointer_on_cover = output_manager_is_cover_surface(s_output_mgr, surface);

  // Set the cursor to the default one (otherwise we inherit whatever cursor was active when the
  // pointer entered our surface).
  if (s_default_cursor != NULL) {
    struct wl_cursor_image* img = s_default_cursor->images[0];
    wl_surface_attach(s_cursor_surface, wl_cursor_image_get_buffer(img), 0, 0);
    wl_surface_damage_buffer(s_cursor_surface, 0, 0, (int32_t)img->width, (int32_t)img->height);
    wl_surface_commit(s_cursor_surface);
    wl_pointer_set_cursor(
        pointer, serial, s_cursor_surface, (int32_t)img->hotspot_x, (int32_t)img->hotspot_y);
  }

  // Entered a bar surface.
  output_t* output = output_manager_output_for_surface(s_output_mgr, surface);
  if (output != NULL) {
    output_manager_set_focused(s_output_mgr, output);
    s_last_mouse_x = wl_fixed_to_double(sx);
    s_last_mouse_y = wl_fixed_to_double(sy);
    bar_t* bar = output_get_bar(output);
    if (bar != NULL) {
      bar_pointer_enter(bar);
      bar_pointer_move(bar, s_last_mouse_x, s_last_mouse_y);
    }
    return;
  }

  // Entered an overlay surface (menu, dialog, launcher or notification banner).
  bar_t* bar = output_manager_bar_for_surface(s_output_mgr, surface);
  if (bar == NULL) {
    return;
  }

  s_last_mouse_x = wl_fixed_to_double(sx);
  s_last_mouse_y = wl_fixed_to_double(sy);

  if (bar_has_menu(bar) && surface == bar_menu_surface(bar)) {
    bar_menu_set_focused(bar, true);
    bar_menu_pointer_enter(bar, s_last_mouse_x, s_last_mouse_y);
  } else if (bar_has_dialog(bar) && surface == bar_dialog_surface(bar)) {
    bar_dialog_set_focused(bar, true);
    bar_dialog_pointer_enter(bar, s_last_mouse_x, s_last_mouse_y);
  } else if (bar_has_launcher(bar) && surface == bar_launcher_surface(bar)) {
    bar_launcher_set_focused(bar, true);
    bar_launcher_pointer_enter(bar, s_last_mouse_x, s_last_mouse_y);
  } else if (bar_banners_own_surface(bar, surface)) {
    bar_banners_pointer_enter(bar, surface, s_last_mouse_x, s_last_mouse_y);
  }
}

static void pointer_handle_leave(void* data,
                                 struct wl_pointer* pointer,
                                 uint32_t serial,
                                 struct wl_surface* surface) {
  (void)data;
  (void)pointer;
  (void)serial;

  LOG_DBG("pointer leave");

  s_pointer_on_cover = false;

  // Check if leaving a bar surface.
  output_t* focused = output_manager_focused(s_output_mgr);
  if (focused != NULL) {
    bar_t* bar = output_get_bar(focused);
    if (bar != NULL) {
      bar_pointer_leave(bar);
    }
    output_manager_set_focused(s_output_mgr, NULL);
  }

  bar_t* bar = output_manager_bar_for_surface(s_output_mgr, surface);
  if (bar == NULL) {
    return;
  }

  // Leaving the menu surface only clears focus; it does not close the menu.
  if (bar_has_menu(bar) && bar_menu_is_focused(bar)) {
    bar_menu_pointer_leave(bar);
  }
  // Leaving the dialog surface — tell the dialog that it lost focus.
  else if (bar_has_dialog(bar) && bar_dialog_is_focused(bar)) {
    bar_dialog_pointer_leave(bar);
  }
  // Leaving the launcher surface only clears focus; it does not close the launcher.
  else if (bar_has_launcher(bar) && bar_launcher_is_focused(bar)) {
    bar_launcher_pointer_leave(bar);
  }
  // Leaving a notification banner.
  else if (bar_banners_have_pointer(bar)) {
    bar_banners_pointer_leave(bar);
  }
}

static void pointer_handle_motion(void* data,
                                  struct wl_pointer* pointer,
                                  uint32_t time,
                                  wl_fixed_t sx,
                                  wl_fixed_t sy) {
  (void)data;
  (void)pointer;
  (void)time;

  LOG_DBG("pointer motion: %.1f, %.1f", wl_fixed_to_double(sx), wl_fixed_to_double(sy));

  s_last_mouse_x = wl_fixed_to_double(sx);
  s_last_mouse_y = wl_fixed_to_double(sy);

  bar_t* bar = get_active_bar();
  if (bar == NULL) {
    return;
  }

  if (bar_launcher_is_focused(bar)) {
    bar_launcher_pointer_move(bar, s_last_mouse_x, s_last_mouse_y);
  } else if (bar_menu_is_focused(bar)) {
    bar_menu_pointer_move(bar, s_last_mouse_x, s_last_mouse_y);
  } else if (bar_dialog_is_focused(bar)) {
    bar_dialog_pointer_move(bar, s_last_mouse_x, s_last_mouse_y);
  } else if (bar_banners_have_pointer(bar)) {
    bar_banners_pointer_move(bar, s_last_mouse_x, s_last_mouse_y);
  } else {
    bar_pointer_move(bar, s_last_mouse_x, s_last_mouse_y);
  }
}

static void pointer_handle_button(void* data,
                                  struct wl_pointer* pointer,
                                  uint32_t serial,
                                  uint32_t time,
                                  uint32_t button,
                                  uint32_t state) {
  (void)data;
  (void)pointer;
  (void)serial;
  (void)time;

  LOG_DBG("pointer button: %d -> %d", button, state);

  enum mouse_button_t button_id = MOUSE_BTN_LEFT;
  if (button == BTN_LEFT) {
    button_id = MOUSE_BTN_LEFT;
  } else if (button == BTN_RIGHT) {
    button_id = MOUSE_BTN_RIGHT;
  } else if (button == BTN_MIDDLE) {
    button_id = MOUSE_BTN_MIDDLE;
  } else {
    button_id = MOUSE_BTN_OTHER;
  }
  const bool press = (state == WL_POINTER_BUTTON_STATE_PRESSED);

  // The cover belongs to the popup of the (only) bar, on the primary output.
  bar_t* bar =
      s_pointer_on_cover ? output_get_bar(output_manager_primary(s_output_mgr)) : get_active_bar();
  if (bar == NULL) {
    return;
  }

  const bool had_launcher = bar_has_launcher(bar);

  if (s_pointer_on_cover) {
    // A click on the cover (i.e. outside of the popup) closes the popup that is shown above it,
    // unless it is a modal dialog (e.g. an authentication dialog).
    if (press && !bar_dialog_is_modal(bar)) {
      bar_close_popups(bar);
    }
  } else if (bar_has_launcher(bar) && bar_launcher_is_focused(bar)) {
    // The launcher was clicked. Launch the clicked result and close on press.
    if (press) {
      if (bar_launcher_pointer_click(bar, button_id, press)) {
        bar_close_launcher(bar);
      }
    }
  } else if (bar_has_menu(bar) && bar_menu_is_focused(bar)) {
    // The menu was clicked. Dispatch the action and close the menu unless the activated item
    // opted to keep it open (e.g. WiFi toggles).
    if (bar_menu_pointer_click(bar, button_id, press) == MENU_ACTIVATION_CLOSE) {
      bar_close_menu(bar);
    }
  } else if (bar_has_dialog(bar) && bar_dialog_is_focused(bar)) {
    // The dialog was clicked. Dispatch the response and close on press
    // (only when a button was clicked, not when clicking the background).
    if (press) {
      if (bar_dialog_pointer_click(bar)) {
        bar_close_dialog(bar);
      }
    }
  } else if (bar_banners_have_pointer(bar)) {
    // A notification banner was clicked.
    bar_banners_pointer_click(bar, button_id, press);
  } else {
    // Widget click actions, menu management and open/close behavior are handled by the bar.
    bar_pointer_click(bar, button_id, press);
  }

  if (had_launcher && !bar_has_launcher(bar)) {
    keyboard_reset_compose(s_input);
  }
}

//-------------------------------------------------------------------------------------------------
// Scrolling.
//
// Vertical scroll events are accumulated until the end of the pointer frame, and then forwarded to
// the bar as a number of discrete steps. Mouse wheels report discrete steps directly, while e.g.
// touchpads only report a continuous axis value, which is converted to steps.
//-------------------------------------------------------------------------------------------------

// Continuous axis value that corresponds to one scroll step (one mouse wheel click).
#define SCROLL_STEP_VALUE 15.0

static int s_scroll_discrete = 0;  // Accumulated discrete steps in the current frame.
static bool s_scroll_has_discrete = false;
static double s_scroll_value = 0.0;  // Accumulated continuous axis value (across frames).

static void pointer_handle_axis(void* data,
                                struct wl_pointer* pointer,
                                uint32_t time,
                                uint32_t axis,
                                wl_fixed_t value) {
  (void)data;
  (void)pointer;
  (void)time;

  if (axis == WL_POINTER_AXIS_VERTICAL_SCROLL) {
    s_scroll_value += wl_fixed_to_double(value);
  }
}

static void pointer_handle_frame(void* data, struct wl_pointer* pointer) {
  (void)data;
  (void)pointer;

  // Determine the number of scroll steps in this frame (positive = down, as in Wayland).
  int steps = 0;
  if (s_scroll_has_discrete) {
    steps = s_scroll_discrete;
    s_scroll_value = 0.0;
  } else {
    steps = (int)(s_scroll_value / SCROLL_STEP_VALUE);
    s_scroll_value -= (double)steps * SCROLL_STEP_VALUE;
  }
  s_scroll_discrete = 0;
  s_scroll_has_discrete = false;
  if (steps == 0) {
    return;
  }

  // The bar, the menu and the launcher handle scrolling (not dialogs, notification banners or the
  // cover).
  bar_t* bar = get_active_bar();
  if (bar == NULL || s_pointer_on_cover || bar_dialog_is_focused(bar) ||
      bar_banners_have_pointer(bar)) {
    return;
  }
  if (bar_launcher_is_focused(bar)) {
    bar_launcher_pointer_scroll(bar, -steps);
  } else if (bar_menu_is_focused(bar)) {
    bar_menu_pointer_scroll(bar, -steps);
  } else {
    bar_pointer_scroll(bar, s_last_mouse_x, -steps);
  }
}

static void pointer_handle_axis_source(void* data,
                                       struct wl_pointer* pointer,
                                       uint32_t axis_source) {
  (void)data;
  (void)pointer;
  (void)axis_source;
}

static void pointer_handle_axis_stop(void* data,
                                     struct wl_pointer* pointer,
                                     uint32_t time,
                                     uint32_t axis) {
  (void)data;
  (void)pointer;
  (void)time;

  // The scroll gesture ended: drop any remaining fraction of a step.
  if (axis == WL_POINTER_AXIS_VERTICAL_SCROLL) {
    s_scroll_value = 0.0;
  }
}

static void pointer_handle_axis_discrete(void* data,
                                         struct wl_pointer* pointer,
                                         uint32_t axis,
                                         int32_t discrete) {
  (void)data;
  (void)pointer;

  if (axis == WL_POINTER_AXIS_VERTICAL_SCROLL) {
    s_scroll_discrete += discrete;
    s_scroll_has_discrete = true;
  }
}

static void pointer_handle_axis_value120(void* data,
                                         struct wl_pointer* pointer,
                                         uint32_t axis,
                                         int32_t value120) {
  (void)data;
  (void)pointer;
  (void)axis;
  (void)value120;
}

/* axis_relative_direction may be an uint32_t direction argument in some versions */
static void pointer_handle_axis_relative_direction(void* data,
                                                   struct wl_pointer* pointer,
                                                   uint32_t axis,
                                                   uint32_t direction) {
  (void)data;
  (void)pointer;
  (void)axis;
  (void)direction;
}

static const struct wl_pointer_listener pointer_listener = {
    .enter = &pointer_handle_enter,
    .leave = &pointer_handle_leave,
    .motion = &pointer_handle_motion,
    .button = &pointer_handle_button,
    .axis = &pointer_handle_axis,
    .axis_discrete = &pointer_handle_axis_discrete,
    .axis_relative_direction = &pointer_handle_axis_relative_direction,
    .axis_source = &pointer_handle_axis_source,
    .axis_stop = &pointer_handle_axis_stop,
    .axis_value120 = &pointer_handle_axis_value120,
    .frame = &pointer_handle_frame,
};

static void keyboard_handle_keymap(void* data,
                                   struct wl_keyboard* keyboard,
                                   uint32_t format,
                                   int32_t fd,
                                   uint32_t size) {
  (void)data;
  (void)keyboard;

  if (format != WL_KEYBOARD_KEYMAP_FORMAT_XKB_V1) {
    if (fd >= 0) {
      close(fd);
    }
    return;
  }

  key_repeat_stop(s_key_repeat);
  keyboard_install_keymap(s_input, fd, size);
}

static void keyboard_handle_enter(void* data,
                                  struct wl_keyboard* keyboard,
                                  uint32_t serial,
                                  struct wl_surface* surface,
                                  struct wl_array* keys) {
  (void)data;
  (void)keyboard;
  (void)serial;
  (void)keys;

  key_repeat_stop(s_key_repeat);
  keyboard_reset_compose(s_input);
  s_keyboard_surface = surface;
  LOG_DBG("keyboard enter");
}

static void keyboard_handle_leave(void* data,
                                  struct wl_keyboard* keyboard,
                                  uint32_t serial,
                                  struct wl_surface* surface) {
  (void)data;
  (void)keyboard;
  (void)serial;

  key_repeat_stop(s_key_repeat);
  keyboard_reset_compose(s_input);

  // Only clear if the surface losing focus is still the focused one. When a dialog opens, the
  // focus may already have moved on (leave for the closed menu can arrive after the dialog's
  // enter), and we must not clear the newly acquired focus. The surface is NULL if we have already
  // destroyed it.
  if (surface != NULL && surface == s_keyboard_surface) {
    s_keyboard_surface = NULL;
  }
  LOG_DBG("keyboard leave");
}

// Dispatch a key event to the bar. If the event closed the launcher, cancel any pending compose
// sequence so it cannot leak into the next launcher session.
static void dispatch_key_event(bar_t* bar, const key_event_t* event) {
  const bool had_launcher = bar_has_launcher(bar);
  bar_key(bar, event);
  if (had_launcher && !bar_has_launcher(bar)) {
    keyboard_reset_compose(s_input);
  }
}

static void keyboard_handle_key(void* data,
                                struct wl_keyboard* keyboard,
                                uint32_t serial,
                                uint32_t time,
                                uint32_t key,
                                uint32_t state) {
  (void)data;
  (void)keyboard;
  (void)serial;
  (void)time;

  if (state != WL_KEYBOARD_KEY_STATE_PRESSED) {
    key_repeat_release(s_key_repeat, key);
    return;
  }

  // A new repeatable key press replaces any currently repeating key. Non-repeating keys (e.g.
  // modifiers) leave the current repeat running.
  const bool repeats = keyboard_key_repeats(s_input, key);
  if (repeats) {
    key_repeat_stop(s_key_repeat);
  }

  key_event_t event;
  const enum key_result_t result = keyboard_translate_key(s_input, key, &event);
  if (result == KEY_RESULT_NONE) {
    LOG_DBG("unhandled key: %u", key);
    return;
  }
  if (result == KEY_RESULT_CONSUMED) {
    return;
  }

  bar_t* focus_bar = keyboard_bar();
  bar_t* bar = focus_bar != NULL ? focus_bar : get_active_bar();
  if (bar == NULL) {
    return;
  }

  // Only repeat keys that are sent to a focused minibar surface, and never repeat Enter or Escape
  // (to avoid unintended repeated activation/close actions).
  if (repeats && focus_bar != NULL && event.key != KEY_CODE_ENTER && event.key != KEY_CODE_ESCAPE) {
    s_repeat_surface = s_keyboard_surface;
    key_repeat_start(s_key_repeat, key);
  }

  dispatch_key_event(bar, &event);
}

static void handle_key_repeat(void) {
  uint32_t key = 0;
  if (!key_repeat_dispatch(s_key_repeat, &key)) {
    return;
  }

  // Cancel the repeat if the keyboard focus moved, or if the surface that received the initial key
  // press has been destroyed.
  bar_t* bar = s_repeat_surface == s_keyboard_surface ? keyboard_bar() : NULL;
  if (bar == NULL) {
    key_repeat_stop(s_key_repeat);
    return;
  }

  // Translate the key again, so that the current modifiers and layout are respected.
  key_event_t event;
  const enum key_result_t result = keyboard_translate_key(s_input, key, &event);
  if (result != KEY_RESULT_EVENT || event.key == KEY_CODE_ENTER || event.key == KEY_CODE_ESCAPE) {
    key_repeat_stop(s_key_repeat);
    return;
  }

  dispatch_key_event(bar, &event);
}

static void keyboard_handle_modifiers(void* data,
                                      struct wl_keyboard* keyboard,
                                      uint32_t serial,
                                      uint32_t mods_depressed,
                                      uint32_t mods_latched,
                                      uint32_t mods_locked,
                                      uint32_t group) {
  (void)data;
  (void)keyboard;
  (void)serial;

  keyboard_update_modifiers(s_input, mods_depressed, mods_latched, mods_locked, group);
}

static void keyboard_handle_repeat_info(void* data,
                                        struct wl_keyboard* keyboard,
                                        int32_t rate,
                                        int32_t delay) {
  (void)data;
  (void)keyboard;

  key_repeat_set_info(s_key_repeat, rate, delay);
}

static const struct wl_keyboard_listener keyboard_listener = {
    .keymap = &keyboard_handle_keymap,
    .enter = &keyboard_handle_enter,
    .leave = &keyboard_handle_leave,
    .key = &keyboard_handle_key,
    .modifiers = &keyboard_handle_modifiers,
    .repeat_info = &keyboard_handle_repeat_info,
};

// Note: The compositor may send the capabilities event several times (e.g. whenever an input
// device is added or removed), so only create pointer/keyboard objects that do not already exist.
// Otherwise every input event would be received once per object.
static void seat_handle_capabilities(void* data, struct wl_seat* seat, uint32_t caps) {
  if (caps & WL_SEAT_CAPABILITY_POINTER) {
    if (s_pointer == NULL) {
      s_pointer = wl_seat_get_pointer(seat);
      wl_pointer_add_listener(s_pointer, &pointer_listener, data);
    }
  } else if (s_pointer != NULL) {
    wl_pointer_release(s_pointer);
    s_pointer = NULL;
    s_pointer_on_cover = false;
  }

  if (caps & WL_SEAT_CAPABILITY_KEYBOARD) {
    if (s_keyboard == NULL) {
      s_keyboard = wl_seat_get_keyboard(seat);
      wl_keyboard_add_listener(s_keyboard, &keyboard_listener, data);
    }
  } else if (s_keyboard != NULL) {
    key_repeat_stop(s_key_repeat);
    keyboard_reset_compose(s_input);
    wl_keyboard_release(s_keyboard);
    s_keyboard = NULL;
    s_keyboard_surface = NULL;
    s_repeat_surface = NULL;
  }
}

static void seat_handle_name(void* data, struct wl_seat* seat, const char* name) {
  (void)data;
  (void)seat;
  LOG_INFO("seat name: %s", name);
}

static const struct wl_seat_listener seat_listener = {
    .capabilities = &seat_handle_capabilities,
    .name = &seat_handle_name,
};

static bool verify_iface_version(const char* iface, uint32_t version, uint32_t wanted) {
  if (version >= wanted) {
    return true;
  }

  LOG_ERR(
      "%s: need interface version %u, but compositor only implements %u", iface, wanted, version);
  return false;
}

static void handle_global(void* data,
                          struct wl_registry* registry,
                          uint32_t name,
                          const char* interface,
                          uint32_t version) {
  (void)data;
  workspace_handle_global(registry, name, interface, version);
  if (strcmp(interface, wp_alpha_modifier_v1_interface.name) == 0) {
    const uint32_t required = 1;
    if (!verify_iface_version(interface, version, required)) {
      return;
    }

    s_alpha_modifier = wl_registry_bind(registry, name, &wp_alpha_modifier_v1_interface, required);
    output_manager_set_alpha_modifier(s_output_mgr, s_alpha_modifier);
  } else if (strcmp(interface, wl_compositor_interface.name) == 0) {
    const uint32_t required = 4;
    if (!verify_iface_version(interface, version, required)) {
      return;
    }

    s_compositor = wl_registry_bind(registry, name, &wl_compositor_interface, required);
    output_manager_set_globals(s_output_mgr, s_compositor, NULL, NULL);
  }

  else if (strcmp(interface, wl_shm_interface.name) == 0) {
    const uint32_t required = 1;
    if (!verify_iface_version(interface, version, required)) {
      return;
    }

    s_shm = wl_registry_bind(registry, name, &wl_shm_interface, required);
    wl_shm_add_listener(s_shm, &shm_listener, NULL);
    output_manager_set_globals(s_output_mgr, NULL, NULL, s_shm);
  }

  else if (strcmp(interface, wp_viewporter_interface.name) == 0) {
    const uint32_t required = 1;
    if (!verify_iface_version(interface, version, required)) {
      return;
    }

    s_viewporter = wl_registry_bind(registry, name, &wp_viewporter_interface, required);
    output_manager_set_viewporter(s_output_mgr, s_viewporter);
  }

  else if (strcmp(interface, wp_fractional_scale_manager_v1_interface.name) == 0) {
    const uint32_t required = 1;
    if (!verify_iface_version(interface, version, required)) {
      return;
    }

    s_fractional_scale_mgr =
        wl_registry_bind(registry, name, &wp_fractional_scale_manager_v1_interface, required);
    output_manager_set_fractional_scale_manager(s_output_mgr, s_fractional_scale_mgr);
  }

  else if (strcmp(interface, wl_output_interface.name) == 0) {
    const uint32_t required = 4;

    if (!verify_iface_version(interface, version, 3)) {
      return;
    }

    struct wl_output* wl_output = wl_registry_bind(registry, name, &wl_output_interface, required);
    output_manager_handle_output(s_output_mgr, wl_output, name);
  }

  else if (strcmp(interface, zwlr_layer_shell_v1_interface.name) == 0) {
    const uint32_t required = 2;
    if (!verify_iface_version(interface, version, required)) {
      return;
    }

    s_layer_shell = wl_registry_bind(registry, name, &zwlr_layer_shell_v1_interface, required);
    output_manager_set_globals(s_output_mgr, NULL, s_layer_shell, NULL);
  }

  else if (strcmp(interface, zwlr_output_manager_v1_interface.name) == 0) {
    const uint32_t required = 2;
    if (!verify_iface_version(interface, version, required)) {
      return;
    }

    struct zwlr_output_manager_v1* manager =
        wl_registry_bind(registry, name, &zwlr_output_manager_v1_interface, required);
    output_manager_handle_output_manager(s_output_mgr, manager);
  }

  else if (strcmp(interface, wl_seat_interface.name) == 0) {
    const uint32_t required = 5;
    if (!verify_iface_version(interface, version, required)) {
      return;
    }

    s_seat = wl_registry_bind(registry, name, &wl_seat_interface, required);
    wl_seat_add_listener(s_seat, &seat_listener, NULL);
  }
}

static void handle_global_remove(void* data, struct wl_registry* registry, uint32_t name) {
  (void)data;
  (void)registry;
  workspace_handle_global_remove(name);
  output_manager_handle_output_remove(s_output_mgr, name);
}

static const struct wl_registry_listener registry_listener = {
    .global = &handle_global,
    .global_remove = &handle_global_remove,
};

static void reconfigure_all_outputs(void) {
  // Reconfiguring closes any open launcher, so discard any pending compose sequence.
  keyboard_reset_compose(s_input);
  output_manager_reconfigure_all(s_output_mgr);
}

// True if the authentication dialog of the polkit agent is open.
static bool polkit_dialog_active(void) {
#ifdef HAS_DBUS
  return s_polkit_bar != NULL;
#else
  return false;
#endif
}

// Reload the config and reconfigure the bar(s).
static void reload_config(const char* reason) {
  LOG_INFO("reconfiguring: %s", reason);
  config_reload(s_cfg);

  // Drop cached font lookups, so that newly installed fonts are found.
  text_renderer_deinit();

  reconfigure_all_outputs();
}

// Command line options without a short option.
enum {
  OPT_VOLUME = 0x100,
  OPT_MIC,
  OPT_BRIGHTNESS,
};

// UI items that can be toggled with --toggle and the "toggle:<item>" IPC command.
static const struct {
  const char* name;
  enum bar_item_t item;
} s_ui_items[] = {
    {"launch-menu", BAR_ITEM_LAUNCH_MENU},
    {"clock-menu", BAR_ITEM_CLOCK_MENU},
    {"notify-menu", BAR_ITEM_NOTIFY_MENU},
    {"brightness-menu", BAR_ITEM_BRIGHTNESS_MENU},
    {"audio-menu", BAR_ITEM_AUDIO_MENU},
    {"bluetooth-menu", BAR_ITEM_BLUETOOTH_MENU},
    {"network-menu", BAR_ITEM_NETWORK_MENU},
    {"battery-menu", BAR_ITEM_BATTERY_MENU},
    {"session-menu", BAR_ITEM_SESSION_MENU},
    {"launcher", BAR_ITEM_LAUNCHER},
    {"file-launcher", BAR_ITEM_FILE_LAUNCHER},
};

#define IPC_TOGGLE_PREFIX "toggle:"

// Maximum number of IPC commands to service per main loop iteration. Remaining commands stay
// queued in the socket until the next iteration, so that a flood of commands cannot starve the main
// loop.
#define MAX_IPC_COMMANDS_PER_ITERATION 4

// The number of file descriptors that the main loop always polls itself.
#define NUM_FIXED_POLL_FDS 2

// A "reconfigure" IPC command that was postponed while the authentication dialog was open.
static bool s_ipc_reconfigure_pending;

// Look up a UI item by name. Returns true if the name is known.
static bool parse_ui_item(const char* name, enum bar_item_t* item) {
  for (size_t i = 0; i < sizeof(s_ui_items) / sizeof(s_ui_items[0]); ++i) {
    if (strcmp(name, s_ui_items[i].name) == 0) {
      *item = s_ui_items[i].item;
      return true;
    }
  }
  return false;
}

// Print the names of all UI items, one per line.
static void print_ui_items(FILE* stream) {
  for (size_t i = 0; i < sizeof(s_ui_items) / sizeof(s_ui_items[0]); ++i) {
    fprintf(stream, "                        %s\n", s_ui_items[i].name);
  }
}

// Close a UI item if it is open, otherwise open it on the primary output, ready for keyboard
// navigation. Used to service the "toggle:<item>" IPC command, e.g. from a compositor key binding.
static void handle_toggle(enum bar_item_t item) {
  output_manager_toggle(s_output_mgr, item);
  keyboard_reset_compose(s_input);
}

// Handle a single IPC command.
static void handle_ipc_command(const char* cmd) {
  control_t control;
  if (strncmp(cmd, IPC_TOGGLE_PREFIX, sizeof(IPC_TOGGLE_PREFIX) - 1) == 0) {
    enum bar_item_t item;
    if (!parse_ui_item(cmd + sizeof(IPC_TOGGLE_PREFIX) - 1, &item)) {
      LOG_WARN("ignoring unknown UI item in session command: %s", cmd);
    } else if (polkit_dialog_active()) {
      // Opening a popup would cancel the authentication, and keyboard input meant for the password
      // field would end up in the opened popup.
      LOG_INFO("ignoring session command while authenticating: %s", cmd);
    } else {
      handle_toggle(item);
    }
  } else if (control_parse(cmd, &control)) {
    // A control command (e.g. from a media key). It is parsed again here, since any program of the
    // user can send commands.
    output_manager_control(s_output_mgr, &control);
  } else if (strcmp(cmd, "reconfigure") == 0) {
    if (polkit_dialog_active()) {
      // Reconfiguring would cancel the authentication, so postpone it until the dialog is closed.
      LOG_INFO("postponing reconfiguration while authenticating");
      s_ipc_reconfigure_pending = true;
    } else {
      reload_config("IPC command");
    }
  } else if (cmd[0] != '\0') {
    LOG_WARN("ignoring unknown session command: %s", cmd);
  }
}

//-------------------------------------------------------------------------------------------------
// Event sources (see base/fd_watch.h).
//-------------------------------------------------------------------------------------------------

static void on_ipc_readable(void* user_data) {
  const int ipc_fd = *(const int*)user_data;
  char cmd[256];
  for (int k = 0;
       k < MAX_IPC_COMMANDS_PER_ITERATION && ipc_receive_command(ipc_fd, cmd, sizeof(cmd)) == 1;
       ++k) {
    handle_ipc_command(cmd);
  }
}

static void on_key_repeat_readable(void* user_data) {
  (void)user_data;
  handle_key_repeat();
}

static void on_config_watch_readable(void* user_data) {
  (void)user_data;
  if (config_watch_triggered(s_cfg)) {
    LOG_INFO("user configuration modified: %s", s_cfg->watch.filename);
    reload_config("configuration file modified");
  }
}

int main(int argc, char* const* argv) {
  // Parse command line options.
  const char* opt_toggle = NULL;
  char opt_control[32] = "";  // A control command, e.g. "volume:+5".
  bool opt_help = false;
  bool opt_version = false;
  bool opt_reconfigure = false;
  static const struct option long_options[] = {
      {"help", no_argument, NULL, 'h'},
      {"version", no_argument, NULL, 'V'},
      {"reconfigure", no_argument, NULL, 'r'},
      {"toggle", required_argument, NULL, 't'},
      {"volume", required_argument, NULL, OPT_VOLUME},
      {"mic", required_argument, NULL, OPT_MIC},
      {"brightness", required_argument, NULL, OPT_BRIGHTNESS},
      {NULL, 0, NULL, 0},
  };

  int opt;
  while ((opt = getopt_long(argc, argv, "hVrt:", long_options, NULL)) != -1) {
    switch (opt) {
      case 'h':
        opt_help = true;
        break;
      case 'V':
        opt_version = true;
        break;
      case 'r':
        opt_reconfigure = true;
        break;
      case 't': {
        enum bar_item_t item;
        if (!parse_ui_item(optarg, &item)) {
          fprintf(stderr, "%s: unknown UI item: %s\n", argv[0], optarg);
          fprintf(stderr, "Valid UI items are:\n");
          print_ui_items(stderr);
          return EXIT_FAILURE;
        }
        opt_toggle = optarg;
        break;
      }
      case OPT_VOLUME:
      case OPT_MIC:
      case OPT_BRIGHTNESS: {
        control_target_t target = CONTROL_TARGET_BRIGHTNESS;
        if (opt == OPT_VOLUME) {
          target = CONTROL_TARGET_VOLUME;
        } else if (opt == OPT_MIC) {
          target = CONTROL_TARGET_MIC;
        }
        control_t control;
        if (!control_parse_arg(target, optarg, &control)) {
          fprintf(stderr,
                  "%s: invalid argument for --%s: %s\n",
                  argv[0],
                  control_target_name(target),
                  optarg);
          fprintf(stderr,
                  "Valid arguments are up, down, +N, -N, N (0-100)%s\n",
                  target == CONTROL_TARGET_BRIGHTNESS ? "" : " and toggle-mute");
          return EXIT_FAILURE;
        }
        snprintf(opt_control, sizeof(opt_control), "%s:%s", control_target_name(target), optarg);
        break;
      }
      default:
        return EXIT_FAILURE;
    }
  }

  if (opt_help) {
    printf("Usage: %s [OPTIONS]\n", argv[0]);
    printf("\n");
    printf("Options:\n");
    printf("  -h, --help          Show this help message and exit\n");
    printf("  -V, --version       Show version information and exit\n");
    printf("  -r, --reconfigure   Reconfigure the running instance\n");
    printf("  -t, --toggle ITEM   Open or close ITEM in the running instance. ITEM is one of:\n");
    print_ui_items(stdout);
    printf("      --volume ARG    Change the audio output volume in the running instance\n");
    printf("      --mic ARG       Change the audio input (microphone) volume in the running\n");
    printf("                      instance\n");
    printf("      --brightness ARG\n");
    printf("                      Change the screen brightness in the running instance\n");
    printf("                      ARG is up, down (by the configured step), +N, -N (by N\n");
    printf("                      percent), N (to N percent) or toggle-mute (not for\n");
    printf("                      --brightness)\n");
    return EXIT_SUCCESS;
  }

  if (opt_version) {
    printf("minibar %s\n", MINIBAR_VERSION);
    return EXIT_SUCCESS;
  }

  setlocale(LC_ALL, "");

  const char* env_localedir = getenv("MINIBAR_LOCALEDIR");
  bindtextdomain(PACKAGE, env_localedir ? env_localedir : LOCALEDIR);
  textdomain(PACKAGE);

  log_init(LOG_COLORIZE_AUTO, false, LOG_FACILITY_DAEMON, LOG_CLASS_WARNING);

  // Auto-reap child processes (fork+exec for widget clicks).
  signal(SIGCHLD, SIG_IGN);

  if (optind < argc) {
    LOG_ERR("unexpected argument: %s", argv[optind]);
    return EXIT_FAILURE;
  }

  // Client mode: forward the command to the running instance and return immediately.
  if (opt_reconfigure) {
    if (ipc_send_command("reconfigure") != 0) {
      LOG_DBG("no running instance to reconfigure");
    }
    return EXIT_SUCCESS;
  }

  if (opt_control[0] != '\0') {
    if (ipc_send_command(opt_control) != 0) {
      LOG_DBG("no running instance for %s", opt_control);
    }
    return EXIT_SUCCESS;
  }

  if (opt_toggle != NULL) {
    char cmd[64];
    snprintf(cmd, sizeof(cmd), IPC_TOGGLE_PREFIX "%s", opt_toggle);
    if (ipc_send_command(cmd) != 0) {
      LOG_DBG("no running instance to toggle %s in", opt_toggle);
    }
    return EXIT_SUCCESS;
  }

  LOG_INFO("minibar version %s", MINIBAR_VERSION);

  int exit_code = EXIT_FAILURE;
  int sig_fd = -1;
  int ipc_fd = -1;

  sigset_t mask;
  sigemptyset(&mask);
  sigaddset(&mask, SIGHUP);
  sigaddset(&mask, SIGINT);
  sigaddset(&mask, SIGQUIT);
  sigaddset(&mask, SIGTERM);

  sigprocmask(SIG_BLOCK, &mask, NULL);

  sig_fd = signalfd(-1, &mask, SFD_CLOEXEC);
  if (sig_fd < 0) {
    LOG_ERRNO("failed to create signal FD");
    goto out;
  }

  // Enforce a single instance per user and graphical session.
  bool already_running = false;
  ipc_fd = ipc_listen(&already_running);
  if (already_running) {
    LOG_INFO("another instance is already running; exiting");
    exit_code = EXIT_SUCCESS;
    goto out;
  }

  s_cfg = config_load();
  if (s_cfg == NULL) {
    LOG_ERR("failed to load the application configuraiton");
    goto out;
  }

  // The notification server is started before the bars are created, since they show its store.
  struct notify_store_s* notify_store = NULL;
#ifdef HAS_DBUS
  if (s_cfg->notifications_enabled) {
    s_notify_server = notify_server_create();
    notify_store = notify_server_get_store(s_notify_server);
  }
#endif

  s_output_mgr = output_manager_create(s_cfg, notify_store);
  if (s_output_mgr == NULL) {
    LOG_ERR("failed to create the output manager");
    goto out;
  }

  s_input = keyboard_create();
  if (s_input == NULL) {
    LOG_ERR("failed to create the input translator");
    goto out;
  }

  s_key_repeat = key_repeat_create();
  if (s_key_repeat == NULL) {
    LOG_ERR("failed to create the key repeat timer");
    goto out;
  }

  s_display = wl_display_connect(NULL);
  if (s_display == NULL) {
    LOG_ERR("failed to connect to wayland; no compositor running?");
    goto out;
  }

  s_registry = wl_display_get_registry(s_display);
  if (s_registry == NULL) {
    LOG_ERR("failed to get wayland registry");
    goto out;
  }

  // Bind the workspace manager before the initial roundtrip, so that it is available together
  // with the other globals.
  workspace_init();

  wl_registry_add_listener(s_registry, &registry_listener, NULL);
  wl_display_roundtrip(s_display);

  if (s_compositor == NULL) {
    LOG_ERR("no compositor");
    goto out;
  }
  if (s_shm == NULL) {
    LOG_ERR("no shared memory buffers interface");
    goto out;
  }
  if (s_layer_shell == NULL) {
    LOG_ERR("no layer shell interface");
    goto out;
  }
  if (s_viewporter == NULL) {
    LOG_ERR("no viewporter interface");
    goto out;
  }

  s_cursor_theme = wl_cursor_theme_load(NULL, 24, s_shm);
  if (s_cursor_theme != NULL) {
    s_default_cursor = wl_cursor_theme_get_cursor(s_cursor_theme, "left_ptr");
    if (s_default_cursor != NULL) {
      s_cursor_surface = wl_compositor_create_surface(s_compositor);
    }
  }

  wl_display_roundtrip(s_display);

  if (!s_have_argb8888) {
    LOG_ERR("shm: ARGB image format not available");
    goto out;
  }

#ifdef HAS_DBUS
  polkit_agent_start();
#endif

  if (ipc_fd >= 0) {
    fd_watch_add(ipc_fd, on_ipc_readable, &ipc_fd);
  }
  fd_watch_add(key_repeat_get_fd(s_key_repeat), on_key_repeat_readable, NULL);
  if (s_cfg->watch.fd >= 0) {
    fd_watch_add(s_cfg->watch.fd, on_config_watch_readable, NULL);
  }

  while (true) {
#ifdef HAS_DBUS
    polkit_agent_process(s_polkit_agent);
#endif

    // Update and redraw the bars, now that all events have been handled. This is also where the
    // widgets request their next wake-up.
    output_manager_tick(s_output_mgr);

    wl_display_flush(s_display);

    // The fixed entries are followed by the event sources that are registered with fd_watch.
    struct pollfd fds[NUM_FIXED_POLL_FDS + FD_WATCH_MAX] = {
        {.fd = wl_display_get_fd(s_display), .events = POLLIN},
        {.fd = sig_fd, .events = POLLIN},
    };
    struct pollfd* const watch_fds = &fds[NUM_FIXED_POLL_FDS];
    const int num_watch_fds = fd_watch_fill(watch_fds, FD_WATCH_MAX);

    // Sleep until there is an event, or until the earliest wake-up that was requested with
    // wake_at() while handling the previous events.
    const int timeout_ms = wake_take_timeout_ms(time_now_ms());
    int ret = poll(fds, (nfds_t)(NUM_FIXED_POLL_FDS + num_watch_fds), timeout_ms);

    if (ret < 0) {
      if (errno == EINTR) {
        continue;
      }

      LOG_ERRNO("failed to poll");
      break;
    }

    if (fds[0].revents & POLLHUP) {
      LOG_WARN("disconnected by compositor");
      break;
    }

    if (fds[0].revents & POLLIN) {
      if (wl_display_dispatch(s_display) < 0) {
        LOG_ERRNO("failed to dispatch Wayland events");
        break;
      }
    }

    if (fds[1].revents & POLLHUP) {
      abort();
    }

    if (fds[1].revents & POLLIN) {
      struct signalfd_siginfo info;
      ssize_t count = read(sig_fd, &info, sizeof(info));
      if (count < 0) {
        if (errno == EINTR) {
          continue;
        }

        LOG_ERRNO("failed to read from signal FD");
        break;
      }

      assert(count == sizeof(info));
      if (info.ssi_signo == SIGHUP) {
        reload_config("received SIGHUP");
      } else {
        assert(info.ssi_signo == SIGINT || info.ssi_signo == SIGQUIT || info.ssi_signo == SIGTERM);
        LOG_INFO("goodbye");
        exit_code = EXIT_SUCCESS;
        break;
      }
    }

    fd_watch_dispatch(watch_fds, num_watch_fds);

    // Perform an IPC reconfiguration that was postponed while authenticating.
    if (s_ipc_reconfigure_pending && !polkit_dialog_active()) {
      s_ipc_reconfigure_pending = false;
      reload_config("postponed IPC command");
    }

    // Run deferred work after the compositor has processed the UI changes made while handling this
    // batch of events. This prevents e.g. a newly launched window from appearing before the
    // launcher has been closed.
    while (deferred_has_pending()) {
      deferred_run(&deferred_barrier, s_display);
    }
  }

out:
#ifdef HAS_DBUS
  polkit_agent_stop();
#endif

  ipc_shutdown(ipc_fd);

  if (sig_fd >= 0) {
    close(sig_fd);
  }

  output_manager_destroy(s_output_mgr);
  s_output_mgr = NULL;

  if (s_alpha_modifier != NULL) {
    wp_alpha_modifier_v1_destroy(s_alpha_modifier);
    s_alpha_modifier = NULL;
  }

  // Stop the background jobs now that the parties that submit them are gone.
  job_shutdown();

#ifdef HAS_DBUS
  // Destroyed after the bars, since they show its store.
  notify_server_destroy(s_notify_server);
  s_notify_server = NULL;
#endif

  if (s_cursor_surface != NULL) {
    wl_surface_destroy(s_cursor_surface);
  }
  if (s_cursor_theme != NULL) {
    wl_cursor_theme_destroy(s_cursor_theme);
  }
  if (s_pointer != NULL) {
    wl_pointer_release(s_pointer);
  }
  if (s_keyboard != NULL) {
    wl_keyboard_release(s_keyboard);
  }
  key_repeat_destroy(s_key_repeat);
  s_key_repeat = NULL;
  keyboard_destroy(s_input);
  s_input = NULL;
  if (s_seat != NULL) {
    wl_seat_destroy(s_seat);
  }
  if (s_layer_shell != NULL) {
    zwlr_layer_shell_v1_destroy(s_layer_shell);
  }
  if (s_fractional_scale_mgr != NULL) {
    wp_fractional_scale_manager_v1_destroy(s_fractional_scale_mgr);
  }
  if (s_viewporter != NULL) {
    wp_viewporter_destroy(s_viewporter);
  }
  if (s_shm != NULL) {
    wl_shm_destroy(s_shm);
  }
  if (s_compositor != NULL) {
    wl_compositor_destroy(s_compositor);
  }
  workspace_destroy();
  if (s_registry != NULL) {
    wl_registry_destroy(s_registry);
  }
  if (s_display != NULL) {
    wl_display_disconnect(s_display);
  }
  if (s_cfg != NULL) {
    config_destroy(s_cfg);
  }
  text_renderer_deinit();
  log_deinit();
  return exit_code;
}
