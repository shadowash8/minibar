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

#include <ui/menu_items.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

menu_items_t* menu_items_create(int capacity) {
  menu_items_t* self = (menu_items_t*)malloc(sizeof(menu_items_t));
  if (self == NULL) {
    return NULL;
  }

  *self = (menu_items_t){
      .capacity = capacity,
      .size = 0,
  };

  self->items = (menu_item_t*)malloc((size_t)capacity * sizeof(menu_item_t));
  if (self->items == NULL) {
    free(self);
    return NULL;
  }
  memset(self->items, 0, (size_t)capacity * sizeof(menu_item_t));

  return self;
}

void menu_items_destroy(menu_items_t* self) {
  if (self == NULL) {
    return;
  }
  for (int i = 0; i < self->size; ++i) {
    menu_items_destroy(self->items[i].submenu);
  }
  free(self->items);
  free(self);
}

void menu_items_clear(menu_items_t* self) {
  if (self == NULL) {
    return;
  }
  for (int i = 0; i < self->size; ++i) {
    menu_items_destroy(self->items[i].submenu);
  }
  self->size = 0;
}

void menu_items_set_enabled(menu_items_t* self, int index, bool enabled) {
  if (self == NULL || index < 0 || index >= self->size) {
    return;
  }
  self->items[index].enabled = enabled;
}

void menu_items_set_behavior(menu_items_t* self, int index, menu_item_behavior_t behavior) {
  if (self == NULL || index < 0 || index >= self->size) {
    return;
  }
  self->items[index].behavior = behavior;
}

void menu_items_set_select_action(menu_items_t* self, int index, menu_action_t action) {
  if (self == NULL || index < 0 || index >= self->size) {
    return;
  }
  self->items[index].select_action = action;
}

void menu_items_set_icon(menu_items_t* self, int index, const char* icon) {
  if (self == NULL || index < 0 || index >= self->size) {
    return;
  }
  self->items[index].icon = icon;
  self->items[index].show_icon = true;
}

void menu_items_append(menu_items_t* self,
                       const char* caption,
                       menu_action_t action,
                       void* user_data,
                       menu_symbol_t symbol) {
  if (self == NULL || self->size >= self->capacity) {
    return;
  }
  const bool separator = (caption != NULL && strcmp(caption, "-") == 0);
  self->items[self->size] = (menu_item_t){
      .type = separator ? MENU_ITEM_SEPARATOR : MENU_ITEM_TEXT,
      .caption = caption,
      .action = action,
      .user_data = user_data,
      .symbol = symbol,
      .enabled = true,
      .behavior = MENU_ITEM_BEHAVIOR_CLOSE,
  };
  self->size++;
}

void menu_items_append_submenu(menu_items_t* self, const char* caption, menu_items_t* submenu) {
  if (self == NULL || submenu == NULL || self->size >= self->capacity) {
    menu_items_destroy(submenu);
    return;
  }
  self->items[self->size] = (menu_item_t){
      .type = MENU_ITEM_TEXT,
      .caption = caption,
      .symbol = MENU_SYMBOL_SUBMENU,
      .enabled = true,
      .behavior = MENU_ITEM_BEHAVIOR_STAY_OPEN,
      .submenu = submenu,
  };
  self->size++;
}

void menu_items_append_slider(menu_items_t* self,
                              menu_slider_action_t action,
                              void* user_data,
                              int value,
                              int min_value,
                              int max_value,
                              int step) {
  if (self == NULL || self->size >= self->capacity) {
    return;
  }
  if (max_value <= min_value) {
    max_value = min_value + 1;
  }
  if (value < min_value) {
    value = min_value;
  } else if (value > max_value) {
    value = max_value;
  }
  self->items[self->size] = (menu_item_t){
      .type = MENU_ITEM_SLIDER,
      .user_data = user_data,
      .symbol = MENU_SYMBOL_NONE,
      .enabled = true,
      .behavior = MENU_ITEM_BEHAVIOR_STAY_OPEN,
      .slider_action = action,
      .value = value,
      .min_value = min_value,
      .max_value = max_value,
      .step = step < 1 ? 1 : step,
  };
  self->size++;
}
