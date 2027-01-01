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

#include <bar/bar.h>

#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <wayland-client.h>

#ifdef __GLIBC__
#include <malloc.h>
#endif

#include <banner/banner.h>
#include <base/color.h>
#include <base/hash_utils.h>
#include <base/string_utils.h>
#include <base/time_utils.h>
#include <config/config.h>
#include <dialog/dialog.h>
#include <gfx/box_shadow.h>
#include <gfx/gfx.h>
#include <gfx/icon_makers.h>
#include <gfx/mask.h>
#include <icons/icon_cache.h>
#include <icons/icon_theme.h>
#include <input/events.h>
#include <launcher/launcher.h>
#include <menu/menu.h>
#include <notify/notify_store.h>
#include <osd/osd.h>
#include <text/text_renderer.h>
#include <ui/dialog_factory.h>
#include <ui/launcher_factory.h>
#include <ui/menu_items.h>
#include <ui/widget.h>
#include <wayland/scale.h>
#include <widgets/audio_widget.h>
#include <widgets/battery_widget.h>
#include <widgets/bluetooth_widget.h>
#include <widgets/brightness_widget.h>
#include <widgets/clock_widget.h>
#include <widgets/launch_widget.h>
#include <widgets/network_widget.h>
#include <widgets/notify_widget.h>
#include <widgets/session_widget.h>
#include <widgets/tray_widget.h>
#include <widgets/workspace_widget.h>

#define LOG_MODULE "bar"
#define LOG_ENABLE_DBG 0
#include <base/log.h>

// Widget slots in bar_t::widgets[].
// NOTE: Widgets are laid out in this order within each cluster.
enum bar_widget_t {
  BAR_LAUNCH_WIDGET = 0,
  BAR_WORKSPACE_WIDGET,
  BAR_CLOCK_WIDGET,
  BAR_SESSION_WIDGET,
  BAR_BATTERY_WIDGET,
  BAR_NETWORK_WIDGET,
  BAR_BLUETOOTH_WIDGET,
  BAR_AUDIO_WIDGET,
  BAR_BRIGHTNESS_WIDGET,
  BAR_NOTIFY_WIDGET,
  BAR_TRAY_WIDGET,
  NUM_WIDGETS
};

struct bar_s {
  const config_t* cfg;                   // Application configuration.
  struct notify_store_s* notifications;  // Notification store (may be NULL).
  widget_t* widgets[NUM_WIDGETS];        // All widgets, indexed by enum bar_widget_t.
  text_renderer_t* txt;                  // FreeType text renderer for the bar.
  text_renderer_t* popup_txt;            // FreeType text renderer for popups (menus, dialogs).
  box_shadow_t* popup_shadow;            // Box shadow drawer shared by all the popups.
  char* font_name;                       // Name of the font used by the text renderers.
  struct wl_output* output;              // The output the bar is shown on.
  mask_t* focus_left_mask;
  mask_t* focus_right_mask;
  mask_t*
      menu_symbol_masks[MENU_SYMBOL_COUNT];  // Indexed by menu_symbol_t (MENU_SYMBOL_NONE unused).
  icon_theme_t* menu_icon_theme;             // Shared by menus and launchers.
  icon_cache_t* menu_icons;    // Shared by all menus (icons are resolved at draw time).
  char* menu_icon_theme_name;  // The icon theme string the theme was created from.
  struct wl_compositor* compositor;
  struct zwlr_layer_shell_v1* layer_shell;
  struct wp_viewporter* viewporter;
  struct wl_shm* shm;
  struct wp_alpha_modifier_v1* alpha_modifier;
  menu_t* menu;
  dialog_t* dialog;
  launcher_t* launcher;
  banners_t* banners;                   // Notification popups (NULL without notifications).
  osd_t* osd;                           // On-screen display (e.g. for volume changes).
  bar_cover_callback_t cover_callback;  // Shows/hides the cover behind popups (may be NULL).
  void* cover_context;                  // Context for cover_callback.

  int unscaled_height;     // Unscaled bar height (from configuration).
  int scale_120;           // Output scale factor in 1/120th units (120 = 1.0x).
  int width;               // Scaled bar width (buffer pixels).
  int height;              // Scaled bar height (buffer pixels).
  int font_size;           // Size of the bar font.
  int menu_font_size;      // Size of the menu font (depends on the popup scale).
  int output_width;        // Output width in logical pixels.
  int output_height;       // Output height in logical pixels.
  double logical_mouse_x;  // Last logical pointer x-coordinate on the bar surface.
  double logical_mouse_y;  // Last logical pointer y-coordinate on the bar surface.
  int mouse_x;             // Pointer x-coordinate in bar buffer pixels.
  int mouse_y;             // Pointer y-coordinate in bar buffer pixels.
  int selected_widget;     // Index of the selected (hovered) widget, or -1 if none.

  uint32_t theme_generation;  // Bumped when configuration-derived visuals may have changed.
  uint64_t pending_hash;      // Visual hash computed by the last bar_check_dirty().
  uint64_t last_drawn_hash;   // Visual hash of the last drawn frame.
  bool drawn_once;            // true once the bar has been drawn.
  bool focused;
  bool menu_focused;
  bool dialog_focused;
  bool launcher_focused;
};

//-------------------------------------------------------------------------------------------------
// Configuration.
//-------------------------------------------------------------------------------------------------

// Horizontal spacing between adjacent widgets (% of the bar height).
#define WIDGET_SPACING_PERC 60

// Height of the focus indicator (% of the bar height).
#define FOCUS_HEIGHT_PERC 84

// Font size for the bar (% of the bar height).
#define BAR_FONT_SIZE_PERC 44

// Font size for menus (% of the bar height).
#define MENU_FONT_SIZE_PERC 50

// Menu symbol width (% of the symbol height).
#define MENU_SYMBOL_ASPECT_PERC 180

// Menu font size, in pixels (a percentage of the bar height, scaled by the popup scale).
static int bar_menu_font_size(const bar_t* self) {
  const int size = ((self->height * MENU_FONT_SIZE_PERC * self->cfg->popup_scale) + 5000) / 10000;
  return (size < 6) ? 6 : size;
}

// Update the popup box shadow from the current configuration. The configured sizes are in logical
// pixels, and follow the output scale (as the bar and the popup text do).
static void bar_refresh_popup_shadow(bar_t* self) {
  const int scale_120 = wayland_scale_normalize(self->scale_120);
  box_shadow_configure(self->popup_shadow,
                       wayland_scale_to_buffer(self->cfg->popup_shadow_size, scale_120),
                       wayland_scale_to_buffer(self->cfg->popup_corner_radius, scale_120),
                       self->cfg->main_color_shadow);
}

//-------------------------------------------------------------------------------------------------
// Popup helpers (menus, dialogs and the launcher).
//-------------------------------------------------------------------------------------------------

static void bar_set_cover(bar_t* self, enum bar_cover_t cover) {
  if (self->cover_callback != NULL) {
    self->cover_callback(self->cover_context, cover);
  }
}

// Close any open popup and show the cover for a new popup. The cover must be created before the
// popup, so that the popup is stacked above it.
static void bar_begin_popup(bar_t* self, enum bar_cover_t cover) {
  bar_close_popups(self);
  bar_set_cover(self, cover);
}

// Hide the cover if no popup is open (e.g. if a popup was closed or could not be created).
static void bar_end_popup(bar_t* self) {
  if (self->menu == NULL && self->dialog == NULL && self->launcher == NULL) {
    bar_set_cover(self, BAR_COVER_NONE);

#ifdef __GLIBC__
    // Popups allocate a lot of short-lived memory (SHM buffers, icons, menu items). Return the
    // freed heap to the OS, so that the process footprint drops back down when the last popup is
    // closed.
    malloc_trim(0);
#endif
  }
}

//-------------------------------------------------------------------------------------------------
// Dialog factory (called by widgets through dialog_factory_t).
//-------------------------------------------------------------------------------------------------

// Open the "About" dialog, which shows the minibar version and information about the system.
static void bar_open_about_dialog(bar_t* self) {
  bar_begin_popup(self, BAR_COVER_DIM);
  self->dialog = dialog_create_about(self->compositor,
                                     self->layer_shell,
                                     self->viewporter,
                                     self->output,
                                     self->shm,
                                     self->output_width / 2,
                                     self->output_height / 2,
                                     wayland_scale_normalize(self->scale_120),
                                     self->popup_txt,
                                     self->popup_shadow,
                                     self->cfg);
  bar_end_popup(self);
}

static void bar_open_dialog_via_factory(dialog_factory_t* factory,
                                        enum dialog_kind_t kind,
                                        const char* question,
                                        dialog_callback_t callback,
                                        void* user_data) {
  if (factory == NULL) {
    return;
  }
  bar_t* self = (bar_t*)factory->context;

  if (self == NULL) {
    return;
  }
  if (kind == DIALOG_KIND_ABOUT) {
    bar_open_about_dialog(self);
    return;
  }
  if (question == NULL) {
    return;
  }

  bar_begin_popup(self, BAR_COVER_DIM);
  self->dialog = dialog_create(self->compositor,
                               self->layer_shell,
                               self->viewporter,
                               self->output,
                               self->shm,
                               self->output_width / 2,
                               self->output_height / 2,
                               wayland_scale_normalize(self->scale_120),
                               self->popup_txt,
                               self->popup_shadow,
                               self->cfg,
                               kind,
                               question,
                               callback,
                               user_data);
  bar_end_popup(self);
}

//-------------------------------------------------------------------------------------------------
// Launcher factory (called by widgets through launcher_factory_t).
//-------------------------------------------------------------------------------------------------

static void bar_open_launcher_via_factory(launcher_factory_t* factory,
                                          struct desktop_database_s* db,
                                          const char* initial_query) {
  if (factory == NULL) {
    return;
  }
  bar_t* self = (bar_t*)factory->context;
  if (self == NULL) {
    return;
  }
  bar_open_launcher(self, db, initial_query);
}

static void bar_open_file_launcher_via_factory(launcher_factory_t* factory,
                                               struct file_index_s* files) {
  if (factory == NULL) {
    return;
  }
  bar_t* self = (bar_t*)factory->context;
  if (self == NULL) {
    return;
  }
  bar_open_file_launcher(self, files);
}

//-------------------------------------------------------------------------------------------------
// Private functions.
//-------------------------------------------------------------------------------------------------

static bool is_whitespace_only(const char* text) {
  for (; *text != 0; ++text) {
    if (!is_whitespace(*text)) {
      return false;
    }
  }
  return true;
}

// (Re)create the menu item symbol masks from the current menu font size.
static void bar_refresh_menu_symbol_masks(bar_t* self) {
  for (int i = 0; i < MENU_SYMBOL_COUNT; ++i) {
    mask_destroy(self->menu_symbol_masks[i]);
    self->menu_symbol_masks[i] = NULL;
  }

  const int menu_font_size = bar_menu_font_size(self);
  if (menu_font_size < 1) {
    return;
  }

  const int h = menu_font_size;
  const int w = (menu_font_size * MENU_SYMBOL_ASPECT_PERC + 50) / 100;
  self->menu_symbol_masks[MENU_SYMBOL_BLANK] = make_blank_icon(h, h);
  self->menu_symbol_masks[MENU_SYMBOL_ON] = make_onoff_icon(w, h, true);
  self->menu_symbol_masks[MENU_SYMBOL_OFF] = make_onoff_icon(w, h, false);
  self->menu_symbol_masks[MENU_SYMBOL_CHECK] = make_check_icon(h, h);
  self->menu_symbol_masks[MENU_SYMBOL_SUBMENU] = make_submenu_icon(h, h);
  self->menu_symbol_masks[MENU_SYMBOL_SEARCH] = make_search_icon(h, h);
  self->menu_symbol_masks[MENU_SYMBOL_LOCK] = make_lock_icon(h, h);
  self->menu_symbol_masks[MENU_SYMBOL_SUSPEND] = make_suspend_icon(h, h);
  self->menu_symbol_masks[MENU_SYMBOL_RESTART] = make_restart_icon(h, h);
  self->menu_symbol_masks[MENU_SYMBOL_POWER] = make_power_icon(h, h);
}

// (Re)create the shared icon theme and the menu icon cache from the current menu font size.
static void bar_refresh_menu_icons(bar_t* self) {
  icon_cache_destroy(self->menu_icons);
  self->menu_icons = NULL;
  icon_theme_unref(self->menu_icon_theme);
  self->menu_icon_theme = NULL;
  free(self->menu_icon_theme_name);
  self->menu_icon_theme_name = NULL;

  const char* themes = self->cfg->main_icon_theme != NULL ? self->cfg->main_icon_theme : "";
  self->menu_icon_theme_name = strdup(themes);
  self->menu_icon_theme = icon_theme_create(themes);

  const int menu_font_size = bar_menu_font_size(self);
  if (menu_font_size < 1) {
    return;
  }

  self->menu_icons = icon_cache_create_with_theme(menu_font_size, self->menu_icon_theme);
}

static bool bar_menu_icon_theme_changed(const bar_t* self) {
  const char* themes = self->cfg->main_icon_theme != NULL ? self->cfg->main_icon_theme : "";
  return self->menu_icon_theme_name == NULL || strcmp(self->menu_icon_theme_name, themes) != 0;
}

// Recreate the text renderers and the widgets from the current configuration. Assumes
// self->font_size has already been set.
static void bar_recreate_text_and_widgets(bar_t* self) {
  // Popups borrow popup_txt and/or widget pointers, so close them before recreating.
  bar_close_popups(self);

  // Create/recreate bar text renderer.
  text_renderer_destroy(self->txt);
  self->txt = text_renderer_create(self->cfg->main_font, self->font_size);
  if (self->txt == NULL) {
    LOG_WARN("failed to create text renderer");
    return;
  }

  // Create/recreate popup text renderer.
  const int menu_font_size = bar_menu_font_size(self);
  text_renderer_destroy(self->popup_txt);
  self->popup_txt = text_renderer_create(self->cfg->main_font, menu_font_size);
  bar_refresh_popup_shadow(self);

  // Remember which font the renderers were created from.
  free(self->font_name);
  self->font_name = strdup(self->cfg->main_font);

  // The widgets are recreated below, so the bar must be redrawn even if their state is unchanged.
  ++self->theme_generation;

  // Recreate the widgets (they need the correct text renderer instance).
  self->selected_widget = -1;
  for (int k = 0; k < NUM_WIDGETS; ++k) {
    widget_t* widget = self->widgets[k];
    if (widget != NULL) {
      widget->destroy(widget);
    }
  }
  self->widgets[BAR_LAUNCH_WIDGET] =
      launch_widget_create(self->cfg, self->txt, WIDGET_CLUSTER_LEFT);
  self->widgets[BAR_LAUNCH_WIDGET]->launcher_factory = (launcher_factory_t){
      .open = &bar_open_launcher_via_factory,
      .open_files = &bar_open_file_launcher_via_factory,
      .context = self,
  };
  self->widgets[BAR_WORKSPACE_WIDGET] = workspace_widget_create(self->cfg, WIDGET_CLUSTER_LEFT);
  workspace_widget_set_output(self->widgets[BAR_WORKSPACE_WIDGET], self->output);
  self->widgets[BAR_CLOCK_WIDGET] =
      clock_widget_create(self->cfg, self->txt, WIDGET_CLUSTER_CENTER);
  self->widgets[BAR_SESSION_WIDGET] =
      session_widget_create(self->cfg, self->txt, WIDGET_CLUSTER_RIGHT);
  self->widgets[BAR_BATTERY_WIDGET] =
      battery_widget_create(self->cfg, self->txt, WIDGET_CLUSTER_RIGHT);
  self->widgets[BAR_NETWORK_WIDGET] =
      network_widget_create(self->cfg, self->txt, WIDGET_CLUSTER_RIGHT);
  self->widgets[BAR_BLUETOOTH_WIDGET] =
      bluetooth_widget_create(self->cfg, self->txt, WIDGET_CLUSTER_RIGHT);
  self->widgets[BAR_AUDIO_WIDGET] = audio_widget_create(self->cfg, self->txt, WIDGET_CLUSTER_RIGHT);
  self->widgets[BAR_BRIGHTNESS_WIDGET] =
      brightness_widget_create(self->cfg, self->txt, WIDGET_CLUSTER_RIGHT);
  self->widgets[BAR_NOTIFY_WIDGET] =
      notify_widget_create(self->cfg, self->txt, WIDGET_CLUSTER_CENTER, self->notifications);
  self->widgets[BAR_TRAY_WIDGET] = tray_widget_create(self->cfg, self->txt, WIDGET_CLUSTER_RIGHT);
  for (int k = 0; k < NUM_WIDGETS; ++k) {
    self->widgets[k]->dialog_factory = (dialog_factory_t){
        .open = &bar_open_dialog_via_factory,
        .context = self,
    };
  }

  // Refresh the menu symbols and icons (their size depends on the menu font size).
  bar_refresh_menu_symbol_masks(self);
  bar_refresh_menu_icons(self);
}

void bar_refresh_font(bar_t* self) {
  if (self == NULL) {
    return;
  }

  // Calculate a suitable font size.
  int font_size = ((self->height * BAR_FONT_SIZE_PERC) + 50) / 100;
  if (font_size < 6) {
    font_size = 6;
  }

  // Calculate the menu font size (which depends on the popup scale).
  const int menu_font_size = bar_menu_font_size(self);

  const bool font_name_changed =
      (self->font_name == NULL) || (strcmp(self->font_name, self->cfg->main_font) != 0);
  const bool menu_font_size_changed = (menu_font_size != self->menu_font_size);

  if (font_size != self->font_size || font_name_changed || menu_font_size_changed) {
    self->font_size = font_size;
    self->menu_font_size = menu_font_size;
    bar_recreate_text_and_widgets(self);
  }
}

// (Re)create the rounded focus indicator masks from the current bar height.
static void bar_refresh_focus_masks(bar_t* self) {
  mask_destroy(self->focus_left_mask);
  mask_destroy(self->focus_right_mask);

  const int bar_h = self->height > 0 ? self->height : self->unscaled_height;
  int h = (bar_h * FOCUS_HEIGHT_PERC + 50) / 100;
  int w = (h + 1) >> 1;
  float r = (float)w;
  self->focus_left_mask = make_disc_icon(w, h, w, h / 2, r);
  self->focus_right_mask = make_disc_icon(w, h, -1, h / 2, r);
}

bool bar_reconfigure(bar_t* self) {
  if (self == NULL) {
    return false;
  }

  // Close any popup (its widgets are about to be refreshed/recreated).
  bar_close_popups(self);

  notify_store_set_popups_enabled(self->notifications, self->cfg->notifications_show_banners);

  // A changed bar height affects the focus indicator masks (once configured, bar_check_dirty()
  // refreshes them from the scaled buffer height).
  const bool height_changed = (self->unscaled_height != self->cfg->bar_height);
  if (height_changed) {
    self->unscaled_height = self->cfg->bar_height;
    if (self->height <= 0) {
      bar_refresh_focus_masks(self);
    }
  }

  // A changed font (name or size) or popup scale requires new text renderers, which in turn
  // requires recreating the widgets (they need the correct text renderer). Otherwise, let the
  // widgets refresh their own config-derived state.
  const bool font_name_changed =
      (self->font_name == NULL) || (strcmp(self->font_name, self->cfg->main_font) != 0);
  const bool menu_font_size_changed = (bar_menu_font_size(self) != self->menu_font_size);
  if (font_name_changed || menu_font_size_changed) {
    bar_refresh_font(self);
  } else {
    for (int k = 0; k < NUM_WIDGETS; ++k) {
      widget_t* widget = self->widgets[k];
      if (widget != NULL && widget->reconfigure != NULL) {
        widget->reconfigure(widget);
      }
    }
  }

  // A changed icon theme requires a new menu icon cache.
  if (bar_menu_icon_theme_changed(self)) {
    bar_refresh_menu_icons(self);
  }

  // The shadow size, corner radius and shadow color may have changed.
  bar_refresh_popup_shadow(self);

  // Make sure the new theme is applied even if the dimensions have not changed.
  ++self->theme_generation;

  return height_changed;
}

//-------------------------------------------------------------------------------------------------
// Public API.
//-------------------------------------------------------------------------------------------------

bar_t* bar_create(const config_t* cfg,
                  struct wl_compositor* compositor,
                  struct zwlr_layer_shell_v1* layer_shell,
                  struct wp_viewporter* viewporter,
                  struct wl_shm* shm,
                  struct notify_store_s* notifications) {
  if (cfg == NULL || viewporter == NULL) {
    LOG_ERR("no configuration or viewporter specified");
    return NULL;
  }

  bar_t* self = (bar_t*)malloc(sizeof(*self));
  if (self == NULL) {
    goto err;
  }

  *self = (bar_t){
      .cfg = cfg,
      .notifications = notifications,
      .compositor = compositor,
      .layer_shell = layer_shell,
      .viewporter = viewporter,
      .shm = shm,
      .alpha_modifier = NULL,
      .unscaled_height = cfg->bar_height,
      .scale_120 = -1,
      .width = -1,
      .height = -1,
      .font_size = -1,
      .menu_font_size = -1,
      .font_name = NULL,
      .selected_widget = -1,
  };

  // Create the widget focus masks (rounded edges).
  bar_refresh_focus_masks(self);

  // The box shadow drawer is shared by all the popups (it is configured with the popup font).
  self->popup_shadow = box_shadow_create();

  // The on-screen display shows e.g. volume changes.
  self->osd = osd_create(compositor, layer_shell, viewporter, shm, cfg, self->popup_shadow);

  // Show new notifications as popups.
  if (notifications != NULL) {
    notify_store_set_popups_enabled(notifications, cfg->notifications_show_banners);
    self->banners = banners_create(
        compositor, layer_shell, viewporter, shm, cfg, self->popup_shadow, notifications);
  }

  return self;

err:
  free(self);
  return NULL;
}

void bar_destroy(bar_t* self) {
  if (self == NULL) {
    return;
  }

  bar_close_popups(self);
  banners_destroy(self->banners);
  osd_destroy(self->osd);

  for (int k = 0; k < NUM_WIDGETS; ++k) {
    widget_t* widget = self->widgets[k];
    if (widget != NULL) {
      widget->destroy(widget);
    }
    self->widgets[k] = NULL;
  }

  text_renderer_destroy(self->txt);
  text_renderer_destroy(self->popup_txt);
  box_shadow_destroy(self->popup_shadow);
  mask_destroy(self->focus_left_mask);
  mask_destroy(self->focus_right_mask);
  for (int i = 0; i < MENU_SYMBOL_COUNT; ++i) {
    mask_destroy(self->menu_symbol_masks[i]);
  }
  icon_cache_destroy(self->menu_icons);
  icon_theme_unref(self->menu_icon_theme);
  free(self->menu_icon_theme_name);
  free(self->font_name);
  free(self);
}

int bar_unscaled_height(bar_t* self) {
  if (self == NULL) {
    return 0;
  }

  return self->unscaled_height;
}

void bar_set_output(bar_t* self, struct wl_output* output, int width, int height) {
  if (self == NULL) {
    return;
  }

  const bool changed =
      self->output != output || self->output_width != width || self->output_height != height;
  self->output = output;
  self->output_width = width;
  self->output_height = height;

  // The workspace indicator shows the workspaces of the bar's output.
  if (self->widgets[BAR_WORKSPACE_WIDGET] != NULL) {
    workspace_widget_set_output(self->widgets[BAR_WORKSPACE_WIDGET], output);
  }

  // The launcher geometry depends on the output dimensions.
  if (changed) {
    bar_close_launcher(self);
  }
}

void bar_set_alpha_modifier(bar_t* self, struct wp_alpha_modifier_v1* alpha_modifier) {
  if (self == NULL) {
    return;
  }

  self->alpha_modifier = alpha_modifier;
  if (self->osd != NULL) {
    osd_set_alpha_modifier(self->osd, alpha_modifier);
  }
  if (self->banners != NULL) {
    banners_set_alpha_modifier(self->banners, alpha_modifier);
  }
}

// Get the index of the widget under the given x-position, or -1 if there is none. The hit test uses
// the widget geometry from the last draw. Widgets that did not draw anything are never hit.
static int bar_widget_index_at_pos(const bar_t* self, int x) {
  const int sensitivity_pad = (self->height * WIDGET_SPACING_PERC + 100) / 200;
  for (int k = 0; k < NUM_WIDGETS; ++k) {
    const widget_t* widget = self->widgets[k];
    if (widget == NULL || widget->x1 < 0 || widget->x2 < widget->x1) {
      continue;
    }
    if ((widget->x1 - sensitivity_pad) <= x && x < (widget->x2 + sensitivity_pad)) {
      return k;
    }
  }
  return -1;
}

// The generic bar highlight follows menu widgets only. Other widgets can implement their own
// hover visuals by hashing their widget-local mouse coordinates.
static int bar_hovered_widget_index(const bar_t* self, int x) {
  const int k = bar_widget_index_at_pos(self, x);
  return (k >= 0 && self->widgets[k]->has_menu) ? k : -1;
}

// Make widget-local mouse coordinates available to widgets that draw their own hover state.
static void bar_update_widget_mouse(bar_t* self) {
  const bool inside = self->focused && self->mouse_y >= 0 && self->mouse_y < self->height;
  const int hit = inside ? bar_widget_index_at_pos(self, self->mouse_x) : -1;
  for (int k = 0; k < NUM_WIDGETS; ++k) {
    widget_t* widget = self->widgets[k];
    if (widget != NULL) {
      widget->mouse_x = (k == hit) ? (self->mouse_x - widget->x1) : -1;
      widget->mouse_y = (k == hit) ? self->mouse_y : -1;
    }
  }
}

// Track which widget is selected (hovered) and notify widgets about selection changes, so that
// they can prepare for an interaction (e.g. warm up an audio stream).
static void bar_update_selected_widget(bar_t* self) {
  const int selected = self->focused ? bar_hovered_widget_index(self, self->mouse_x) : -1;
  if (selected == self->selected_widget) {
    return;
  }

  const int previous = self->selected_widget;
  self->selected_widget = selected;
  if (previous >= 0 && self->widgets[previous] != NULL &&
      self->widgets[previous]->on_selected != NULL) {
    self->widgets[previous]->on_selected(self->widgets[previous], false);
  }
  if (selected >= 0 && self->widgets[selected] != NULL &&
      self->widgets[selected]->on_selected != NULL) {
    self->widgets[selected]->on_selected(self->widgets[selected], true);
  }

  // While a menu is open, hovering another widget opens the menu of that widget instead.
  if (self->menu != NULL && selected >= 0 &&
      self->widgets[selected] != menu_get_widget(self->menu)) {
    bar_open_menu(self, self->widgets[selected]);
  }
}

void bar_update(bar_t* self) {
  if (self == NULL) {
    return;
  }

  // Update the widget state.
  const uint64_t now = time_now_ms();
  for (int k = 0; k < NUM_WIDGETS; ++k) {
    widget_t* widget = self->widgets[k];
    if (widget != NULL && widget->update != NULL) {
      widget->update(widget, now);
    }
  }

  // Make the pointer position available to widgets that draw their own hover state.
  bar_update_widget_mouse(self);

  // Notify widgets when the selected (hovered) widget changes.
  bar_update_selected_widget(self);

  // Show the on-screen display when a widget asks for it (e.g. after a volume change).
  // The requests are taken (and dropped) even if the OSD is disabled.
  for (int k = 0; k < NUM_WIDGETS; ++k) {
    widget_t* widget = self->widgets[k];
    if (widget != NULL && widget->osd_request.pending) {
      const widget_osd_request_t* request = &widget->osd_request;
      if (self->cfg->osd_enabled) {
        osd_show(self->osd, request->target, request->level, request->muted, now);
      }
      widget->osd_request.pending = false;
    }
  }
  const int scale_120 = wayland_scale_normalize(self->scale_120);
  osd_update(self->osd, self->output, self->popup_txt, self->theme_generation, scale_120, now);

  // Follow the notification popups (after the widgets, which may end them).
  banners_update(self->banners,
                 self->output,
                 self->output_width,
                 self->popup_txt,
                 self->theme_generation,
                 scale_120,
                 now);
}

bool bar_check_dirty(bar_t* self, int width, int height, int scale_120) {
  if (self == NULL) {
    return false;
  }

  scale_120 = wayland_scale_normalize(scale_120);

  // If dimensions or scale have changed, refresh the font (which recreates the widgets).
  if (self->width != width || self->height != height || self->scale_120 != scale_120) {
    const bool height_changed = (self->height != height);
    const bool scale_changed = (self->scale_120 != scale_120);
    self->width = width;
    self->height = height;
    self->scale_120 = scale_120;
    if (height_changed) {
      bar_refresh_focus_masks(self);
    }
    if (scale_changed) {
      self->mouse_x = wayland_scale_double_to_buffer(self->logical_mouse_x, scale_120);
      self->mouse_y = wayland_scale_double_to_buffer(self->logical_mouse_y, scale_120);
      bar_refresh_popup_shadow(self);
    }
    bar_refresh_font(self);
    bar_update(self);
  }

  // Compute the visual hash of the bar: everything that bar_draw() depends on.
  uint64_t h = hash_combine_int(0, self->width);
  h = hash_combine_int(h, self->height);
  h = hash_combine_int(h, self->scale_120);
  h = hash_combine_int(h, self->theme_generation);
  h = hash_combine_int(h, self->focused ? bar_hovered_widget_index(self, self->mouse_x) : -1);
  for (int k = 0; k < NUM_WIDGETS; ++k) {
    widget_t* widget = self->widgets[k];
    h = hash_combine64(h, (widget != NULL) ? widget->visual_hash(widget) : 0U);
  }
  self->pending_hash = h;

  // Only redraw if the visual state differs from the last drawn frame.
  return !self->drawn_once || (self->pending_hash != self->last_drawn_hash);
}

void bar_draw(bar_t* self, image_t* img) {
  if (self == NULL || img == NULL) {
    return;
  }

  // Calculate the widget spacing in pixels.
  const int widget_spacing = (img->height * WIDGET_SPACING_PERC + 50) / 100;

  // Clear the background.
  gfx_fill_vertical_gradient(img, self->cfg->bar_color_bg_top, self->cfg->bar_color_bg_bottom);

  // Draw the focus highlight under the hovered widget (the same widget that the visual hash in
  // bar_check_dirty() accounts for).
  // TODO(m): Add animation.
  const int hovered = self->focused ? bar_hovered_widget_index(self, self->mouse_x) : -1;
  if (hovered >= 0) {
    const widget_t* widget = self->widgets[hovered];
    const color_t color = self->cfg->bar_color_focus;

    // Geometry.
    int focus_height = (self->height * FOCUS_HEIGHT_PERC + 50) / 100;
    int focus_y0 = (self->height - focus_height + 1) / 2;

    // Left rounded edge.
    gfx_draw_mask(
        img, widget->x1 - self->focus_left_mask->width, focus_y0, self->focus_left_mask, color);

    // Middle filled rect.
    gfx_blend_rect(img, widget->x1, focus_y0, widget->x2 - widget->x1, focus_height, color);

    // Right rounded edge.
    gfx_draw_mask(img, widget->x2, focus_y0, self->focus_right_mask, color);
  }

  // Draw the leftmost widgets (left to right).
  {
    int x_pos = widget_spacing;
    for (int k = 0; k < NUM_WIDGETS; ++k) {
      widget_t* widget = self->widgets[k];
      if (widget != NULL && widget->cluster == WIDGET_CLUSTER_LEFT &&
          widget->draw(widget, img, x_pos)) {
        x_pos = widget->x2 + widget_spacing;
      }
    }
  }

  // Draw the centered widgets. The first one (the clock) is centered on the bar, and the
  // following ones are laid out left to right after it, so that the first widget stays put when
  // the others appear or disappear.
  {
    int x_pos = self->width / 2;
    for (int k = 0; k < NUM_WIDGETS; ++k) {
      widget_t* widget = self->widgets[k];
      if (widget != NULL && widget->cluster == WIDGET_CLUSTER_CENTER &&
          widget->draw(widget, img, x_pos)) {
        x_pos = widget->x2 + widget_spacing;
      }
    }
  }

  // Draw the rightmost widgets (right to left).
  {
    int x_pos = self->width - widget_spacing;
    for (int k = 0; k < NUM_WIDGETS; ++k) {
      widget_t* widget = self->widgets[k];
      if (widget != NULL && widget->cluster == WIDGET_CLUSTER_RIGHT &&
          widget->draw(widget, img, x_pos)) {
        x_pos = widget->x1 - widget_spacing;
      }
    }
  }

  self->last_drawn_hash = self->pending_hash;
  self->drawn_once = true;
}

//-------------------------------------------------------------------------------------------------
// Menu management.
//-------------------------------------------------------------------------------------------------

void bar_open_menu(bar_t* self, widget_t* widget) {
  if (self == NULL || widget == NULL || self->output == NULL) {
    return;
  }

  // Replace an open menu without closing it as a popup, so that the cover is kept.
  if (self->menu != NULL) {
    widget_t* old_widget = menu_get_widget(self->menu);
    menu_destroy(self->menu);
    self->menu = NULL;
    self->menu_focused = false;
    if (old_widget != NULL && old_widget->on_menu_closed != NULL) {
      old_widget->on_menu_closed(old_widget);
    }
  }

  bar_begin_popup(self, BAR_COVER_CLEAR);
  self->menu = menu_create(self->compositor,
                           self->layer_shell,
                           self->viewporter,
                           self->output,
                           self->shm,
                           widget,
                           self->output_width,
                           wayland_scale_normalize(self->scale_120),
                           self->popup_txt,
                           self->popup_shadow,
                           self->cfg,
                           (const mask_t* const*)self->menu_symbol_masks,
                           self->menu_icons);
  bar_end_popup(self);
  if (self->menu != NULL && widget->on_menu_open != NULL) {
    widget->on_menu_open(widget);
  }
}

void bar_close_menu(bar_t* self) {
  if (self != NULL && self->menu != NULL) {
    widget_t* widget = menu_get_widget(self->menu);
    menu_destroy(self->menu);
    self->menu = NULL;
    self->menu_focused = false;
    bar_end_popup(self);
    if (widget != NULL && widget->on_menu_closed != NULL) {
      widget->on_menu_closed(widget);
    }
  }
}

void bar_close_popups(bar_t* self) {
  bar_close_menu(self);
  bar_close_dialog(self);
  bar_close_launcher(self);
}

bool bar_has_menu(bar_t* self) {
  return self != NULL && self->menu != NULL;
}

struct wl_surface* bar_menu_surface(bar_t* self) {
  if (self == NULL || self->menu == NULL) {
    return NULL;
  }
  return menu_get_surface(self->menu);
}

void bar_menu_pointer_enter(bar_t* self, double x, double y) {
  if (self != NULL && self->menu != NULL) {
    menu_pointer_enter(self->menu, x, y);
    menu_pointer_move(self->menu, x, y);
  }
}

void bar_menu_pointer_move(bar_t* self, double x, double y) {
  if (self != NULL && self->menu != NULL) {
    menu_pointer_move(self->menu, x, y);
  }
}

void bar_menu_pointer_leave(bar_t* self) {
  if (self != NULL) {
    self->menu_focused = false;
    menu_pointer_leave(self->menu);
  }
}

menu_activation_t bar_menu_pointer_click(bar_t* self, enum mouse_button_t button, bool press) {
  if (self == NULL) {
    return MENU_ACTIVATION_NONE;
  }
  return menu_pointer_click(self->menu, button, press);
}

void bar_menu_pointer_scroll(bar_t* self, int steps) {
  if (self != NULL && self->menu != NULL) {
    menu_pointer_scroll(self->menu, steps);
  }
}

void bar_menu_set_focused(bar_t* self, bool focused) {
  if (self != NULL) {
    self->menu_focused = focused;
  }
}

bool bar_menu_is_focused(bar_t* self) {
  return self != NULL && self->menu_focused;
}

//-------------------------------------------------------------------------------------------------
// Notification banners.
//-------------------------------------------------------------------------------------------------

bool bar_banners_own_surface(bar_t* self, struct wl_surface* surface) {
  return self != NULL && banners_owns_surface(self->banners, surface);
}

bool bar_banners_have_pointer(bar_t* self) {
  return self != NULL && banners_has_pointer(self->banners);
}

void bar_banners_pointer_enter(bar_t* self, struct wl_surface* surface, double x, double y) {
  if (self != NULL) {
    banners_pointer_enter(self->banners, surface, x, y);
  }
}

void bar_banners_pointer_leave(bar_t* self) {
  if (self != NULL) {
    banners_pointer_leave(self->banners);
  }
}

void bar_banners_pointer_move(bar_t* self, double x, double y) {
  if (self != NULL) {
    banners_pointer_move(self->banners, x, y);
  }
}

void bar_banners_pointer_click(bar_t* self, enum mouse_button_t button, bool press) {
  if (self != NULL) {
    banners_pointer_click(self->banners, button, press);
  }
}

//-------------------------------------------------------------------------------------------------
// Launcher management.
//-------------------------------------------------------------------------------------------------

static void bar_open_launcher_mode(bar_t* self,
                                   enum launcher_mode_t mode,
                                   struct desktop_database_s* db,
                                   struct file_index_s* files,
                                   const char* initial_query) {
  if (self == NULL) {
    return;
  }
  if ((mode == LAUNCHER_MODE_APPS && db == NULL) ||
      (mode == LAUNCHER_MODE_FILES && files == NULL)) {
    return;
  }

  if (self->output == NULL) {
    LOG_WARN("no output available for the launcher");
    return;
  }

  bar_begin_popup(self, BAR_COVER_DIM);
  const int scale_120 = wayland_scale_normalize(self->scale_120);
  if (mode == LAUNCHER_MODE_FILES) {
    self->launcher = launcher_create_files(self->compositor,
                                           self->layer_shell,
                                           self->viewporter,
                                           self->output,
                                           self->shm,
                                           self->output_width,
                                           self->output_height,
                                           self->unscaled_height,
                                           scale_120,
                                           self->popup_txt,
                                           self->popup_shadow,
                                           self->cfg,
                                           self->menu_icon_theme,
                                           files);
  } else {
    self->launcher = launcher_create(self->compositor,
                                     self->layer_shell,
                                     self->viewporter,
                                     self->output,
                                     self->shm,
                                     self->output_width,
                                     self->output_height,
                                     self->unscaled_height,
                                     scale_120,
                                     self->popup_txt,
                                     self->popup_shadow,
                                     self->cfg,
                                     self->menu_icon_theme,
                                     db,
                                     initial_query);
  }
  bar_end_popup(self);
}

void bar_open_launcher(bar_t* self, struct desktop_database_s* db, const char* initial_query) {
  bar_open_launcher_mode(self, LAUNCHER_MODE_APPS, db, NULL, initial_query);
}

void bar_open_file_launcher(bar_t* self, struct file_index_s* files) {
  bar_open_launcher_mode(self, LAUNCHER_MODE_FILES, NULL, files, NULL);
}

void bar_close_launcher(bar_t* self) {
  if (self != NULL && self->launcher != NULL) {
    launcher_destroy(self->launcher);
    self->launcher = NULL;
    self->launcher_focused = false;
    bar_end_popup(self);
  }
}

bool bar_has_launcher(bar_t* self) {
  return self != NULL && self->launcher != NULL;
}

struct wl_surface* bar_launcher_surface(bar_t* self) {
  if (self == NULL || self->launcher == NULL) {
    return NULL;
  }
  return launcher_get_surface(self->launcher);
}

void bar_launcher_pointer_enter(bar_t* self, double x, double y) {
  if (self != NULL && self->launcher != NULL) {
    launcher_pointer_enter(self->launcher, x, y);
  }
}

void bar_launcher_pointer_leave(bar_t* self) {
  if (self != NULL) {
    self->launcher_focused = false;
    if (self->launcher != NULL) {
      launcher_pointer_leave(self->launcher);
    }
  }
}

void bar_launcher_pointer_move(bar_t* self, double x, double y) {
  if (self != NULL && self->launcher != NULL) {
    launcher_pointer_move(self->launcher, x, y);
  }
}

bool bar_launcher_pointer_click(bar_t* self, enum mouse_button_t button, bool press) {
  if (self != NULL && self->launcher != NULL) {
    return launcher_pointer_click(self->launcher, button, press);
  }
  return false;
}

void bar_launcher_pointer_scroll(bar_t* self, int steps) {
  if (self != NULL && self->launcher != NULL) {
    launcher_pointer_scroll(self->launcher, steps);
  }
}

void bar_launcher_set_focused(bar_t* self, bool focused) {
  if (self != NULL) {
    self->launcher_focused = focused;
  }
}

bool bar_launcher_is_focused(bar_t* self) {
  return self != NULL && self->launcher_focused;
}

bool bar_launcher_key(bar_t* self, const key_event_t* event) {
  if (self == NULL || self->launcher == NULL) {
    return false;
  }
  return launcher_key(self->launcher, event);
}

//-------------------------------------------------------------------------------------------------
// Confirmation dialog management.
//-------------------------------------------------------------------------------------------------

void bar_close_dialog(bar_t* self) {
  if (self != NULL && self->dialog != NULL) {
    // Detach the dialog before destroying it, since the dialog callback may open a new dialog.
    dialog_t* dialog = self->dialog;
    self->dialog = NULL;
    self->dialog_focused = false;
    dialog_destroy(dialog);
    bar_end_popup(self);
  }
}

bool bar_open_password_dialog(bar_t* self,
                              const char* message,
                              const char* username,
                              dialog_password_callback_t callback,
                              void* user_data) {
  if (self == NULL || message == NULL || username == NULL) {
    return false;
  }

  bar_begin_popup(self, BAR_COVER_DIM);
  self->dialog = dialog_create_password(self->compositor,
                                        self->layer_shell,
                                        self->viewporter,
                                        self->output,
                                        self->shm,
                                        self->output_width / 2,
                                        self->output_height / 2,
                                        wayland_scale_normalize(self->scale_120),
                                        self->popup_txt,
                                        self->popup_shadow,
                                        self->cfg,
                                        message,
                                        username,
                                        callback,
                                        user_data);
  bar_end_popup(self);
  return self->dialog != NULL;
}

void bar_dialog_set_prompt(bar_t* self, const char* prompt, bool echo) {
  if (self != NULL) {
    dialog_set_prompt(self->dialog, prompt, echo);
  }
}

void bar_dialog_set_status(bar_t* self, const char* text, bool is_error) {
  if (self != NULL) {
    dialog_set_status(self->dialog, text, is_error);
  }
}

bool bar_has_dialog(bar_t* self) {
  return self != NULL && self->dialog != NULL;
}

bool bar_dialog_is_modal(bar_t* self) {
  return self != NULL && dialog_is_modal(self->dialog);
}

void bar_set_cover_callback(bar_t* self, bar_cover_callback_t callback, void* context) {
  if (self != NULL) {
    self->cover_callback = callback;
    self->cover_context = context;
  }
}

struct wl_surface* bar_dialog_surface(bar_t* self) {
  if (self == NULL || self->dialog == NULL) {
    return NULL;
  }
  return dialog_get_surface(self->dialog);
}

void bar_dialog_pointer_enter(bar_t* self, double x, double y) {
  if (self != NULL && self->dialog != NULL) {
    dialog_pointer_enter(self->dialog, x, y);
    dialog_pointer_move(self->dialog, x, y);
  }
}

void bar_dialog_pointer_leave(bar_t* self) {
  if (self != NULL) {
    self->dialog_focused = false;
    if (self->dialog != NULL) {
      dialog_pointer_leave(self->dialog);
    }
  }
}

void bar_dialog_pointer_move(bar_t* self, double x, double y) {
  if (self != NULL && self->dialog != NULL) {
    dialog_pointer_move(self->dialog, x, y);
  }
}

bool bar_dialog_pointer_click(bar_t* self) {
  if (self != NULL && self->dialog != NULL) {
    return dialog_pointer_click(self->dialog);
  }
  return false;
}

void bar_dialog_set_focused(bar_t* self, bool focused) {
  if (self != NULL) {
    self->dialog_focused = focused;
  }
}

bool bar_dialog_is_focused(bar_t* self) {
  return self != NULL && self->dialog_focused;
}

void bar_pointer_enter(bar_t* self) {
  if (self == NULL) {
    return;
  }
  self->focused = true;
  bar_update_widget_mouse(self);
}

void bar_pointer_leave(bar_t* self) {
  if (self == NULL) {
    return;
  }
  self->focused = false;
  bar_update_widget_mouse(self);
}

void bar_pointer_move(bar_t* self, double x, double y) {
  if (self == NULL) {
    return;
  }
  self->logical_mouse_x = x;
  self->logical_mouse_y = y;
  const int scale_120 = wayland_scale_normalize(self->scale_120);
  self->mouse_x = wayland_scale_double_to_buffer(x, scale_120);
  self->mouse_y = wayland_scale_double_to_buffer(y, scale_120);
  bar_update_widget_mouse(self);
}

void bar_pointer_click(bar_t* self, enum mouse_button_t button, bool press) {
  if (self == NULL || !press) {
    return;
  }

  const int k = bar_widget_index_at_pos(self, self->mouse_x);
  widget_t* clicked = (k >= 0) ? self->widgets[k] : NULL;

  widget_t* closed_widget = NULL;
  if (bar_has_menu(self)) {
    closed_widget = bar_widget_for_active_menu(self);
    bar_close_menu(self);
  }

  // A widget-specific action takes precedence over opening that widget's menu.
  if (clicked != NULL && clicked->on_click != NULL &&
      clicked->on_click(clicked, button, clicked->mouse_x, clicked->mouse_y)) {
    return;
  }

  // Clicking a widget opens its menu, unless the click just closed that menu.
  if (clicked != NULL && clicked != closed_widget && clicked->has_menu) {
    bar_open_menu(self, clicked);
  }
}

void bar_pointer_scroll(bar_t* self, double x, int steps) {
  if (self == NULL || steps == 0) {
    return;
  }

  // Forward the scroll event to the widget under the pointer (if it handles scrolling).
  const int scale_120 = wayland_scale_normalize(self->scale_120);
  const int bx = wayland_scale_double_to_buffer(x, scale_120);
  const int k = bar_widget_index_at_pos(self, bx);
  if (k >= 0 && self->widgets[k]->on_scroll != NULL) {
    self->widgets[k]->on_scroll(self->widgets[k], steps);
  }
}

void bar_key(bar_t* self, const key_event_t* event) {
  if (self == NULL || event == NULL) {
    return;
  }

  if (self->launcher != NULL) {
    if (bar_launcher_key(self, event)) {
      bar_close_launcher(self);
    }
    return;
  }

  if (self->dialog != NULL) {
    if (dialog_key(self->dialog, event)) {
      // Closing without a response cancels the dialog.
      bar_close_dialog(self);
    }
    return;
  }

  if (self->menu == NULL) {
    return;
  }

  switch (event->key) {
    case KEY_CODE_UP:
      menu_key_up(self->menu);
      break;
    case KEY_CODE_DOWN:
      menu_key_down(self->menu);
      break;
    case KEY_CODE_ENTER:
      // Activate the selected item and close the menu unless the item wants to stay open.
      if (menu_key_activate(self->menu) == MENU_ACTIVATION_CLOSE) {
        bar_close_menu(self);
      }
      break;
    case KEY_CODE_ESCAPE:
      // Escape closes a submenu, and otherwise the whole menu.
      if (!menu_back(self->menu)) {
        bar_close_menu(self);
      }
      break;
    case KEY_CODE_DELETE:
      // Remove the focused element of the custom content (e.g. dismiss a notification).
      if (menu_key_delete(self->menu) == MENU_ACTIVATION_CLOSE) {
        bar_close_menu(self);
      }
      break;
    case KEY_CODE_LEFT:
      // A selected slider item takes the key, and in a submenu the key goes back to the parent.
      // Otherwise the custom content handles it (e.g. the calendar).
      if (!menu_key_adjust(self->menu, -1) && !menu_back(self->menu)) {
        menu_navigate(self->menu, MENU_CONTENT_NAV_PREV);
      }
      break;
    case KEY_CODE_RIGHT:
      if (!menu_key_adjust(self->menu, 1)) {
        menu_navigate(self->menu, MENU_CONTENT_NAV_NEXT);
      }
      break;
    case KEY_CODE_HOME:
      menu_navigate(self->menu, MENU_CONTENT_NAV_HOME);
      break;
    case KEY_CODE_NONE: {
      // Forward typed text to the menu's widget (e.g. type-to-search in the launch menu). The
      // widget may close the menu.
      if (event->text[0] == 0 || event->ctrl || event->alt || event->super ||
          is_whitespace_only(event->text)) {
        break;
      }
      widget_t* widget = menu_get_widget(self->menu);
      if (widget != NULL && widget->on_text != NULL) {
        widget->on_text(widget, event->text);
      }
      break;
    }
    default:
      break;
  }
}

widget_t* bar_widget_for_active_menu(bar_t* self) {
  if (self == NULL) {
    return NULL;
  }
  return menu_get_widget(self->menu);
}

void bar_open_item(bar_t* self, enum bar_item_t item) {
  if (self == NULL) {
    return;
  }

  widget_t* widget = NULL;
  switch (item) {
    case BAR_ITEM_LAUNCH_MENU:
      widget = self->widgets[BAR_LAUNCH_WIDGET];
      break;
    case BAR_ITEM_CLOCK_MENU:
      widget = self->widgets[BAR_CLOCK_WIDGET];
      break;
    case BAR_ITEM_NOTIFY_MENU:
      widget = self->widgets[BAR_NOTIFY_WIDGET];
      break;
    case BAR_ITEM_BRIGHTNESS_MENU:
      widget = self->widgets[BAR_BRIGHTNESS_WIDGET];
      break;
    case BAR_ITEM_AUDIO_MENU:
      widget = self->widgets[BAR_AUDIO_WIDGET];
      break;
    case BAR_ITEM_BLUETOOTH_MENU:
      widget = self->widgets[BAR_BLUETOOTH_WIDGET];
      break;
    case BAR_ITEM_NETWORK_MENU:
      widget = self->widgets[BAR_NETWORK_WIDGET];
      break;
    case BAR_ITEM_BATTERY_MENU:
      widget = self->widgets[BAR_BATTERY_WIDGET];
      break;
    case BAR_ITEM_SESSION_MENU:
      widget = self->widgets[BAR_SESSION_WIDGET];
      break;
    case BAR_ITEM_LAUNCHER:
      if (self->widgets[BAR_LAUNCH_WIDGET] == NULL) {
        LOG_WARN("toggle: launch widget not available");
        return;
      }
      launch_widget_open_search(self->widgets[BAR_LAUNCH_WIDGET]);
      return;
    case BAR_ITEM_FILE_LAUNCHER:
      if (self->widgets[BAR_LAUNCH_WIDGET] == NULL) {
        LOG_WARN("toggle: launch widget not available");
        return;
      }
      launch_widget_open_files(self->widgets[BAR_LAUNCH_WIDGET]);
      return;
  }

  if (widget == NULL) {
    LOG_WARN("toggle: widget not available");
    return;
  }

  // The menu is placed relative to the widget, so it can only be opened while the widget is shown
  // (e.g. the battery widget is hidden on systems without a battery).
  if (widget->x2 <= widget->x1) {
    LOG_INFO("toggle: widget not shown");
    return;
  }
  bar_open_menu(self, widget);
}

bool bar_control(bar_t* self, const control_t* control) {
  if (self == NULL || control == NULL) {
    return false;
  }
  switch (control->target) {
    case CONTROL_TARGET_VOLUME:
    case CONTROL_TARGET_MIC:
      return audio_widget_control(self->widgets[BAR_AUDIO_WIDGET], control);
    case CONTROL_TARGET_BRIGHTNESS:
      return brightness_widget_control(self->widgets[BAR_BRIGHTNESS_WIDGET], control);
  }
  return false;
}

bool bar_close_item(bar_t* self, enum bar_item_t item) {
  if (self == NULL) {
    return false;
  }

  widget_t* widget = NULL;
  switch (item) {
    case BAR_ITEM_LAUNCH_MENU:
      widget = self->widgets[BAR_LAUNCH_WIDGET];
      break;
    case BAR_ITEM_CLOCK_MENU:
      widget = self->widgets[BAR_CLOCK_WIDGET];
      break;
    case BAR_ITEM_NOTIFY_MENU:
      widget = self->widgets[BAR_NOTIFY_WIDGET];
      break;
    case BAR_ITEM_BRIGHTNESS_MENU:
      widget = self->widgets[BAR_BRIGHTNESS_WIDGET];
      break;
    case BAR_ITEM_AUDIO_MENU:
      widget = self->widgets[BAR_AUDIO_WIDGET];
      break;
    case BAR_ITEM_BLUETOOTH_MENU:
      widget = self->widgets[BAR_BLUETOOTH_WIDGET];
      break;
    case BAR_ITEM_NETWORK_MENU:
      widget = self->widgets[BAR_NETWORK_WIDGET];
      break;
    case BAR_ITEM_BATTERY_MENU:
      widget = self->widgets[BAR_BATTERY_WIDGET];
      break;
    case BAR_ITEM_SESSION_MENU:
      widget = self->widgets[BAR_SESSION_WIDGET];
      break;
    case BAR_ITEM_LAUNCHER:
      if (self->launcher == NULL || launcher_mode(self->launcher) != LAUNCHER_MODE_APPS) {
        return false;
      }
      bar_close_launcher(self);
      return true;
    case BAR_ITEM_FILE_LAUNCHER:
      if (self->launcher == NULL || launcher_mode(self->launcher) != LAUNCHER_MODE_FILES) {
        return false;
      }
      bar_close_launcher(self);
      return true;
  }

  if (widget == NULL || self->menu == NULL || menu_get_widget(self->menu) != widget) {
    return false;
  }
  bar_close_menu(self);
  return true;
}
