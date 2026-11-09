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

#include <system/audio_mixer.h>

#include <ctype.h>
#include <locale.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <base/throttle.h>
#include <base/time_utils.h>
#include <system/sys_utils.h>

#define LOG_MODULE "audio_mixer"
#define LOG_ENABLE_DBG 0
#include <base/log.h>

//-------------------------------------------------------------------------------------------------
// Private.
//-------------------------------------------------------------------------------------------------

#define MAX_VOLUME 150           // Highest volume that can be set (%).
#define TOOL_TIMEOUT_MS 500      // Time to wait for a backend tool to finish (ms).
#define PROBE_INTERVAL_MS 30000  // Time between backend probes while no backend works (ms).
#define OUTPUT_BUF_SIZE 1024     // Size of the tool output buffer.
#define CMD_BUF_SIZE 128         // Size of the command buffer.

// The external tool that is used to query and control the default audio output.
enum audio_mixer_backend_t {
  AUDIO_MIXER_BACKEND_NONE = 0,  ///< No usable backend.
  AUDIO_MIXER_BACKEND_WPCTL,     ///< wpctl (PipeWire with WirePlumber).
  AUDIO_MIXER_BACKEND_PACTL,     ///< pactl (PulseAudio or pipewire-pulse).
  AUDIO_MIXER_BACKEND_AMIXER,    ///< amixer (ALSA).
};

struct audio_mixer_s {
  enum audio_mixer_backend_t backend;  // The active backend (NONE if none works).
  throttle_t probe;                    // Throttles the automatic backend probes.
};

//-------------------------------------------------------------------------------------------------
// Backend definitions.
//-------------------------------------------------------------------------------------------------

typedef struct {
  const char* name;        // Backend (and tool) name.
  const char* get_cmd;     // Command that reports the volume.
  const char* get_cmd2;    // Optional second command that reports the mute state (or NULL).
  const char* volume_fmt;  // Format of the command that sets the volume (%d = percent).
  const char* mute_cmd;    // Command that mutes the output.
  const char* unmute_cmd;  // Command that unmutes the output.
} backend_def_t;

static const backend_def_t s_backends[] = {
    [AUDIO_MIXER_BACKEND_NONE] = {.name = "none"},
    [AUDIO_MIXER_BACKEND_WPCTL] =
        {
            .name = "wpctl",
            .get_cmd = "wpctl get-volume @DEFAULT_AUDIO_SINK@",
            .get_cmd2 = NULL,
            .volume_fmt = "wpctl set-volume @DEFAULT_AUDIO_SINK@ %d%%",
            .mute_cmd = "wpctl set-mute @DEFAULT_AUDIO_SINK@ 1",
            .unmute_cmd = "wpctl set-mute @DEFAULT_AUDIO_SINK@ 0",
        },
    [AUDIO_MIXER_BACKEND_PACTL] =
        {
            .name = "pactl",
            .get_cmd = "pactl get-sink-volume @DEFAULT_SINK@",
            .get_cmd2 = "pactl get-sink-mute @DEFAULT_SINK@",
            .volume_fmt = "pactl set-sink-volume @DEFAULT_SINK@ %d%%",
            .mute_cmd = "pactl set-sink-mute @DEFAULT_SINK@ 1",
            .unmute_cmd = "pactl set-sink-mute @DEFAULT_SINK@ 0",
        },
    [AUDIO_MIXER_BACKEND_AMIXER] =
        {
            .name = "amixer",
            .get_cmd = "amixer get Master",
            .get_cmd2 = NULL,
            .volume_fmt = "amixer set Master %d%%",
            .mute_cmd = "amixer set Master mute",
            .unmute_cmd = "amixer set Master unmute",
        },
};

#define NUM_BACKENDS ((int)(sizeof(s_backends) / sizeof(s_backends[0])))

// Automatic selection order.
static const enum audio_mixer_backend_t s_auto_order[] = {
    AUDIO_MIXER_BACKEND_WPCTL,
    AUDIO_MIXER_BACKEND_PACTL,
    AUDIO_MIXER_BACKEND_AMIXER,
};

//-------------------------------------------------------------------------------------------------
// Output parsing.
//-------------------------------------------------------------------------------------------------

static const char* skip_spaces(const char* s) {
  while (*s == ' ' || *s == '\t') {
    ++s;
  }
  return s;
}

static double string_to_double(const char* str, char** end) {
  // TODO(m): Optimize this.
  locale_t c_locale = newlocale(LC_NUMERIC_MASK, "C", (locale_t)0);
  ;
  locale_t old_locale = uselocale((locale_t)0);
  uselocale(c_locale);

  double value = strtod(str, end);

  uselocale(old_locale);
  freelocale(c_locale);

  return value;
}

// Parse a non-negative integer followed by a '%' sign. Returns true on success.
static bool parse_percent(const char* s, int* value) {
  s = skip_spaces(s);
  if (!isdigit((unsigned char)*s)) {
    return false;
  }
  char* end = NULL;
  long v = strtol(s, &end, 10);
  if (end == NULL || *end != '%' || v < 0 || v > 1000) {
    return false;
  }
  *value = (int)v;
  return true;
}

static bool parse_wpctl(const char* output, audio_mixer_state_t* state) {
  // Example: "Volume: 0.61 [MUTED]"
  const char* s = strstr(output, "Volume:");
  if (s == NULL) {
    return false;
  }
  s = skip_spaces(s + strlen("Volume:"));
  if (!isdigit((unsigned char)*s)) {
    return false;
  }
  char* end = NULL;
  double v = string_to_double(s, &end);
  if (end == s || v < 0.0 || v > 10.0) {
    return false;
  }
  state->volume = (int)((v * 100.0) + 0.5);
  state->muted = (strstr(end, "[MUTED]") != NULL);
  return true;
}

static bool parse_pactl(const char* output, audio_mixer_state_t* state) {
  // Example: "Volume: front-left: 39669 /  61% / -13.08 dB,   front-right: ...\nMute: no"
  const char* s = strstr(output, "Volume:");
  if (s == NULL) {
    return false;
  }
  s = strchr(s, '/');
  if (s == NULL || !parse_percent(s + 1, &state->volume)) {
    return false;
  }
  state->muted = false;
  s = strstr(output, "Mute:");
  if (s != NULL) {
    s = skip_spaces(s + strlen("Mute:"));
    state->muted = (strncmp(s, "yes", 3) == 0);
  }
  return true;
}

static bool parse_amixer(const char* output, audio_mixer_state_t* state) {
  // Example: "  Front Left: Playback 39669 [61%] [-13.08dB] [on]"
  const char* s = output;
  while ((s = strchr(s, '[')) != NULL) {
    if (parse_percent(s + 1, &state->volume)) {
      break;
    }
    ++s;
  }
  if (s == NULL) {
    return false;
  }
  state->muted = (strstr(s, "[off]") != NULL);
  return true;
}

static bool audio_mixer_parse_state(enum audio_mixer_backend_t backend,
                                    const char* output,
                                    audio_mixer_state_t* state) {
  if (output == NULL || state == NULL) {
    return false;
  }
  *state = (audio_mixer_state_t){.volume = 0, .muted = false};
  switch (backend) {
    case AUDIO_MIXER_BACKEND_WPCTL:
      return parse_wpctl(output, state);
    case AUDIO_MIXER_BACKEND_PACTL:
      return parse_pactl(output, state);
    case AUDIO_MIXER_BACKEND_AMIXER:
      return parse_amixer(output, state);
    case AUDIO_MIXER_BACKEND_NONE:
      break;
  }
  return false;
}

//-------------------------------------------------------------------------------------------------
// Backend handling.
//-------------------------------------------------------------------------------------------------

// Query the state through the given backend. Returns true on success.
static bool query_state(enum audio_mixer_backend_t backend, audio_mixer_state_t* state) {
  const backend_def_t* def = &s_backends[backend];
  if (def->get_cmd == NULL) {
    return false;
  }

  char output[OUTPUT_BUF_SIZE];
  if (!sys_run_capture(def->get_cmd, output, sizeof(output), TOOL_TIMEOUT_MS)) {
    return false;
  }
  if (def->get_cmd2 != NULL) {
    size_t len = strlen(output);
    if (len < sizeof(output) - 1) {
      (void)sys_run_capture(def->get_cmd2, &output[len], sizeof(output) - len, TOOL_TIMEOUT_MS);
    }
  }

  LOG_DBG("%s output: %s", def->name, output);
  return audio_mixer_parse_state(backend, output, state);
}

// Run a command that does not produce interesting output. Returns true on success.
static bool run_command(const char* cmd) {
  char output[64];
  return sys_run_capture(cmd, output, sizeof(output), TOOL_TIMEOUT_MS);
}

// Select the first working backend (automatic selection).
static void probe_backends(audio_mixer_t* self) {
  throttle_restart(&self->probe, time_now_ms());
  for (size_t i = 0; i < sizeof(s_auto_order) / sizeof(s_auto_order[0]); ++i) {
    enum audio_mixer_backend_t backend = s_auto_order[i];
    audio_mixer_state_t state;
    if (sys_find_on_path(s_backends[backend].name) && query_state(backend, &state)) {
      LOG_INFO("using the %s backend", s_backends[backend].name);
      self->backend = backend;
      return;
    }
  }
  LOG_INFO("no working audio backend found");
}

// Make sure that a backend is selected (if possible). Returns true if a backend is available.
static bool ensure_backend(audio_mixer_t* self) {
  if (self->backend == AUDIO_MIXER_BACKEND_NONE && throttle_ready(&self->probe, time_now_ms())) {
    probe_backends(self);
  }
  return self->backend != AUDIO_MIXER_BACKEND_NONE;
}

// Handle a failed backend command: with automatic selection, drop the backend so that it is
// re-probed later (e.g. when the sound server has been restarted).
static void handle_failure(audio_mixer_t* self) {
  LOG_WARN("the %s backend failed", s_backends[self->backend].name);
  self->backend = AUDIO_MIXER_BACKEND_NONE;
}

//-------------------------------------------------------------------------------------------------
// Public API.
//-------------------------------------------------------------------------------------------------

audio_mixer_t* audio_mixer_create(void) {
  audio_mixer_t* self = (audio_mixer_t*)calloc(1, sizeof(audio_mixer_t));
  if (self == NULL) {
    return NULL;
  }
  throttle_init(&self->probe, PROBE_INTERVAL_MS);

  return self;
}

void audio_mixer_destroy(audio_mixer_t* self) {
  free(self);
}

bool audio_mixer_get_state(audio_mixer_t* self, audio_mixer_state_t* state) {
  if (self == NULL || state == NULL || !ensure_backend(self)) {
    return false;
  }
  if (!query_state(self->backend, state)) {
    handle_failure(self);
    return false;
  }
  return true;
}

bool audio_mixer_set_volume(audio_mixer_t* self, int volume) {
  if (self == NULL || !ensure_backend(self)) {
    return false;
  }
  if (volume < 0) {
    volume = 0;
  } else if (volume > MAX_VOLUME) {
    volume = MAX_VOLUME;
  }

  char cmd[CMD_BUF_SIZE];
  snprintf(cmd, sizeof(cmd), s_backends[self->backend].volume_fmt, volume);
  if (!run_command(cmd)) {
    handle_failure(self);
    return false;
  }
  return true;
}

bool audio_mixer_set_muted(audio_mixer_t* self, bool muted) {
  if (self == NULL || !ensure_backend(self)) {
    return false;
  }
  const backend_def_t* def = &s_backends[self->backend];
  if (!run_command(muted ? def->mute_cmd : def->unmute_cmd)) {
    handle_failure(self);
    return false;
  }
  return true;
}
