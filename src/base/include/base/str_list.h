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

#ifndef MINIBAR_STR_LIST_H_
#define MINIBAR_STR_LIST_H_

#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
  char** items;
  int count;
  int capacity;
} str_list_t;

static inline void str_list_init(str_list_t* list) {
  *list = (str_list_t){
      .items = NULL,
      .count = 0,
      .capacity = 0,
  };
}

static inline void str_list_free(str_list_t* list) {
  if (list == NULL) {
    return;
  }
  for (int i = 0; i < list->count; ++i) {
    free(list->items[i]);
  }
  free((void*)list->items);
  str_list_init(list);
}

static inline bool str_list_contains(const str_list_t* list, const char* value) {
  for (int i = 0; i < list->count; ++i) {
    if (strcmp(list->items[i], value) == 0) {
      return true;
    }
  }
  return false;
}

static inline bool str_list_add(str_list_t* list, const char* value) {
  if (value == NULL || value[0] == 0) {
    return true;
  }

  if (str_list_contains(list, value)) {
    return true;
  }

  if (list->count >= list->capacity) {
    const int new_capacity = list->capacity > 0 ? list->capacity * 2 : 16;
    char** new_items = (char**)realloc((void*)list->items, (size_t)new_capacity * sizeof(char*));
    if (new_items == NULL) {
      return false;
    }
    list->items = new_items;
    list->capacity = new_capacity;
  }

  char* copy = strdup(value);
  if (copy == NULL) {
    return false;
  }
  list->items[list->count] = copy;
  ++list->count;
  return true;
}

#endif  // MINIBAR_STR_LIST_H_
