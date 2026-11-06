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

typedef enum {
  MENU_SYMBOL_NONE = 0,
  MENU_SYMBOL_ON,
  MENU_SYMBOL_OFF,
  MENU_SYMBOL_CHECK,
  MENU_SYMBOL_SEARCH,
  MENU_SYMBOL_LOCK,
  MENU_SYMBOL_COUNT,  ///< Number of symbols (including MENU_SYMBOL_NONE).
} menu_symbol_t;

/// @brief What the menu should do after a menu item action has been invoked.
typedef enum {
  MENU_ITEM_BEHAVIOR_CLOSE = 0,  ///< Close the menu (default).
  MENU_ITEM_BEHAVIOR_STAY_OPEN,  ///< Keep the menu open (e.g. for toggles).
} menu_item_behavior_t;

typedef struct {
  const char* caption;            ///< Translatable item caption. NULL on the sentinel (last) item.
  menu_action_t action;           ///< Callback invoked when the item is clicked.
  void* user_data;                ///< Opaque user data passed to action callback.
  menu_symbol_t symbol;           ///< Optional graphical symbol (to the right of the caption).
  bool enabled;                   ///< Whether the item is selectable (and drawn non-dimmed).
  menu_item_behavior_t behavior;  ///< What to do with the menu after the action has run.
} menu_item_t;

typedef struct menu_items_s {
  menu_item_t* items;  ///< An array of menu items.
  int capacity;        ///< Max number of menu items.
  int size;            ///< Actual number of menu items.
} menu_items_t;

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

/// @brief Append a menu item to a menu items instance.
/// @param self The menu items instance.
/// @param caption The menu item caption.
/// @param action The menu item action.
/// @param symbol The graphical symbol for the menu item (MENU_SYMBOL_NONE for no symbol).
/// @param user_data Opaque user data passed to the action callback.
static inline void menu_items_append(menu_items_t* self,
                                     const char* caption,
                                     menu_action_t action,
                                     void* user_data,
                                     menu_symbol_t symbol) {
  if (self == NULL || self->size >= self->capacity) {
    return;
  }
  self->items[self->size] = (menu_item_t){.caption = caption,
                                          .action = action,
                                          .user_data = user_data,
                                          .symbol = symbol,
                                          .enabled = true,
                                          .behavior = MENU_ITEM_BEHAVIOR_CLOSE};
  self->size++;
}

#endif  // MINIBAR_MENU_ITEMS_H_
