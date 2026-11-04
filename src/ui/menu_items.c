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

#include <stdlib.h>
#include <string.h>

#include <ui/menu_items.h>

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
  free(self->items);
  free(self);
}

void menu_items_clear(menu_items_t* self) {
  if (self == NULL) {
    return;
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
