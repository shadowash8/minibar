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

#include <system/performance_profile.h>

#include <stdlib.h>

// A performance profile controller without a backend: there is never an available profile.
struct performance_profile_s {
  performance_profile_state_t state;
};

performance_profile_t* performance_profile_create(void) {
  return (performance_profile_t*)calloc(1, sizeof(performance_profile_t));
}

void performance_profile_destroy(performance_profile_t* self) {
  free(self);
}

void performance_profile_update(performance_profile_t* self, uint64_t now_ms) {
  (void)self;
  (void)now_ms;
}

const performance_profile_state_t* performance_profile_get_state(
    const performance_profile_t* self) {
  return &self->state;
}

bool performance_profile_set_active(performance_profile_t* self,
                                    performance_profile_level_t level) {
  (void)self;
  (void)level;
  return false;
}
