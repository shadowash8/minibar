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

#include <minitest.h>
#include <stdint.h>

TEST_MAIN("sound makers") {
  TEST_CASE("volume cue is generated") {
    sound_t* sound = sound_make_volume_cue(48000);
    CHECK(sound != NULL);
    CHECK_EQ_INT(sound->sample_rate, 48000);
    CHECK_EQ_UINT((unsigned)sound->num_samples, 2880U);
    CHECK_EQ_INT(sound->samples[0], 0);
    CHECK_EQ_INT(sound->samples[sound->num_samples - 1], 0);

    int peak = 0;
    for (size_t n = 0; n < sound->num_samples; ++n) {
      int value = sound->samples[n];
      if (value < 0) {
        value = -value;
      }
      if (value > peak) {
        peak = value;
      }
    }
    CHECK(peak > 1000);
    CHECK(peak < 12000);

    sound_destroy(sound);
  }

  TEST_CASE("invalid sample rate is rejected") {
    CHECK(sound_make_volume_cue(0) == NULL);
    CHECK(sound_make_volume_cue(-1) == NULL);
  }

  TEST_CASE("destroy accepts NULL") {
    sound_destroy(NULL);
  }
}
