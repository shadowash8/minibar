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
#include <stddef.h>
#include <stdint.h>

#include <sound/sound.h>

/// @brief The audio devices that a mixer controls.
typedef enum {
  AUDIO_MIXER_OUTPUT = 0,  ///< The default audio output (sink, e.g. speakers).
  AUDIO_MIXER_INPUT,       ///< The default audio input (source, e.g. a microphone).
  AUDIO_MIXER_COUNT,       ///< The number of audio mixer devices.
} audio_mixer_device_t;

/// @brief The state of the default audio output and input.
typedef struct {
  int out_volume;     ///< Output volume in percent (0-150).
  bool out_muted;     ///< True if the output is muted.
  bool in_available;  ///< True if there is a default input (a sink monitor does not count).
  int in_volume;      ///< Input volume in percent (0-150). Only valid if in_available.
  bool in_muted;      ///< True if the input is muted. Only valid if in_available.
} audio_mixer_state_t;

typedef struct audio_mixer_s audio_mixer_t;

/// @brief Create an audio mixer.
///
/// The mixer controls the default audio output (sink) and the default audio input (source). It
/// connects to the backend asynchronously: the state becomes available through
/// audio_mixer_update() / audio_mixer_get_state() once the backend has reported it.
///
/// All users share a single, reference counted instance. The mixer registers event sources with
/// the main loop (see base/fd_watch.h), so that the main loop wakes up as soon as the backend has
/// something to report.
///
/// @returns the audio mixer instance, or NULL on failure.
audio_mixer_t* audio_mixer_create(void);

/// @brief Destroy an audio mixer.
/// @param self The audio mixer instance (may be NULL).
void audio_mixer_destroy(audio_mixer_t* self);

/// @brief Refresh the cached state and handle what is driven by time.
///
/// Non-blocking and cheap: call it whenever the main loop has been woken up. Backend events are
/// received by the mixer's event sources, and this function picks up the result. It also handles
/// timed work (e.g. reconnection), and requests a wake-up of the main loop for the next time that
/// it needs to be called (see base/wake.h).
/// @param self The audio mixer instance.
/// @param now_ms The current monotonic time in milliseconds (see time_now_ms()).
/// @returns true if the cached state or the availability changed since the previous call.
bool audio_mixer_update(audio_mixer_t* self, uint64_t now_ms);

/// @brief Get the most recently known state of the default audio devices.
///
/// Returns the cached state (see audio_mixer_update()) and never talks to the backend.
/// @param self The audio mixer instance.
/// @param[out] state The current state.
/// @returns true if a backend is available and has reported the output state (the input state is
/// only valid if state->in_available is set).
bool audio_mixer_get_state(const audio_mixer_t* self, audio_mixer_state_t* state);

/// @brief Set the volume of a default audio device.
///
/// The request is issued asynchronously. The cached state is updated optimistically right away
/// and later confirmed (or corrected) by the backend.
/// @param self The audio mixer instance.
/// @param device The device to control.
/// @param volume The volume in percent (clamped to 0-150).
/// @returns true if the request was issued (false e.g. if the device is not available).
bool audio_mixer_set_volume(audio_mixer_t* self, audio_mixer_device_t device, int volume);

/// @brief Mute or unmute a default audio device.
///
/// The request is issued asynchronously. The cached state is updated optimistically right away
/// and later confirmed (or corrected) by the backend.
/// @param self The audio mixer instance.
/// @param device The device to control.
/// @param muted True to mute, false to unmute.
/// @returns true if the request was issued (false e.g. if the device is not available).
bool audio_mixer_set_muted(audio_mixer_t* self, audio_mixer_device_t device, bool muted);

/// @brief Play a short sound on the default audio output.
///
/// The sound is a mono, native-endian, signed 16-bit PCM buffer. The samples are copied before the
/// call returns, so the caller may free the buffer immediately. Playback is asynchronous; a new
/// request replaces a sound that is still playing.
/// @param self The audio mixer instance.
/// @param sound The sound to play.
/// @returns true if playback was started (false e.g. if there is no audio output).
bool audio_mixer_play_sound(audio_mixer_t* self, const sound_t* sound);

/// @brief Prepare the audio output for low-latency playback.
///
/// Hints that a sound is likely to be played soon, so that the backend can set up the playback
/// path in advance (e.g. by starting the stream with silence). This is a hint: a backend may
/// ignore it. It never interrupts or replaces a sound that is being played. Calling it repeatedly
/// is cheap.
/// @param self The audio mixer instance.
/// @param sample_rate The sample rate of the sound that will be played (Hz).
/// @returns true if the playback path is ready or is being prepared.
bool audio_mixer_prewarm(audio_mixer_t* self, int sample_rate);

#endif  // MINIBAR_AUDIO_MIXER_H_
