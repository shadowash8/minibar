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

#include "bar.h"

#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include <wayland-client.h>

#include "dialog.h"
#include "gfx/gfx.h"
#include "gfx/icon.h"
#include "gfx/icon_makers.h"
#include "gfx/text_renderer.h"
#include "menu.h"

#include "widgets/battery_widget.h"
#include "widgets/clock_widget.h"
#include "widgets/launch_widget.h"
#include "widgets/network_widget.h"
#include "widgets/power_widget.h"

#define LOG_MODULE "bar"
#define LOG_ENABLE_DBG 0
#include "log.h"

#define NUM_WIDGETS 5

struct bar_s {
  const config_t* cfg;             // Application configuration.
  int unscaled_height;             // Unscaled bar height (from configuration).
  int scale;                       // The scale factor.
  int width;                       // Scaled bar width.
  int height;                      // Scaled bar height.
  widget_t* widgets[NUM_WIDGETS];  // All widgets.
  widget_t* launch_widget;         // The launch widget (also stored in widgets[]).
  text_renderer_t* txt;            // FreeType text renderer for the bar.
  text_renderer_t* menu_txt;       // FreeType text renderer for menus.
  int font_size;                   // Size of the bar font.
  char* font_name;                 // Name of the font used by the text renderers.
  bool force_redraw;               // Force a redraw on the next dirty check.
  int output_height;               // Output height in logical pixels.

  icon_t* focus_left_icon;
  icon_t* focus_right_icon;
  icon_t* menu_symbol_icons[MIS_COUNT];  // Indexed by menu_item_symbol_t (MIS_NONE unused).
  bool focused;
  int mouse_x;
  int mouse_y;
  bool got_mouse_event;

  struct wl_compositor* compositor;
  struct zwlr_layer_shell_v1* layer_shell;
  struct wl_shm* shm;
  menu_t* menu;
  bool menu_focused;
  dialog_t* dialog;
  bool dialog_focused;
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

//-------------------------------------------------------------------------------------------------
// Dialog factory (called by widgets through dialog_factory_t).
//-------------------------------------------------------------------------------------------------

static void bar_open_dialog_via_factory(dialog_factory_t* factory,
                                        enum dialog_kind_t kind,
                                        const char* question,
                                        dialog_callback_t callback,
                                        void* user_data) {
  if (factory == NULL) {
    return;
  }
  bar_t* self = (bar_t*)factory->bar_ptr;

  if (self == NULL || question == NULL) {
    return;
  }

  // Close any existing menu first.
  bar_close_menu(self);

  // Close any existing dialog first.
  bar_close_dialog(self);

  // Center the dialog on the output.
  int center_x = self->width / 2;
  int center_y = self->output_height / 2;

  self->dialog = dialog_create(self->compositor,
                               self->layer_shell,
                               NULL,
                               self->shm,
                               center_x,
                               center_y,
                               self->menu_txt,
                               self->cfg,
                               kind,
                               question,
                               callback,
                               user_data);
}

//-------------------------------------------------------------------------------------------------
// Private functions.
//-------------------------------------------------------------------------------------------------

// (Re)create the menu item symbol icons from the current menu font size.
static void bar_refresh_menu_symbol_icons(bar_t* self) {
  for (int i = 0; i < MIS_COUNT; ++i) {
    icon_destroy(self->menu_symbol_icons[i]);
    self->menu_symbol_icons[i] = NULL;
  }

  const int menu_font_size = (self->height * MENU_FONT_SIZE_PERC + 50) / 100;
  if (menu_font_size < 1) {
    return;
  }

  const int h = menu_font_size;
  const int w = (menu_font_size * MENU_SYMBOL_ASPECT_PERC + 50) / 100;
  self->menu_symbol_icons[MIS_ON] = make_onoff_icon(w, h, true);
  self->menu_symbol_icons[MIS_OFF] = make_onoff_icon(w, h, false);
  self->menu_symbol_icons[MIS_CHECK] = make_check_icon(h, h);
  self->menu_symbol_icons[MIS_SEARCH] = make_search_icon(h, h);
}

// Recreate the text renderers and the widgets from the current configuration. Assumes
// self->font_size has already been set.
static void bar_recreate_text_and_widgets(bar_t* self) {
  // Create/recreate bar text renderer.
  text_renderer_destroy(self->txt);
  self->txt = text_renderer_create(self->cfg->theme_font, self->font_size);
  if (self->txt == NULL) {
    LOG_WARN("failed to create text renderer");
    return;
  }

  // Create/recreate menu text renderer.
  int menu_font_size = (self->height * MENU_FONT_SIZE_PERC + 50) / 100;
  text_renderer_destroy(self->menu_txt);
  self->menu_txt = text_renderer_create(self->cfg->theme_font, menu_font_size);

  // Remember which font the renderers were created from.
  free(self->font_name);
  self->font_name = strdup(self->cfg->theme_font);

  // Recreate the widgets (they need the correct text renderer instance).
  for (int k = 0; k < NUM_WIDGETS; ++k) {
    widget_t* widget = self->widgets[k];
    if (widget != NULL) {
      widget->destroy(widget);
    }
  }
  int widget_idx = 0;
  self->widgets[widget_idx] = launch_widget_create(self->cfg, self->txt, WIDGET_CLUSTER_LEFT);
  self->launch_widget = self->widgets[widget_idx];
  self->widgets[widget_idx]->dialog_factory = (dialog_factory_t){
      .open = &bar_open_dialog_via_factory,
      .bar_ptr = self,
  };
  widget_idx++;

  self->widgets[widget_idx] = clock_widget_create(self->cfg, self->txt, WIDGET_CLUSTER_CENTER);
  self->widgets[widget_idx]->dialog_factory = (dialog_factory_t){
      .open = &bar_open_dialog_via_factory,
      .bar_ptr = self,
  };
  widget_idx++;

  self->widgets[widget_idx] = power_widget_create(self->cfg, self->txt, WIDGET_CLUSTER_RIGHT);
  self->widgets[widget_idx]->dialog_factory = (dialog_factory_t){
      .open = &bar_open_dialog_via_factory,
      .bar_ptr = self,
  };
  widget_idx++;

  self->widgets[widget_idx] = battery_widget_create(self->cfg, self->txt, WIDGET_CLUSTER_RIGHT);
  self->widgets[widget_idx]->dialog_factory = (dialog_factory_t){
      .open = &bar_open_dialog_via_factory,
      .bar_ptr = self,
  };
  widget_idx++;

  self->widgets[widget_idx] = network_widget_create(self->cfg, self->txt, WIDGET_CLUSTER_RIGHT);
  self->widgets[widget_idx]->dialog_factory = (dialog_factory_t){
      .open = &bar_open_dialog_via_factory,
      .bar_ptr = self,
  };
  widget_idx++;

  // Refresh the menu symbols (their size depends on the menu font size).
  bar_refresh_menu_symbol_icons(self);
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

  const bool font_name_changed =
      (self->font_name == NULL) || (strcmp(self->font_name, self->cfg->theme_font) != 0);

  if (font_size != self->font_size || font_name_changed) {
    self->font_size = font_size;
    bar_recreate_text_and_widgets(self);
  }
}

// (Re)create the rounded focus indicator icons from the current bar height.
static void bar_refresh_focus_icons(bar_t* self) {
  icon_destroy(self->focus_left_icon);
  icon_destroy(self->focus_right_icon);

  int h = (self->unscaled_height * FOCUS_HEIGHT_PERC + 50) / 100;
  int w = (h + 1) >> 1;
  float r = (float)w;
  self->focus_left_icon = make_disc_icon(w, h, w, h / 2, r);
  self->focus_right_icon = make_disc_icon(w, h, -1, h / 2, r);
}

bool bar_reconfigure(bar_t* self) {
  if (self == NULL) {
    return false;
  }

  // Close any transient UI (its widgets are about to be refreshed/recreated).
  bar_close_menu(self);
  bar_close_dialog(self);

  // A changed bar height affects the focus indicator icons.
  const bool height_changed = (self->unscaled_height != self->cfg->theme_height);
  if (height_changed) {
    self->unscaled_height = self->cfg->theme_height;
    bar_refresh_focus_icons(self);
  }

  // A changed font requires new text renderers, which in turn requires recreating the widgets (they
  // reference the text renderer). Otherwise, let the widgets refresh their own config-derived
  // state.
  const bool font_name_changed =
      (self->font_name == NULL) || (strcmp(self->font_name, self->cfg->theme_font) != 0);
  if (font_name_changed) {
    bar_refresh_font(self);
  } else {
    for (int k = 0; k < NUM_WIDGETS; ++k) {
      widget_t* widget = self->widgets[k];
      if (widget != NULL && widget->reconfigure != NULL) {
        widget->reconfigure(widget);
      }
    }
  }

  // Make sure the new theme is applied even if the dimensions have not changed.
  self->force_redraw = true;

  return height_changed;
}

//-------------------------------------------------------------------------------------------------
// Public API.
//-------------------------------------------------------------------------------------------------

bar_t* bar_create(const config_t* cfg,
                  struct wl_compositor* compositor,
                  struct zwlr_layer_shell_v1* layer_shell,
                  struct wl_shm* shm) {
  if (cfg == NULL) {
    LOG_ERR("no configuration specified");
    return NULL;
  }

  bar_t* self = (bar_t*)malloc(sizeof(*self));
  if (self == NULL) {
    goto err;
  }

  *self = (bar_t){
      .cfg = cfg,
      .compositor = compositor,
      .layer_shell = layer_shell,
      .shm = shm,
      .unscaled_height = cfg->theme_height,
      .scale = -1,
      .width = -1,
      .height = -1,
      .font_size = -1,
      .font_name = NULL,
      .force_redraw = false,
  };

  // Create the widget focus icons (rounded edges).
  bar_refresh_focus_icons(self);

  return self;

err:
  free(self);
  return NULL;
}

void bar_destroy(bar_t* self) {
  if (self == NULL) {
    return;
  }

  bar_close_menu(self);
  bar_close_dialog(self);

  for (int k = 0; k < NUM_WIDGETS; ++k) {
    widget_t* widget = self->widgets[k];
    if (widget != NULL) {
      widget->destroy(widget);
    }
  }
  self->launch_widget = NULL;

  text_renderer_destroy(self->txt);
  text_renderer_destroy(self->menu_txt);
  icon_destroy(self->focus_left_icon);
  icon_destroy(self->focus_right_icon);
  for (int i = 0; i < MIS_COUNT; ++i) {
    icon_destroy(self->menu_symbol_icons[i]);
  }
  free(self->font_name);
  free(self);
}

int bar_unscaled_height(bar_t* self) {
  if (self == NULL) {
    return 0;
  }

  return self->unscaled_height;
}

void bar_set_output_size(bar_t* self, int width, int height) {
  if (self == NULL) {
    return;
  }
  (void)width;
  self->output_height = height;
}

bool bar_is_animating(bar_t* self) {
  if (self == NULL) {
    return false;
  }

  // TODO(m): If we add animations we should also return true if any animations are still active.
  return (self->focused || self->got_mouse_event);
}

bool bar_check_dirty(bar_t* self, int width, int height, int scale) {
  if (self == NULL) {
    return false;
  }

  bool need_redraw = false;

  // If dimensions have changed, refresh the font and force a redraw.
  if (self->width != width || self->height != height || self->scale != scale) {
    self->width = width;
    self->height = height;
    self->scale = scale;
    bar_refresh_font(self);
    need_redraw = true;
  }

  // Update widget state; check if any widget needs to be redrawn.
  for (int k = 0; k < NUM_WIDGETS; ++k) {
    if (self->widgets[k] != NULL) {
      need_redraw |= self->widgets[k]->update(self->widgets[k]);
    }
  }

  // If we had a mouse event we may need to redraw.
  if (self->got_mouse_event) {
    need_redraw = true;
    self->got_mouse_event = false;
  }

  // If the configuration changed we may need to redraw (e.g. new theme colors).
  if (self->force_redraw) {
    need_redraw = true;
    self->force_redraw = false;
  }

  return need_redraw;
}

void bar_draw(bar_t* self, image_t* img) {
  if (self == NULL || img == NULL) {
    return;
  }

  // Calculate the widget spacing in pixels.
  const int widget_spacing = (img->height * WIDGET_SPACING_PERC + 50) / 100;

  // Clear the background.
  gfx_fill_vertical_gradient(img, self->cfg->theme_color_bg1, self->cfg->theme_color_bg2);

  // Draw focus highlights.
  // TODO(m): Add animation.
  if (self->focused) {
    for (int k = 0; k < NUM_WIDGETS; ++k) {
      widget_t* widget = self->widgets[k];
      if (widget == NULL || !widget->clickable) {
        continue;
      }
      int sensitivity_pad = (self->height * WIDGET_SPACING_PERC + 100) / 200;
      int sensitivity_x1 = widget->x1 - sensitivity_pad;
      int sensitivity_x2 = widget->x2 + sensitivity_pad;
      if (sensitivity_x1 <= self->mouse_x && self->mouse_x < sensitivity_x2) {
        const uint32_t color = self->cfg->theme_color_focus;

        // Geometry.
        int focus_height = (self->height * FOCUS_HEIGHT_PERC + 50) / 100;
        int focus_y0 = (self->height - focus_height + 1) / 2;

        // Left rounded edge.
        gfx_draw_icon(
            img, widget->x1 - self->focus_left_icon->width, focus_y0, self->focus_left_icon, color);

        // Middle filled rect.
        gfx_fill_rect(img, widget->x1, focus_y0, widget->x2 - widget->x1, focus_height, color);

        // Right rounded edge.
        gfx_draw_icon(img, widget->x2, focus_y0, self->focus_right_icon, color);
      }
    }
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

  // Draw the centered widgets.
  {
    // TODO(m): We should pass widget anchoring to the draw() call (center, left, right).
    int x_pos = self->width / 2;
    for (int k = 0; k < NUM_WIDGETS; ++k) {
      widget_t* widget = self->widgets[k];
      if (widget != NULL && widget->cluster == WIDGET_CLUSTER_CENTER &&
          widget->draw(widget, img, x_pos)) {
        x_pos = widget->x1 - widget_spacing;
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
}

//-------------------------------------------------------------------------------------------------
// Menu management.
//-------------------------------------------------------------------------------------------------

void bar_open_menu(bar_t* self, widget_t* widget, struct wl_output* output, int output_width) {
  if (self == NULL || widget == NULL) {
    return;
  }

  // Close any existing dialog first.
  bar_close_dialog(self);

  // Close any existing menu first.
  bar_close_menu(self);

  self->menu = menu_create(self->compositor,
                           self->layer_shell,
                           output,
                           self->shm,
                           widget,
                           output_width,
                           self->menu_txt,
                           self->cfg,
                           (const icon_t* const*)self->menu_symbol_icons);
}

void bar_close_menu(bar_t* self) {
  if (self != NULL && self->menu != NULL) {
    menu_destroy(self->menu);
    self->menu = NULL;
    self->menu_focused = false;
  }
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

void bar_menu_pointer_enter(bar_t* self, int x, int y) {
  if (self != NULL && self->menu != NULL) {
    menu_pointer_enter(self->menu, x, y);
    menu_pointer_move(self->menu, x, y);
  }
}

void bar_menu_pointer_move(bar_t* self, int x, int y) {
  if (self != NULL && self->menu != NULL) {
    menu_pointer_move(self->menu, x, y);
  }
}

void bar_menu_pointer_click(bar_t* self, enum mouse_button_t button, bool press) {
  if (self != NULL && self->menu != NULL) {
    menu_pointer_click(self->menu, button, press);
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
// Confirmation dialog management.
//-------------------------------------------------------------------------------------------------

void bar_close_dialog(bar_t* self) {
  if (self != NULL && self->dialog != NULL) {
    dialog_destroy(self->dialog);
    self->dialog = NULL;
    self->dialog_focused = false;
  }
}

bool bar_has_dialog(bar_t* self) {
  return self != NULL && self->dialog != NULL;
}

struct wl_surface* bar_dialog_surface(bar_t* self) {
  if (self == NULL || self->dialog == NULL) {
    return NULL;
  }
  return dialog_get_surface(self->dialog);
}

void bar_dialog_pointer_enter(bar_t* self, int x, int y) {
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

void bar_dialog_pointer_move(bar_t* self, int x, int y) {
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
  self->got_mouse_event = true;
}

void bar_pointer_leave(bar_t* self) {
  if (self == NULL) {
    return;
  }
  self->focused = false;
  self->got_mouse_event = true;
}

void bar_pointer_move(bar_t* self, int x, int y) {
  if (self == NULL) {
    return;
  }
  self->mouse_x = x;
  self->mouse_y = y;
  self->got_mouse_event = true;
}

void bar_pointer_click(bar_t* self, enum mouse_button_t button, bool press) {
  (void)button;
  (void)press;

  if (self == NULL) {
    return;
  }
  // TODO(m): Implement me!
  self->got_mouse_event = true;
}

void bar_key(bar_t* self, enum key_t key) {
  if (self == NULL) {
    return;
  }

  if (self->dialog != NULL) {
    switch (key) {
      case KEY_CODE_LEFT:
        dialog_key_left(self->dialog);
        break;
      case KEY_CODE_RIGHT:
        dialog_key_right(self->dialog);
        break;
      case KEY_CODE_ENTER:
        // Activate the focused button and close the dialog (if a button was activated).
        if (dialog_key_activate(self->dialog)) {
          bar_close_dialog(self);
        }
        break;
      case KEY_CODE_ESCAPE:
        // Closing without a response cancels the dialog.
        bar_close_dialog(self);
        break;
      default:
        break;
    }
    return;
  }

  if (self->menu == NULL) {
    return;
  }

  switch (key) {
    case KEY_CODE_UP:
      menu_key_up(self->menu);
      break;
    case KEY_CODE_DOWN:
      menu_key_down(self->menu);
      break;
    case KEY_CODE_ENTER:
      // Activate the selected item and close the menu (if an item was activated).
      if (menu_key_activate(self->menu)) {
        bar_close_menu(self);
      }
      break;
    case KEY_CODE_ESCAPE:
      bar_close_menu(self);
      break;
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

widget_t* bar_widget_at_pos(bar_t* self, int x) {
  if (self == NULL) {
    return NULL;
  }
  const int sensitivity_pad = (self->height * WIDGET_SPACING_PERC + 100) / 200;
  for (int k = 0; k < NUM_WIDGETS; ++k) {
    widget_t* widget = self->widgets[k];
    if (widget == NULL || !widget->clickable) {
      continue;
    }
    int sx1 = widget->x1 - sensitivity_pad;
    int sx2 = widget->x2 + sensitivity_pad;
    if (sx1 <= x && x < sx2) {
      return widget;
    }
  }
  return NULL;
}

widget_t* bar_launch_widget(bar_t* self) {
  if (self == NULL) {
    return NULL;
  }
  return self->launch_widget;
}
