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

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <pulse/pulseaudio.h>

#include <base/throttle.h>

#define LOG_MODULE "audio_mixer"
#define LOG_ENABLE_DBG 0
#include <base/log.h>

//-------------------------------------------------------------------------------------------------
// Private.
//-------------------------------------------------------------------------------------------------

#define MAX_VOLUME 150           // Highest volume that can be set (%).
#define RETRY_INTERVAL_MS 30000  // Retry interval while the server is down (ms).
#define SINK_NAME_SIZE 256       // Size of the sink name buffer.
#define MAX_ITERATIONS 64        // Max mainloop iterations per update (bounds the per-frame work).

struct audio_mixer_s {
  pa_mainloop* mainloop;
  pa_context* ctx;
  bool failed;       // The context failed (reconnect when the retry throttle is due).
  throttle_t retry;  // Throttles the connection attempts while the server is down.

  // The default sink, as reported by the server.
  char sink_name[SINK_NAME_SIZE];
  uint32_t sink_index;
  uint8_t channels;

  // In-flight info request (server or sink info). Only one at a time: further refresh requests are
  // coalesced into refresh_pending and issued when the current request completes.
  pa_operation* info_op;
  bool refresh_pending;
  bool sink_info_received;  // The in-flight sink info request has reported the sink.

  // Cached state.
  bool available;
  audio_mixer_state_t state;
  uint32_t generation;       // Bumped on every change of available/state.
  uint32_t seen_generation;  // The generation last reported by audio_mixer_update().
};

static void request_server_info(audio_mixer_t* self);
static void request_sink_info(audio_mixer_t* self);

static void set_available(audio_mixer_t* self, bool available) {
  if (self->available != available) {
    self->available = available;
    ++self->generation;
  }
}

static void set_state(audio_mixer_t* self, int volume, bool muted) {
  if (!self->available || self->state.volume != volume || self->state.muted != muted) {
    self->available = true;
    self->state.volume = volume;
    self->state.muted = muted;
    ++self->generation;
  }
}

static void finish_info_op(audio_mixer_t* self) {
  if (self->info_op != NULL) {
    pa_operation_unref(self->info_op);
    self->info_op = NULL;
  }
}

// Issue a pending refresh (if any) now that no info request is in flight.
static void issue_pending_refresh(audio_mixer_t* self) {
  if (self->refresh_pending && self->info_op == NULL && self->ctx != NULL) {
    self->refresh_pending = false;
    request_server_info(self);
  }
}

static void sink_info_cb(pa_context* ctx, const pa_sink_info* info, int eol, void* userdata) {
  (void)ctx;
  audio_mixer_t* self = (audio_mixer_t*)userdata;
  if (eol != 0) {
    finish_info_op(self);
    if (eol < 0 || !self->sink_info_received) {
      LOG_WARN("failed to get the sink info for %s", self->sink_name);
      set_available(self, false);
    }
    issue_pending_refresh(self);
    return;
  }
  if (info == NULL) {
    return;
  }

  self->sink_info_received = true;
  self->sink_index = info->index;
  self->channels = info->channel_map.channels;

  pa_volume_t avg = pa_cvolume_avg(&info->volume);
  int volume = (int)(((uint64_t)avg * 100ULL + (PA_VOLUME_NORM / 2)) / PA_VOLUME_NORM);
  if (volume > MAX_VOLUME) {
    volume = MAX_VOLUME;
  }
  set_state(self, volume, info->mute != 0);
  LOG_DBG("sink %s: volume=%d muted=%d", self->sink_name, volume, info->mute);
}

static void server_info_cb(pa_context* ctx, const pa_server_info* info, void* userdata) {
  (void)ctx;
  audio_mixer_t* self = (audio_mixer_t*)userdata;
  finish_info_op(self);
  if (info == NULL || info->default_sink_name == NULL) {
    LOG_WARN("failed to get the server info");
    set_available(self, false);
    issue_pending_refresh(self);
    return;
  }

  if (strcmp(self->sink_name, info->default_sink_name) != 0) {
    (void)snprintf(self->sink_name, sizeof(self->sink_name), "%s", info->default_sink_name);
    self->sink_index = PA_INVALID_INDEX;
    LOG_DBG("default sink: %s", self->sink_name);
  }
  request_sink_info(self);
}

static void request_server_info(audio_mixer_t* self) {
  if (self->info_op != NULL) {
    self->refresh_pending = true;
    return;
  }
  self->info_op = pa_context_get_server_info(self->ctx, server_info_cb, self);
  if (self->info_op == NULL) {
    LOG_WARN("failed to request the server info");
  }
}

static void request_sink_info(audio_mixer_t* self) {
  if (self->info_op != NULL) {
    self->refresh_pending = true;
    return;
  }
  self->sink_info_received = false;
  self->info_op = pa_context_get_sink_info_by_name(self->ctx, self->sink_name, sink_info_cb, self);
  if (self->info_op == NULL) {
    LOG_WARN("failed to request the sink info");
  }
}

static void subscribe_cb(pa_context* ctx,
                         pa_subscription_event_type_t type,
                         uint32_t idx,
                         void* userdata) {
  (void)ctx;
  audio_mixer_t* self = (audio_mixer_t*)userdata;
  pa_subscription_event_type_t facility = type & PA_SUBSCRIPTION_EVENT_FACILITY_MASK;
  pa_subscription_event_type_t event = type & PA_SUBSCRIPTION_EVENT_TYPE_MASK;

  if (facility == PA_SUBSCRIPTION_EVENT_SERVER) {
    // The default sink may have changed.
    request_server_info(self);
  } else if (facility == PA_SUBSCRIPTION_EVENT_SINK) {
    if (event == PA_SUBSCRIPTION_EVENT_CHANGE && idx == self->sink_index) {
      request_sink_info(self);
    } else if (event != PA_SUBSCRIPTION_EVENT_CHANGE) {
      // A sink appeared or disappeared: the default sink may have changed.
      request_server_info(self);
    }
  }
}

static void success_cb(pa_context* ctx, int success, void* userdata) {
  (void)ctx;
  (void)userdata;
  if (success == 0) {
    LOG_WARN("failed to change the sink state");
  }
}

static void context_state_cb(pa_context* ctx, void* userdata) {
  audio_mixer_t* self = (audio_mixer_t*)userdata;
  switch (pa_context_get_state(ctx)) {
    case PA_CONTEXT_READY: {
      LOG_INFO("connected to the sound server");
      pa_context_set_subscribe_callback(ctx, subscribe_cb, self);
      // The combined mask is not an enumerator (which the clang analyzer flags), but it is how
      // the libpulse API is meant to be used.
      // NOLINTNEXTLINE(clang-analyzer-optin.core.EnumCastOutOfRange)
      pa_subscription_mask_t mask = PA_SUBSCRIPTION_MASK_SINK | PA_SUBSCRIPTION_MASK_SERVER;
      pa_operation* op = pa_context_subscribe(ctx, mask, NULL, NULL);
      if (op != NULL) {
        pa_operation_unref(op);
      }
      request_server_info(self);
      break;
    }
    case PA_CONTEXT_FAILED:
    case PA_CONTEXT_TERMINATED:
      self->failed = true;
      break;
    default:
      break;
  }
}

static void disconnect(audio_mixer_t* self) {
  if (self->ctx != NULL) {
    finish_info_op(self);
    pa_context_set_state_callback(self->ctx, NULL, NULL);
    pa_context_set_subscribe_callback(self->ctx, NULL, NULL);
    pa_context_disconnect(self->ctx);
    pa_context_unref(self->ctx);
    self->ctx = NULL;
  }
  if (self->mainloop != NULL) {
    pa_mainloop_free(self->mainloop);
    self->mainloop = NULL;
  }
  self->failed = false;
  self->refresh_pending = false;
  self->sink_name[0] = 0;
  self->sink_index = PA_INVALID_INDEX;
  self->channels = 0;
  set_available(self, false);
}

// Start an asynchronous connection attempt. Returns false if the attempt could not be started.
static bool start_connect(audio_mixer_t* self) {
  self->mainloop = pa_mainloop_new();
  if (self->mainloop == NULL) {
    return false;
  }

  self->ctx = pa_context_new(pa_mainloop_get_api(self->mainloop), "minibar");
  if (self->ctx == NULL) {
    pa_mainloop_free(self->mainloop);
    self->mainloop = NULL;
    return false;
  }

  pa_context_set_state_callback(self->ctx, context_state_cb, self);
  if (pa_context_connect(self->ctx, NULL, PA_CONTEXT_NOFLAGS, NULL) < 0) {
    LOG_WARN("failed to connect to the sound server");
    disconnect(self);
    return false;
  }
  return true;
}

static void handle_failure(audio_mixer_t* self, uint64_t now_ms) {
  LOG_INFO("lost the connection to the sound server");
  throttle_restart(&self->retry, now_ms);
  disconnect(self);
}

// Dispatch all pending events without blocking. Returns false if the mainloop failed.
static bool pump(audio_mixer_t* self) {
  for (int k = 0; k < MAX_ITERATIONS; ++k) {
    int ret = pa_mainloop_iterate(self->mainloop, 0, NULL);
    if (ret < 0) {
      return false;
    }
    if (self->failed) {
      return false;
    }
    if (ret == 0) {
      break;
    }
  }
  return true;
}

//-------------------------------------------------------------------------------------------------
// Public API.
//-------------------------------------------------------------------------------------------------

audio_mixer_t* audio_mixer_create(void) {
  audio_mixer_t* self = (audio_mixer_t*)calloc(1, sizeof(audio_mixer_t));
  if (self == NULL) {
    return NULL;
  }
  throttle_init(&self->retry, RETRY_INTERVAL_MS);
  self->sink_index = PA_INVALID_INDEX;
  return self;
}

void audio_mixer_destroy(audio_mixer_t* self) {
  if (self == NULL) {
    return;
  }
  disconnect(self);
  free(self);
}

bool audio_mixer_update(audio_mixer_t* self, uint64_t now_ms) {
  if (self == NULL) {
    return false;
  }

  if (self->ctx == NULL && throttle_ready(&self->retry, now_ms)) {
    (void)start_connect(self);
  }
  if (self->ctx != NULL && !pump(self)) {
    handle_failure(self, now_ms);
  }

  bool changed = (self->generation != self->seen_generation);
  self->seen_generation = self->generation;
  return changed;
}

bool audio_mixer_get_state(const audio_mixer_t* self, audio_mixer_state_t* state) {
  if (self == NULL || state == NULL || !self->available) {
    return false;
  }
  *state = self->state;
  return true;
}

bool audio_mixer_set_volume(audio_mixer_t* self, int volume) {
  if (self == NULL || self->ctx == NULL || !self->available || self->channels == 0) {
    return false;
  }

  if (volume < 0) {
    volume = 0;
  } else if (volume > MAX_VOLUME) {
    volume = MAX_VOLUME;
  }

  pa_cvolume cvolume;
  pa_cvolume_set(
      &cvolume, self->channels, (pa_volume_t)(((int64_t)volume * PA_VOLUME_NORM + 50) / 100));
  pa_operation* op =
      pa_context_set_sink_volume_by_name(self->ctx, self->sink_name, &cvolume, success_cb, NULL);
  if (op == NULL) {
    LOG_WARN("failed to request a volume change");
    return false;
  }
  pa_operation_unref(op);

  // Optimistic update; the sink change event confirms (or corrects) it.
  set_state(self, volume, self->state.muted);
  return true;
}

bool audio_mixer_set_muted(audio_mixer_t* self, bool muted) {
  if (self == NULL || self->ctx == NULL || !self->available) {
    return false;
  }

  pa_operation* op =
      pa_context_set_sink_mute_by_name(self->ctx, self->sink_name, muted ? 1 : 0, success_cb, NULL);
  if (op == NULL) {
    LOG_WARN("failed to request a mute change");
    return false;
  }
  pa_operation_unref(op);

  // Optimistic update; the sink change event confirms (or corrects) it.
  set_state(self, self->state.volume, muted);
  return true;
}
