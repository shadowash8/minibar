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

#ifndef MINIBAR_SOUND_SOUND_H_
#define MINIBAR_SOUND_SOUND_H_

#include <stddef.h>
#include <stdint.h>

/// @brief A mono, signed 16-bit PCM sound buffer.
typedef struct {
  int16_t* samples;    ///< Sample data (native endian).
  size_t num_samples;  ///< Number of samples.
  int sample_rate;     ///< Sample rate in Hz.
} sound_t;

/// @brief Create a sound object.
/// @param sample_rate The sample rate of the sound (in Hz).
/// @param duration_ms The duration of the sound (in ms).
sound_t* sound_create(int sample_rate, int duration_ms);

/// @brief Free a sound object.
/// @param self The sound (may be NULL).
void sound_destroy(sound_t* self);

/// @brief Calculate the number of samples for a given time period (in ms).
/// @param sample_rate The sample rate (in Hz).
/// @param ms The duration (in ms).
/// @returns the duration as number of samples.
static inline size_t ms_to_samples(int sample_rate, int ms) {
  return (((size_t)sample_rate * (size_t)ms) + 500U) / 1000U;
}

#endif  // MINIBAR_SOUND_SOUND_H_
