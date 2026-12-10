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

#include <system/systray.h>

#include <stdlib.h>

struct systray_s {
  int ref_count;
};

static systray_t* s_instance;

systray_t* systray_create(void) {
  if (s_instance == NULL) {
    s_instance = (systray_t*)calloc(1, sizeof(systray_t));
    if (s_instance == NULL) {
      return NULL;
    }
  }
  ++s_instance->ref_count;
  return s_instance;
}

void systray_destroy(systray_t* self) {
  if (self == NULL || --self->ref_count > 0) {
    return;
  }
  s_instance = NULL;
  free(self);
}

void systray_update(systray_t* self, uint64_t now_ms) {
  (void)self;
  (void)now_ms;
}

int systray_get_items(systray_t* self, const systray_item_t** items) {
  (void)self;
  if (items != NULL) {
    *items = NULL;
  }
  return 0;
}

void systray_request_menu(systray_t* self, int index) {
  (void)self;
  (void)index;
}

void systray_activate(systray_t* self, int index) {
  (void)self;
  (void)index;
}

void systray_secondary_activate(systray_t* self, int index) {
  (void)self;
  (void)index;
}

void systray_context_menu(systray_t* self, int index) {
  (void)self;
  (void)index;
}

void systray_scroll(systray_t* self, int index, int delta, bool horizontal) {
  (void)self;
  (void)index;
  (void)delta;
  (void)horizontal;
}

void systray_menu_event(systray_t* self, int index, int menu_id) {
  (void)self;
  (void)index;
  (void)menu_id;
}
