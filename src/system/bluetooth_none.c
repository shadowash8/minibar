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

#include <system/bluetooth.h>

#include <stdlib.h>

// A bluetooth controller without a backend: there is never an adapter.
struct bluetooth_s {
  bluetooth_state_t state;
};

bluetooth_t* bluetooth_create(void) {
  return (bluetooth_t*)calloc(1, sizeof(bluetooth_t));
}

void bluetooth_destroy(bluetooth_t* self) {
  free(self);
}

void bluetooth_update(bluetooth_t* self, uint64_t now_ms) {
  (void)self;
  (void)now_ms;
}

const bluetooth_state_t* bluetooth_get_state(const bluetooth_t* self) {
  return &self->state;
}

void bluetooth_request_discovery(bluetooth_t* self, uint64_t now_ms) {
  (void)self;
  (void)now_ms;
}

void bluetooth_set_powered(bluetooth_t* self, bool powered) {
  (void)self;
  (void)powered;
}

void bluetooth_set_connected(bluetooth_t* self, int device_index, bool connected) {
  (void)self;
  (void)device_index;
  (void)connected;
}
