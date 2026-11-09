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

#ifndef MINIBAR_SOUND_SOUND_MAKERS_H_
#define MINIBAR_SOUND_SOUND_MAKERS_H_

#include <sound/sound.h>

/// @brief Make a short audible cue for a volume change.
///
/// The cue is a brief decaying ping with a smooth attack and release so that it does not click. The
/// result is a mono, signed 16-bit PCM sound.
///
/// @param sample_rate The sample rate in Hz (must be positive).
/// @returns a new sound that must be freed with sound_destroy(), or NULL on failure.
sound_t* sound_make_volume_cue(int sample_rate);

#endif  // MINIBAR_SOUND_SOUND_MAKERS_H_
