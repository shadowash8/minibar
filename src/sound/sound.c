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

#include <sound/sound.h>

#include <stdlib.h>

//-------------------------------------------------------------------------------------------------
// Public API.
//-------------------------------------------------------------------------------------------------

sound_t* sound_create(const int sample_rate, const int duration_ms) {
  if (sample_rate <= 0) {
    return NULL;
  }

  const size_t num_samples = ms_to_samples(sample_rate, duration_ms);
  if (num_samples < 2 || num_samples > SIZE_MAX / sizeof(int16_t)) {
    return NULL;
  }

  sound_t* self = (sound_t*)malloc(sizeof(sound_t));
  if (self == NULL) {
    return NULL;
  }
  *self = (sound_t){
      .samples = (int16_t*)malloc(num_samples * sizeof(int16_t)),
      .num_samples = num_samples,
      .sample_rate = sample_rate,
  };
  if (self->samples == NULL) {
    free(self);
    return NULL;
  }

  return self;
}

void sound_destroy(sound_t* self) {
  if (self == NULL) {
    return;
  }
  free(self->samples);
  free(self);
}
