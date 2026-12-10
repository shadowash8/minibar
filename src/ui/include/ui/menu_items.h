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

#ifndef MINIBAR_MENU_ITEMS_H_
#define MINIBAR_MENU_ITEMS_H_

#include <stdbool.h>
#include <stddef.h>

// Forward declaration (menu_action_t only uses widget_t*).
typedef struct widget_s widget_t;

typedef void (*menu_action_t)(widget_t* self, void* user_data);

/// @brief Callback invoked when a slider item changes its value.
/// @param self The widget that owns the menu.
/// @param user_data Opaque user data of the item.
/// @param value The new slider value (within the item's min/max range).
typedef void (*menu_slider_action_t)(widget_t* self, void* user_data, int value);

/// @brief The kind of a menu item.
typedef enum {
  MENU_ITEM_TEXT = 0,   ///< A regular (clickable) text item.
  MENU_ITEM_SEPARATOR,  ///< A separator line.
  MENU_ITEM_SLIDER,     ///< A horizontal slider (see menu_items_append_slider()).
} menu_item_type_t;

typedef enum {
  MENU_SYMBOL_NONE = 0,  ///< No symbol at all (takes zero horizontal space).
  MENU_SYMBOL_BLANK,     ///< A blank symbol (takes up horizontal space but is invisible).
  MENU_SYMBOL_ON,        ///< An option/toggle that is on.
  MENU_SYMBOL_OFF,       ///< An option/toggle that is off.
  MENU_SYMBOL_CHECK,     ///< An item that is selected.
  MENU_SYMBOL_SEARCH,    ///< A search icon (magnifying glass).
  MENU_SYMBOL_LOCK,      ///< A lock icon (padlock).
  MENU_SYMBOL_SUSPEND,   ///< A suspend icon (circle with a pause symbol).
  MENU_SYMBOL_RESTART,   ///< A restart icon (circular arrow).
  MENU_SYMBOL_POWER,     ///< A power off icon.
  MENU_SYMBOL_SUBMENU,   ///< A chevron that indicates a submenu.
  MENU_SYMBOL_COUNT,     ///< Number of symbols (including MENU_SYMBOL_NONE).
} menu_symbol_t;

/// @brief What the menu should do after a menu item action has been invoked.
typedef enum {
  MENU_ITEM_BEHAVIOR_CLOSE = 0,  ///< Close the menu (default).
  MENU_ITEM_BEHAVIOR_STAY_OPEN,  ///< Keep the menu open (e.g. for toggles).
} menu_item_behavior_t;

struct menu_items_s;
typedef struct menu_items_s menu_items_t;

typedef struct {
  menu_item_type_t type;          ///< The kind of item.
  const char* caption;            ///< Translatable item caption (NULL for sliders).
  menu_action_t action;           ///< Callback invoked when a text item is clicked.
  menu_action_t select_action;    ///< Callback invoked when the item becomes selected.
  void* user_data;                ///< Opaque user data passed to the action callbacks.
  const char* icon;               ///< Optional icon name (to the left of the caption).
  bool show_icon;                 ///< Whether to show an icon.
  menu_symbol_t symbol;           ///< Optional graphical symbol (to the right of the caption).
  bool enabled;                   ///< Whether the item is selectable (and drawn non-dimmed).
  menu_item_behavior_t behavior;  ///< What to do with the menu after the action has run.
  menu_items_t* submenu;          ///< A submenu that is opened instead of an action (or NULL).

  // Slider items only.
  menu_slider_action_t slider_action;  ///< Callback invoked when the slider value changes.
  int value;                           ///< The current slider value (shown by the menu).
  int min_value;                       ///< The lowest slider value.
  int max_value;                       ///< The highest slider value.
  int step;                            ///< Value change per wheel step or key press.
} menu_item_t;

struct menu_items_s {
  menu_item_t* items;  ///< An array of menu items.
  int capacity;        ///< Max number of menu items.
  int size;            ///< Actual number of menu items.
};

/// @brief Create a menu items instance.
/// @param self The menu items instance.
/// @param capacity The maximum number of menu items that the instance can hold.
/// @returns a new menu items instance, or NULL on failure.
menu_items_t* menu_items_create(int capacity);

/// @brief Destroy a menuitems instance.
/// @param self The menu items instance.
void menu_items_destroy(menu_items_t* self);

/// @brief Clear a menuitems instance.
/// @param self The menu items instance.
void menu_items_clear(menu_items_t* self);

/// @brief Set whether a menu item is enabled (selectable).
/// @param self The menu items instance.
/// @param index The index of the menu item.
/// @param enabled Whether the menu item is enabled.
void menu_items_set_enabled(menu_items_t* self, int index, bool enabled);

/// @brief Set what the menu should do after a menu item's action has been invoked.
/// @param self The menu items instance.
/// @param index The index of the menu item.
/// @param behavior The behavior (close the menu, or keep it open).
void menu_items_set_behavior(menu_items_t* self, int index, menu_item_behavior_t behavior);

/// @brief Set the callback invoked when a menu item becomes selected.
///
/// The selection follows the pointer and can also be moved with the keyboard. This can be used to
/// prepare for an interaction (e.g. to warm up an audio stream). The callback must not destroy the
/// menu.
/// @param self The menu items instance.
/// @param index The index of the menu item.
/// @param action The callback (may be NULL).
void menu_items_set_select_action(menu_items_t* self, int index, menu_action_t action);

/// @brief Mark a menu item as showing an icon.
///
/// The icon is shown to the left of the caption and is resolved by the menu's icon cache. If
/// @p icon is NULL or empty, the cache's generic icon is shown. The string is borrowed and must
/// remain valid for as long as the item is in use. The icon is ignored for separators and sliders.
/// @param self The menu items instance.
/// @param index The index of the menu item.
/// @param icon The icon name or path, or NULL for the generic icon.
void menu_items_set_icon(menu_items_t* self, int index, const char* icon);

/// @brief Append a text menu item to a menu items instance.
///
/// The caption "-" appends a separator line instead.
/// @param self The menu items instance.
/// @param caption The menu item caption.
/// @param action The menu item action.
/// @param user_data Opaque user data passed to the action callback.
/// @param symbol The graphical symbol for the menu item (MENU_SYMBOL_NONE for no symbol).
void menu_items_append(menu_items_t* self,
                       const char* caption,
                       menu_action_t action,
                       void* user_data,
                       menu_symbol_t symbol);

/// @brief Append a submenu item to a menu items instance.
///
/// Clicking the item opens the submenu instead of invoking an action. The submenu is owned by this
/// instance and is destroyed by menu_items_destroy() (and menu_items_clear()).
/// @param self The menu items instance.
/// @param caption The menu item caption.
/// @param submenu The submenu items (ownership is transferred).
void menu_items_append_submenu(menu_items_t* self, const char* caption, menu_items_t* submenu);

/// @brief Append a slider menu item to a menu items instance.
///
/// The menu shows @p value as the slider position, so the widget must report its current value on
/// every get_menu_items() call. Dragging the slider, scrolling over it or pressing left/right
/// while it is selected invokes @p action with the new value. The menu stays open after a slider
/// action.
/// @param self The menu items instance.
/// @param action The callback invoked with the new value.
/// @param user_data Opaque user data passed to the action callback.
/// @param value The current value (clamped to the min/max range).
/// @param min_value The lowest value.
/// @param max_value The highest value (must be greater than @p min_value).
/// @param step The value change per wheel step or key press (at least 1).
void menu_items_append_slider(menu_items_t* self,
                              menu_slider_action_t action,
                              void* user_data,
                              int value,
                              int min_value,
                              int max_value,
                              int step);

#endif  // MINIBAR_MENU_ITEMS_H_
