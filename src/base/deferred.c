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

#include <base/deferred.h>

#include <stdlib.h>

typedef struct deferred_item_s {
  deferred_fn_t fn;
  void* data;
  struct deferred_item_s* next;
} deferred_item_t;

static deferred_item_t* s_head;
static deferred_item_t* s_tail;

bool deferred_post(deferred_fn_t fn, void* data) {
  if (fn == NULL) {
    return false;
  }

  deferred_item_t* item = malloc(sizeof(*item));
  if (item == NULL) {
    return false;
  }

  *item = (deferred_item_t){
      .fn = fn,
      .data = data,
      .next = NULL,
  };

  if (s_tail != NULL) {
    s_tail->next = item;
  } else {
    s_head = item;
  }
  s_tail = item;

  return true;
}

bool deferred_has_pending(void) {
  return s_head != NULL;
}

void deferred_run(deferred_barrier_t barrier, void* context) {
  if (s_head == NULL) {
    return;
  }

  // Detach the current queue, so that work queued by the barrier or by a callback is postponed to
  // the next call.
  deferred_item_t* item = s_head;
  s_head = NULL;
  s_tail = NULL;

  if (barrier != NULL) {
    barrier(context);
  }

  while (item != NULL) {
    deferred_item_t* next = item->next;
    item->fn(item->data);
    free(item);
    item = next;
  }
}
