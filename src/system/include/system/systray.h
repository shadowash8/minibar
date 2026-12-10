//-------------------------------------------------------------------------------------------------
// Copyright (c) 2026 A S H (shadowash8)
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

#ifndef MINIBAR_SYSTRAY_H_
#define MINIBAR_SYSTRAY_H_

#include <stdbool.h>
#include <stdint.h>

/// @brief The maximum number of tray items that are tracked.
#define SYSTRAY_MAX_ITEMS 32

/// @brief The size of a tray item title, including the terminating NUL.
#define SYSTRAY_TITLE_SIZE 128

/// @brief The size of an icon name, including the terminating NUL.
#define SYSTRAY_ICON_NAME_SIZE 128

/// @brief The size of a menu item label, including the terminating NUL.
#define SYSTRAY_LABEL_SIZE 160

/// @brief A tray menu item (from com.canonical.dbusmenu).
typedef struct systray_menu_item_s {
  int id;                                  ///< The DBusMenu item id.
  char label[SYSTRAY_LABEL_SIZE];          ///< The display label (mnemonics removed).
  char icon_name[SYSTRAY_ICON_NAME_SIZE];  ///< An optional icon name.
  bool enabled;                            ///< Whether the item can be activated.
  bool separator;                          ///< Whether the item is a separator.
  bool checked;                            ///< Whether a toggle item is checked.
  bool is_toggle;                          ///< Whether the item is a toggle.
  bool has_submenu;                        ///< Whether the item has children.
  int num_children;                        ///< The number of child items.
  struct systray_menu_item_s* children;    ///< The child items (owned by the service).
} systray_menu_item_t;

/// @brief A tray item (a StatusNotifierItem).
///
/// The strings and arrays are owned by the service. They remain valid until the next call to
/// systray_get_items(), systray_update() or systray_destroy().
typedef struct {
  int id;                                            ///< A stable id (for matching updates).
  char title[SYSTRAY_TITLE_SIZE];                    ///< The item title.
  char icon_name[SYSTRAY_ICON_NAME_SIZE];            ///< The icon name.
  char attention_icon_name[SYSTRAY_ICON_NAME_SIZE];  ///< The attention icon name.
  bool needs_attention;                              ///< Whether the item needs attention.
  bool has_menu;                                     ///< Whether the item exports a DBusMenu.
  bool item_is_menu;                                 ///< Whether activation opens a menu.
  int icon_width;                                    ///< Width of the icon pixmap (0 if none).
  int icon_height;                                   ///< Height of the icon pixmap (0 if none).
  const uint8_t* icon_pixels;                        ///< Premultiplied BGRA pixmap (or NULL).
  int attention_icon_width;                          ///< Width of the attention pixmap (0 if none).
  int attention_icon_height;              ///< Height of the attention pixmap (0 if none).
  const uint8_t* attention_icon_pixels;   ///< Premultiplied BGRA attention pixmap (or NULL).
  uint64_t icon_serial;                   ///< Changes when the icon changes.
  uint64_t menu_generation;               ///< Changes when the menu changes.
  int num_menu_items;                     ///< The number of top-level menu items.
  const systray_menu_item_t* menu_items;  ///< The top-level menu items.
} systray_item_t;

/// @brief The tray service (a StatusNotifierWatcher and host).
typedef struct systray_s systray_t;

/// @brief Create the tray service.
///
/// All callers share one reference counted instance, so the first call opens the session bus and
/// the last call destroys it.
/// @returns the tray service, or NULL on failure.
systray_t* systray_create(void);

/// @brief Destroy a reference to the tray service.
/// @param self The tray service (may be NULL).
void systray_destroy(systray_t* self);

/// @brief Handle what is driven by time.
///
/// This services the D-Bus connection and requests a wake-up for the next thing that is due.
/// @param self The tray service.
/// @param now_ms The current monotonic time in milliseconds (see time_now_ms()).
void systray_update(systray_t* self, uint64_t now_ms);

/// @brief Get the tray items.
///
/// The returned items are sorted by registration order. The pointers remain valid until the next
/// call to systray_get_items(), systray_update() or systray_destroy().
/// @param self The tray service.
/// @param[out] items The tray items.
/// @returns the number of tray items.
int systray_get_items(systray_t* self, const systray_item_t** items);

/// @brief Request an asynchronous refresh of an item's DBusMenu.
/// @param self The tray service.
/// @param index The item index (see systray_get_items()).
void systray_request_menu(systray_t* self, int index);

/// @brief Activate a tray item (usually a left click).
/// @param self The tray service.
/// @param index The item index.
void systray_activate(systray_t* self, int index);

/// @brief Activate a tray item with the secondary action (usually a middle click).
/// @param self The tray service.
/// @param index The item index.
void systray_secondary_activate(systray_t* self, int index);

/// @brief Ask an item to show its context menu (usually a right click on items without a DBusMenu).
/// @param self The tray service.
/// @param index The item index.
void systray_context_menu(systray_t* self, int index);

/// @brief Send a scroll event to an item.
/// @param self The tray service.
/// @param index The item index.
/// @param delta The scroll distance (positive for up, negative for down).
/// @param horizontal Whether the scroll is horizontal rather than vertical.
void systray_scroll(systray_t* self, int index, int delta, bool horizontal);

/// @brief Invoke a DBusMenu item (usually a left click on a menu item).
/// @param self The tray service.
/// @param index The item index.
/// @param menu_id The DBusMenu id of the activated item.
void systray_menu_event(systray_t* self, int index, int menu_id);

#endif  // MINIBAR_SYSTRAY_H_
