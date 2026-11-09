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

#include <pulse/pulseaudio.h>

#include <base/throttle.h>
#include <base/time_utils.h>

#define LOG_MODULE "audio_mixer"
#define LOG_ENABLE_DBG 0
#include <base/log.h>

//-------------------------------------------------------------------------------------------------
// Private.
//-------------------------------------------------------------------------------------------------

#define MAX_VOLUME 150           // Highest volume that can be set (%).
#define TIMEOUT_MS 500           // Time to wait for a PulseAudio operation (ms).
#define RETRY_INTERVAL_MS 30000  // Retry interval while the server is down (ms).
#define SINK_NAME_SIZE 256       // Size of the sink name buffer.

struct audio_mixer_s {
  pa_mainloop* mainloop;
  pa_context* ctx;
  bool ctx_ready;
  bool ctx_failed;
  throttle_t retry;  // Throttles the connection attempts while the server is down.
};

typedef struct {
  bool done;
  bool ok;
} success_request_t;

typedef struct {
  bool done;
  bool ok;
  char name[SINK_NAME_SIZE];
} server_info_request_t;

typedef struct {
  bool done;
  bool ok;
  uint32_t index;
  pa_cvolume volume;
  pa_channel_map channel_map;
  int mute;
} sink_info_request_t;

static void context_state_cb(pa_context* ctx, void* userdata) {
  audio_mixer_t* self = (audio_mixer_t*)userdata;
  switch (pa_context_get_state(ctx)) {
    case PA_CONTEXT_READY:
      self->ctx_ready = true;
      break;
    case PA_CONTEXT_FAILED:
    case PA_CONTEXT_TERMINATED:
      self->ctx_failed = true;
      break;
    default:
      break;
  }
}

static void success_cb(pa_context* ctx, int success, void* userdata) {
  (void)ctx;
  success_request_t* request = (success_request_t*)userdata;
  request->done = true;
  request->ok = (success != 0);
}

static void server_info_cb(pa_context* ctx, const pa_server_info* info, void* userdata) {
  (void)ctx;
  server_info_request_t* request = (server_info_request_t*)userdata;
  request->done = true;
  if (info == NULL || info->default_sink_name == NULL) {
    request->ok = false;
    return;
  }
  (void)snprintf(request->name, sizeof(request->name), "%s", info->default_sink_name);
  request->ok = true;
}

static void sink_info_cb(pa_context* ctx, const pa_sink_info* info, int eol, void* userdata) {
  (void)ctx;
  sink_info_request_t* request = (sink_info_request_t*)userdata;
  if (eol != 0) {
    request->done = true;
    if (eol < 0) {
      request->ok = false;
    }
    return;
  }
  if (info == NULL) {
    return;
  }
  request->index = info->index;
  request->volume = info->volume;
  request->channel_map = info->channel_map;
  request->mute = info->mute;
  request->ok = true;
}

static void disconnect(audio_mixer_t* self) {
  if (self->ctx != NULL) {
    pa_context_set_state_callback(self->ctx, NULL, NULL);
    pa_context_disconnect(self->ctx);
    pa_context_unref(self->ctx);
    self->ctx = NULL;
  }
  if (self->mainloop != NULL) {
    pa_mainloop_free(self->mainloop);
    self->mainloop = NULL;
  }
  self->ctx_ready = false;
  self->ctx_failed = false;
}

static void handle_failure(audio_mixer_t* self) {
  throttle_restart(&self->retry, time_now_ms());
  disconnect(self);
}

static bool pump_until(audio_mixer_t* self, const bool* done, uint64_t deadline) {
  while (!*done) {
    uint64_t now = time_now_ms();
    if (now >= deadline) {
      return false;
    }
    if (pa_mainloop_prepare(self->mainloop, (int)(deadline - now)) < 0) {
      return false;
    }
    if (pa_mainloop_poll(self->mainloop) < 0) {
      return false;
    }
    if (pa_mainloop_dispatch(self->mainloop) < 0) {
      return false;
    }
  }
  return true;
}

static bool ensure_connected(audio_mixer_t* self, uint64_t deadline) {
  if (self->ctx != NULL) {
    return true;
  }

  uint64_t now = time_now_ms();
  if (!throttle_ready(&self->retry, now)) {
    return false;
  }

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

  self->ctx_ready = false;
  self->ctx_failed = false;
  pa_context_set_state_callback(self->ctx, context_state_cb, self);

  if (pa_context_connect(self->ctx, NULL, PA_CONTEXT_NOFLAGS, NULL) < 0) {
    disconnect(self);
    return false;
  }

  while (!self->ctx_ready && !self->ctx_failed) {
    now = time_now_ms();
    if (now >= deadline) {
      disconnect(self);
      return false;
    }
    if (pa_mainloop_prepare(self->mainloop, (int)(deadline - now)) < 0) {
      disconnect(self);
      return false;
    }
    if (pa_mainloop_poll(self->mainloop) < 0) {
      disconnect(self);
      return false;
    }
    if (pa_mainloop_dispatch(self->mainloop) < 0) {
      disconnect(self);
      return false;
    }
  }

  if (!self->ctx_ready || self->ctx_failed) {
    disconnect(self);
    return false;
  }

  return true;
}

static bool get_default_sink(audio_mixer_t* self, char* name, uint64_t deadline) {
  server_info_request_t request = {0};
  pa_operation* op = pa_context_get_server_info(self->ctx, server_info_cb, &request);
  if (op == NULL) {
    return false;
  }
  bool ok = pump_until(self, &request.done, deadline);
  pa_operation_unref(op);
  if (!ok || !request.ok) {
    return false;
  }
  (void)snprintf(name, SINK_NAME_SIZE, "%s", request.name);
  return true;
}

static bool get_sink_info(audio_mixer_t* self,
                          const char* name,
                          sink_info_request_t* request,
                          uint64_t deadline) {
  *request = (sink_info_request_t){0};
  pa_operation* op = pa_context_get_sink_info_by_name(self->ctx, name, sink_info_cb, request);
  if (op == NULL) {
    return false;
  }
  bool ok = pump_until(self, &request->done, deadline);
  pa_operation_unref(op);
  return ok && request->ok;
}

static bool wait_success(audio_mixer_t* self,
                         pa_operation* op,
                         success_request_t* request,
                         uint64_t deadline) {
  if (op == NULL) {
    return false;
  }
  bool ok = pump_until(self, &request->done, deadline);
  pa_operation_unref(op);
  return ok && request->ok;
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
  return self;
}

void audio_mixer_destroy(audio_mixer_t* self) {
  if (self == NULL) {
    return;
  }
  disconnect(self);
  free(self);
}

bool audio_mixer_get_state(audio_mixer_t* self, audio_mixer_state_t* state) {
  if (self == NULL || state == NULL) {
    return false;
  }

  uint64_t deadline = time_now_ms() + TIMEOUT_MS;
  if (!ensure_connected(self, deadline)) {
    return false;
  }

  char sink_name[SINK_NAME_SIZE];
  sink_info_request_t info;
  if (!get_default_sink(self, sink_name, deadline) ||
      !get_sink_info(self, sink_name, &info, deadline)) {
    handle_failure(self);
    return false;
  }

  pa_volume_t avg = pa_cvolume_avg(&info.volume);
  int volume = (int)(((uint64_t)avg * 100ULL + (PA_VOLUME_NORM / 2)) / PA_VOLUME_NORM);
  if (volume > MAX_VOLUME) {
    volume = MAX_VOLUME;
  }

  state->volume = volume;
  state->muted = (info.mute != 0);
  return true;
}

bool audio_mixer_set_volume(audio_mixer_t* self, int volume) {
  if (self == NULL) {
    return false;
  }

  if (volume < 0) {
    volume = 0;
  } else if (volume > MAX_VOLUME) {
    volume = MAX_VOLUME;
  }

  uint64_t deadline = time_now_ms() + TIMEOUT_MS;
  if (!ensure_connected(self, deadline)) {
    return false;
  }

  char sink_name[SINK_NAME_SIZE];
  sink_info_request_t info;
  if (!get_default_sink(self, sink_name, deadline) ||
      !get_sink_info(self, sink_name, &info, deadline) || info.channel_map.channels == 0) {
    handle_failure(self);
    return false;
  }

  pa_cvolume cvolume;
  pa_cvolume_set(&cvolume,
                 info.channel_map.channels,
                 (pa_volume_t)(((int64_t)volume * PA_VOLUME_NORM + 50) / 100));

  success_request_t request = {0};
  pa_operation* op =
      pa_context_set_sink_volume_by_name(self->ctx, sink_name, &cvolume, success_cb, &request);
  if (!wait_success(self, op, &request, deadline)) {
    handle_failure(self);
    return false;
  }

  return true;
}

bool audio_mixer_set_muted(audio_mixer_t* self, bool muted) {
  if (self == NULL) {
    return false;
  }

  uint64_t deadline = time_now_ms() + TIMEOUT_MS;
  if (!ensure_connected(self, deadline)) {
    return false;
  }

  char sink_name[SINK_NAME_SIZE];
  if (!get_default_sink(self, sink_name, deadline)) {
    handle_failure(self);
    return false;
  }

  success_request_t request = {0};
  pa_operation* op =
      pa_context_set_sink_mute_by_name(self->ctx, sink_name, muted ? 1 : 0, success_cb, &request);
  if (!wait_success(self, op, &request, deadline)) {
    handle_failure(self);
    return false;
  }

  return true;
}
