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

#include <sound/sound_makers.h>

#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>

//-------------------------------------------------------------------------------------------------
// Private.
//-------------------------------------------------------------------------------------------------

#define CUE_DURATION_MS 60
#define CUE_ATTACK_MS 2
#define CUE_RELEASE_MS 6
#define CUE_DECAY_MS 15.0
#define CUE_FREQ_HZ 783.99         // G5
#define CUE_SECOND_FREQ_HZ 1046.5  // C6
#define CUE_SECOND_GAIN 0.35
#define CUE_AMPLITUDE 0.22
#define CUE_MAX 32767.0

static size_t ms_to_samples(int sample_rate, int ms) {
  return ((size_t)sample_rate * (size_t)ms) / 1000U;
}

//-------------------------------------------------------------------------------------------------
// Public API.
//-------------------------------------------------------------------------------------------------

void sound_destroy(sound_t* sound) {
  if (sound == NULL) {
    return;
  }
  free(sound->samples);
  free(sound);
}

sound_t* sound_make_volume_cue(int sample_rate) {
  if (sample_rate <= 0) {
    return NULL;
  }

  const size_t num_samples = ms_to_samples(sample_rate, CUE_DURATION_MS);
  if (num_samples < 2 || num_samples > SIZE_MAX / sizeof(int16_t)) {
    return NULL;
  }

  sound_t* sound = (sound_t*)malloc(sizeof(sound_t));
  if (sound == NULL) {
    return NULL;
  }
  *sound = (sound_t){
      .samples = (int16_t*)malloc(num_samples * sizeof(int16_t)),
      .num_samples = num_samples,
      .sample_rate = sample_rate,
  };
  if (sound->samples == NULL) {
    free(sound);
    return NULL;
  }

  const size_t attack_samples = ms_to_samples(sample_rate, CUE_ATTACK_MS);
  const size_t release_samples = ms_to_samples(sample_rate, CUE_RELEASE_MS);
  const double decay_s = CUE_DECAY_MS / 1000.0;
  const double two_pi = 2.0 * M_PI;

  for (size_t n = 0; n < num_samples; ++n) {
    const double t = (double)n / (double)sample_rate;

    double envelope = exp(-t / decay_s);
    if (attack_samples > 0 && n < attack_samples) {
      envelope *= (double)n / (double)attack_samples;
    }
    if (release_samples > 0 && n + release_samples >= num_samples) {
      double release = (double)(num_samples - 1 - n) / (double)release_samples;
      if (release < 0.0) {
        release = 0.0;
      }
      envelope *= release;
    }

    const double signal =
        sin(two_pi * CUE_FREQ_HZ * t) + CUE_SECOND_GAIN * sin(two_pi * CUE_SECOND_FREQ_HZ * t);
    double value = (CUE_AMPLITUDE * envelope * signal) / (1.0 + CUE_SECOND_GAIN);
    if (value > 1.0) {
      value = 1.0;
    } else if (value < -1.0) {
      value = -1.0;
    }
    sound->samples[n] = (int16_t)(value * CUE_MAX);
  }

  return sound;
}
