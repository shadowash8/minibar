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

static inline float decay(float x) {
  return expf(-x);
}

//-------------------------------------------------------------------------------------------------
// Public API.
//-------------------------------------------------------------------------------------------------

sound_t* sound_make_volume_cue(int sample_rate) {
  // Volume cue sound parameters.
  static const int CUE_DURATION_MS = 60;
  static const int CUE_ATTACK_MS = 2;
  static const int CUE_RELEASE_MS = 6;
  static const float CUE_DECAY_MS = 15.0F;
  static const float CUE_FREQ_HZ = 783.99F;         // G5
  static const float CUE_SECOND_FREQ_HZ = 1046.5F;  // C6
  static const float CUE_SECOND_GAIN = 0.35F;
  static const float CUE_AMPLITUDE = 0.22F;
  static const float CUE_MAX = 32767.0F;

  static const float DECAY_S_INV = 1000.0F / CUE_DECAY_MS;
  static const float TWO_PI = 2.0F * (float)M_PI;

  // Create the sound object.
  sound_t* sound = sound_create(sample_rate, CUE_DURATION_MS);
  if (sound == NULL) {
    return NULL;
  }

  const size_t attack_samples = ms_to_samples(sample_rate, CUE_ATTACK_MS);
  const size_t release_samples = ms_to_samples(sample_rate, CUE_RELEASE_MS);

  const float sample_period = 1.0F / (float)sample_rate;
  const float attack_samples_inv = 1.0F / (float)attack_samples;
  const float release_samples_inv = 1.0F / (float)release_samples;

  for (size_t n = 0U; n < sound->num_samples; ++n) {
    const float t = (float)n * sample_period;

    // Envelope.
    float envelope = decay(t * DECAY_S_INV);
    if (n < attack_samples) {  // Note: Can only be true if attack_samples > 0.
      envelope *= (float)n * attack_samples_inv;
    }
    if (release_samples > 0U && (n + release_samples) >= sound->num_samples) {
      envelope *= (float)(sound->num_samples - 1U - n) * release_samples_inv;
    }

    // The unmodulated signal.
    const float signal = sinf((TWO_PI * CUE_FREQ_HZ) * t) +
                         (CUE_SECOND_GAIN * sinf((TWO_PI * CUE_SECOND_FREQ_HZ) * t));

    // Apply amplitude and envelope.
    float value = (envelope * signal) * (CUE_AMPLITUDE / (1.0F + CUE_SECOND_GAIN));

    // Convert to 16-bit integer sample.
    if (value > 1.0F) {
      value = 1.0F;
    } else if (value < -1.0F) {
      value = -1.0F;
    }
    sound->samples[n] = (int16_t)(value * CUE_MAX);
  }

  return sound;
}
