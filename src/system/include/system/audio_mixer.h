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

#ifndef MINIBAR_AUDIO_MIXER_H_
#define MINIBAR_AUDIO_MIXER_H_

#include <stdbool.h>
#include <stdint.h>

/// @brief The state of the default audio output.
typedef struct {
  int volume;  ///< Volume in percent (0-150).
  bool muted;  ///< True if the output is muted.
} audio_mixer_state_t;

typedef struct audio_mixer_s audio_mixer_t;

/// @brief Create an audio mixer.
///
/// The mixer controls the default audio output (sink). It connects to the backend asynchronously:
/// the state becomes available through audio_mixer_update() / audio_mixer_get_state() once the
/// backend has reported it.
///
/// @returns a new audio mixer instance, or NULL on failure.
audio_mixer_t* audio_mixer_create(void);

/// @brief Destroy an audio mixer.
/// @param self The audio mixer instance (may be NULL).
void audio_mixer_destroy(audio_mixer_t* self);

/// @brief Process pending backend events and refresh the cached state.
///
/// Non-blocking and cheap enough to be called once per frame. This is the only function that
/// drives the backend (event dispatch, reconnection and re-probing); the other functions never
/// block.
/// @param self The audio mixer instance.
/// @param now_ms The current monotonic time in milliseconds (see time_now_ms()).
/// @returns true if the cached state or the availability changed since the previous call.
bool audio_mixer_update(audio_mixer_t* self, uint64_t now_ms);

/// @brief Get the most recently known state of the default audio output.
///
/// Returns the cached state (see audio_mixer_update()) and never talks to the backend.
/// @param self The audio mixer instance.
/// @param[out] state The current state.
/// @returns true if a backend is available and has reported its state.
bool audio_mixer_get_state(const audio_mixer_t* self, audio_mixer_state_t* state);

/// @brief Set the volume of the default audio output.
///
/// The request is issued asynchronously. The cached state is updated optimistically right away
/// and later confirmed (or corrected) by the backend.
/// @param self The audio mixer instance.
/// @param volume The volume in percent (clamped to 0-150).
/// @returns true if the request was issued.
bool audio_mixer_set_volume(audio_mixer_t* self, int volume);

/// @brief Mute or unmute the default audio output.
///
/// The request is issued asynchronously. The cached state is updated optimistically right away
/// and later confirmed (or corrected) by the backend.
/// @param self The audio mixer instance.
/// @param muted True to mute, false to unmute.
/// @returns true if the request was issued.
bool audio_mixer_set_muted(audio_mixer_t* self, bool muted);

#endif  // MINIBAR_AUDIO_MIXER_H_
