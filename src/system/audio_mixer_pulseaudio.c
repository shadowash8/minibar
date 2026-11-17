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

#include <poll.h>
#include <pulse/pulseaudio.h>

#include <base/fd_watch.h>
#include <base/throttle.h>
#include <base/time_utils.h>
#include <base/wake.h>

#define LOG_MODULE "audio_mixer"
#define LOG_ENABLE_DBG 0
#include <base/log.h>

//-------------------------------------------------------------------------------------------------
// Private.
//-------------------------------------------------------------------------------------------------

#define MAX_VOLUME 150           // Highest volume that can be set (%).
#define RETRY_INTERVAL_MS 30000  // Retry interval while the server is down (ms).
#define DEVICE_NAME_SIZE 256     // Size of the device name buffers.
#define MAX_ITERATIONS 64        // Max mainloop iterations per pump (bounds the work).
#define MAX_WATCHES 4            // Max number of mainloop file descriptors that are watched.
#define NUM_DEVICES 2            // Output and input.

// Low-latency playback of short sounds.
#define PLAY_STREAM_NAME "minibar"
#define PLAY_BUFFER_MS 100            // Target size of the playback buffer (ms).
#define PLAY_CONNECT_TIMEOUT_MS 1000  // Give up on a stream that never becomes ready (ms).

// Keep the stream running (and thus the sink awake) for a while after the last sound. An idle sink
// is suspended after ~5 seconds by the session manager (module-suspend-on-idle/WirePlumber), and
// resuming it adds a noticeable delay to the first sound. Keeping the stream running avoids that
// delay for as long as the user is interacting with the bar (ms).
#define PLAY_WARM_MS 30000

// Silence written to a corked stream to start it when the stream is prewarmed (samples).
#define PLAY_PREWARM_SAMPLES 128

// The server events that the mixer subscribes to.
#define SUBSCRIBE_MASK \
  (PA_SUBSCRIPTION_MASK_SINK | PA_SUBSCRIPTION_MASK_SOURCE | PA_SUBSCRIPTION_MASK_SERVER)

// A default device (sink or source), as reported by the server.
typedef struct {
  char name[DEVICE_NAME_SIZE];  // Empty if the server has no default device of this kind.
  uint32_t index;
  uint8_t channels;
  bool info_received;  // The in-flight info request has reported a usable device.
} pa_device_t;

struct audio_mixer_s {
  int ref_count;

  pa_mainloop* mainloop;
  pa_context* ctx;
  bool pumping;  // The mainloop is being iterated (it is not re-entrant).

  // The file descriptors that the mainloop reads from, which are watched by the main loop.
  int watch_fds[MAX_WATCHES];
  int num_watches;

  // The timeout that the mainloop asked for in the last iteration (-1 = none), and the resulting
  // time of its next timer (0 = none).
  int mainloop_timeout_ms;
  uint64_t mainloop_timer_ms;
  bool failed;       // The context failed (reconnect when the retry throttle is due).
  throttle_t retry;  // Throttles the connection attempts while the server is down.

  pa_device_t dev[NUM_DEVICES];  // Indexed by audio_mixer_device_t.

  // In-flight info request. Only one at a time: a refresh runs the chain server info -> sink
  // info -> source info, and further refresh requests are coalesced into refresh_pending and
  // issued when the chain completes.
  pa_operation* info_op;
  bool refresh_pending;

  // Cached state.
  bool available;  // The output state is known.
  audio_mixer_state_t state;
  uint32_t generation;       // Bumped on every change of available/state.
  uint32_t seen_generation;  // The generation last reported by audio_mixer_update().

  // Sound playback. The stream is created on the first sound and kept for low-latency playback of
  // subsequent sounds. It stays running for PLAY_WARM_MS after the last sound, then it is corked.
  pa_stream* play_stream;
  int play_rate;                      // Sample rate of play_stream (Hz).
  int16_t* play_pending;              // Sound waiting for the stream to become ready.
  size_t play_pending_bytes;          // Size of play_pending (bytes).
  uint64_t play_connect_deadline_ms;  // Give up if the stream is not ready by then (0 = none).
  uint64_t play_cork_ms;              // Cork the stream when the warm period is over (0 = none).
};

// All users share a single instance (and thus a single connection to the sound server).
static audio_mixer_t* s_instance;

static void request_server_info(audio_mixer_t* self);
static void request_device_info(audio_mixer_t* self, audio_mixer_device_t device);
static void stop_playback(audio_mixer_t* self);

static const char* device_kind(audio_mixer_device_t device) {
  return device == AUDIO_MIXER_OUTPUT ? "sink" : "source";
}

static void set_available(audio_mixer_t* self, bool available) {
  if (self->available != available) {
    self->available = available;
    ++self->generation;
  }
}

static void set_input_available(audio_mixer_t* self, bool available) {
  if (self->state.in_available != available) {
    self->state.in_available = available;
    ++self->generation;
  }
}

static void set_device_state(audio_mixer_t* self,
                             audio_mixer_device_t device,
                             int volume,
                             bool muted) {
  if (device == AUDIO_MIXER_OUTPUT) {
    if (!self->available || self->state.out_volume != volume || self->state.out_muted != muted) {
      self->available = true;
      self->state.out_volume = volume;
      self->state.out_muted = muted;
      ++self->generation;
    }
  } else {
    if (!self->state.in_available || self->state.in_volume != volume ||
        self->state.in_muted != muted) {
      self->state.in_available = true;
      self->state.in_volume = volume;
      self->state.in_muted = muted;
      ++self->generation;
    }
  }
}

static int volume_from_cvolume(const pa_cvolume* cvolume) {
  pa_volume_t avg = pa_cvolume_avg(cvolume);
  int volume = (int)(((uint64_t)avg * 100ULL + (PA_VOLUME_NORM / 2)) / PA_VOLUME_NORM);
  return volume > MAX_VOLUME ? MAX_VOLUME : volume;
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

// A device info request has completed (eol): record the outcome and continue the refresh chain
// (the source info follows the sink info).
static void device_info_done(audio_mixer_t* self, audio_mixer_device_t device, int eol) {
  finish_info_op(self);
  const pa_device_t* dev = &self->dev[device];
  if (eol < 0 || !dev->info_received) {
    if (device == AUDIO_MIXER_OUTPUT) {
      LOG_WARN("failed to get the sink info for %s", dev->name);
      set_available(self, false);
    } else {
      // No usable input (e.g. the default source is a sink monitor).
      LOG_DBG("no usable input (%s)", dev->name);
      set_input_available(self, false);
    }
  }
  if (device == AUDIO_MIXER_OUTPUT && self->dev[AUDIO_MIXER_INPUT].name[0] != 0) {
    request_device_info(self, AUDIO_MIXER_INPUT);
  } else {
    issue_pending_refresh(self);
  }
}

static void sink_info_cb(pa_context* ctx, const pa_sink_info* info, int eol, void* userdata) {
  (void)ctx;
  audio_mixer_t* self = (audio_mixer_t*)userdata;
  if (eol != 0) {
    device_info_done(self, AUDIO_MIXER_OUTPUT, eol);
    return;
  }
  if (info == NULL) {
    return;
  }

  pa_device_t* dev = &self->dev[AUDIO_MIXER_OUTPUT];
  dev->info_received = true;
  dev->index = info->index;
  dev->channels = info->channel_map.channels;
  const int volume = volume_from_cvolume(&info->volume);
  set_device_state(self, AUDIO_MIXER_OUTPUT, volume, info->mute != 0);
  LOG_DBG("sink %s: volume=%d muted=%d", dev->name, volume, info->mute);
}

static void source_info_cb(pa_context* ctx, const pa_source_info* info, int eol, void* userdata) {
  (void)ctx;
  audio_mixer_t* self = (audio_mixer_t*)userdata;
  if (eol != 0) {
    device_info_done(self, AUDIO_MIXER_INPUT, eol);
    return;
  }
  if (info == NULL) {
    return;
  }

  pa_device_t* dev = &self->dev[AUDIO_MIXER_INPUT];
  if (info->monitor_of_sink != PA_INVALID_INDEX) {
    // A sink monitor is not a real input (info_received stays false).
    LOG_DBG("source %s is a sink monitor", dev->name);
    return;
  }
  dev->info_received = true;
  dev->index = info->index;
  dev->channels = info->channel_map.channels;
  const int volume = volume_from_cvolume(&info->volume);
  set_device_state(self, AUDIO_MIXER_INPUT, volume, info->mute != 0);
  LOG_DBG("source %s: volume=%d muted=%d", dev->name, volume, info->mute);
}

// Record the default device name reported by the server (NULL = none).
static void update_device_name(audio_mixer_t* self, audio_mixer_device_t device, const char* name) {
  pa_device_t* dev = &self->dev[device];
  if (name == NULL) {
    name = "";
  }
  if (strcmp(dev->name, name) != 0) {
    (void)snprintf(dev->name, sizeof(dev->name), "%s", name);
    dev->index = PA_INVALID_INDEX;
    dev->channels = 0;
    LOG_DBG("default %s: %s", device_kind(device), name);
    if (device == AUDIO_MIXER_OUTPUT && self->play_stream != NULL) {
      // The playback stream is bound to the sink it was connected to; reconnect on the next play.
      stop_playback(self);
    }
  }
}

static void server_info_cb(pa_context* ctx, const pa_server_info* info, void* userdata) {
  (void)ctx;
  audio_mixer_t* self = (audio_mixer_t*)userdata;
  finish_info_op(self);
  if (info == NULL || info->default_sink_name == NULL) {
    LOG_WARN("failed to get the server info");
    set_available(self, false);
    set_input_available(self, false);
    issue_pending_refresh(self);
    return;
  }

  update_device_name(self, AUDIO_MIXER_OUTPUT, info->default_sink_name);
  update_device_name(self, AUDIO_MIXER_INPUT, info->default_source_name);
  if (self->dev[AUDIO_MIXER_INPUT].name[0] == 0) {
    set_input_available(self, false);
  }
  request_device_info(self, AUDIO_MIXER_OUTPUT);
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

static void request_device_info(audio_mixer_t* self, audio_mixer_device_t device) {
  if (self->info_op != NULL) {
    self->refresh_pending = true;
    return;
  }
  pa_device_t* dev = &self->dev[device];
  dev->info_received = false;
  if (device == AUDIO_MIXER_OUTPUT) {
    self->info_op = pa_context_get_sink_info_by_name(self->ctx, dev->name, sink_info_cb, self);
  } else {
    self->info_op = pa_context_get_source_info_by_name(self->ctx, dev->name, source_info_cb, self);
  }
  if (self->info_op == NULL) {
    LOG_WARN("failed to request the %s info", device_kind(device));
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
    // The default sink or source may have changed.
    request_server_info(self);
  } else if (facility == PA_SUBSCRIPTION_EVENT_SINK || facility == PA_SUBSCRIPTION_EVENT_SOURCE) {
    const audio_mixer_device_t device =
        (facility == PA_SUBSCRIPTION_EVENT_SINK) ? AUDIO_MIXER_OUTPUT : AUDIO_MIXER_INPUT;
    if (event == PA_SUBSCRIPTION_EVENT_CHANGE) {
      if (idx == self->dev[device].index) {
        request_device_info(self, device);
      }
    } else {
      // A device appeared or disappeared: the default device may have changed.
      request_server_info(self);
    }
  }
}

static void success_cb(pa_context* ctx, int success, void* userdata) {
  (void)ctx;
  (void)userdata;
  if (success == 0) {
    LOG_WARN("failed to change the device state");
  }
}

static void stop_playback(audio_mixer_t* self) {
  if (self->play_stream != NULL) {
    pa_stream_set_state_callback(self->play_stream, NULL, NULL);
    pa_stream_disconnect(self->play_stream);
    pa_stream_unref(self->play_stream);
    self->play_stream = NULL;
  }
  free(self->play_pending);
  self->play_pending = NULL;
  self->play_pending_bytes = 0;
  self->play_rate = 0;
  self->play_connect_deadline_ms = 0;
  self->play_cork_ms = 0;
}

static void set_play_corked(audio_mixer_t* self, bool corked) {
  if (self->play_stream == NULL) {
    return;
  }
  pa_operation* op = pa_stream_cork(self->play_stream, corked ? 1 : 0, NULL, NULL);
  if (op != NULL) {
    pa_operation_unref(op);
  }
}

static uint64_t play_duration_ms(int sample_rate, size_t num_samples) {
  return ((uint64_t)num_samples * 1000ULL) / (uint64_t)(unsigned)sample_rate;
}

static bool write_play_data(audio_mixer_t* self, const int16_t* samples, size_t num_samples) {
  if (self->play_stream == NULL || pa_stream_get_state(self->play_stream) != PA_STREAM_READY) {
    return false;
  }
  if (pa_stream_write(
          self->play_stream, samples, num_samples * sizeof(int16_t), NULL, 0, PA_SEEK_RELATIVE) <
      0) {
    LOG_WARN("failed to write the sound data");
    stop_playback(self);
    return false;
  }

  self->play_cork_ms =
      time_now_ms() + play_duration_ms(self->play_rate, num_samples) + PLAY_WARM_MS;
  set_play_corked(self, false);
  return true;
}

// Copy sound data into the pending buffer, to be written when the stream becomes ready.
static bool queue_play_data(audio_mixer_t* self, const int16_t* samples, size_t num_samples) {
  const size_t num_bytes = num_samples * sizeof(int16_t);
  int16_t* pending = (int16_t*)malloc(num_bytes);
  if (pending == NULL) {
    return false;
  }
  memcpy(pending, samples, num_bytes);
  free(self->play_pending);
  self->play_pending = pending;
  self->play_pending_bytes = num_bytes;
  self->play_connect_deadline_ms = time_now_ms() + PLAY_CONNECT_TIMEOUT_MS;
  return true;
}

static void play_stream_state_cb(pa_stream* stream, void* userdata) {
  audio_mixer_t* self = (audio_mixer_t*)userdata;
  switch (pa_stream_get_state(stream)) {
    case PA_STREAM_READY:
      if (self->play_pending != NULL) {
        int16_t* pending = self->play_pending;
        const size_t num_samples = self->play_pending_bytes / sizeof(int16_t);
        self->play_pending = NULL;
        self->play_pending_bytes = 0;
        self->play_connect_deadline_ms = 0;
        (void)write_play_data(self, pending, num_samples);
        // pa_stream_write() copies the data into an internal buffer.
        free(pending);
      }
      break;
    case PA_STREAM_FAILED:
    case PA_STREAM_TERMINATED:
      LOG_WARN("the sound stream failed");
      stop_playback(self);
      break;
    default:
      break;
  }
}

static bool start_play_stream(audio_mixer_t* self, int sample_rate) {
  const pa_sample_spec spec = {
      .format = PA_SAMPLE_S16NE,
      .rate = (uint32_t)sample_rate,
      .channels = 1,
  };
  if (!pa_sample_spec_valid(&spec)) {
    LOG_WARN("invalid sound sample rate: %d Hz", sample_rate);
    return false;
  }

  // prebuf = 0 disables automatic start/stop, so playback starts as soon as the stream is
  // uncorked with data queued.
  const pa_buffer_attr attr = {
      .maxlength = (uint32_t)-1,
      .tlength = (uint32_t)(((uint64_t)(unsigned)sample_rate * PLAY_BUFFER_MS / 1000ULL) *
                            sizeof(int16_t)),
      .prebuf = 0,
      .minreq = (uint32_t)-1,
      .fragsize = (uint32_t)-1,
  };

  self->play_stream = pa_stream_new(self->ctx, PLAY_STREAM_NAME, &spec, NULL);
  if (self->play_stream == NULL) {
    LOG_WARN("failed to create the sound stream");
    return false;
  }
  self->play_rate = sample_rate;
  pa_stream_set_state_callback(self->play_stream, play_stream_state_cb, self);
  if (pa_stream_connect_playback(
          self->play_stream, NULL, &attr, PA_STREAM_START_CORKED, NULL, NULL) < 0) {
    LOG_WARN("failed to connect the sound stream");
    stop_playback(self);
    return false;
  }
  return true;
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
      const pa_subscription_mask_t mask = (pa_subscription_mask_t)SUBSCRIBE_MASK;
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

//-------------------------------------------------------------------------------------------------
// Main loop integration.
//
// The mainloop of libpulse is never run. It is iterated without blocking (see pump()) when one of
// its file descriptors is readable (they are registered as event sources of the main loop), when
// its next timer is due (see audio_mixer_update()) and after we have issued a request.
//-------------------------------------------------------------------------------------------------

static bool pump(audio_mixer_t* self);
static void handle_failure(audio_mixer_t* self, uint64_t now_ms);

static void on_mainloop_readable(void* user_data) {
  audio_mixer_t* self = (audio_mixer_t*)user_data;
  if (self->ctx != NULL && !pump(self)) {
    handle_failure(self, time_now_ms());
  }
}

static void unwatch_mainloop(audio_mixer_t* self) {
  for (int i = 0; i < self->num_watches; ++i) {
    fd_watch_remove(self->watch_fds[i]);
  }
  self->num_watches = 0;
}

// The poll function of the mainloop. Called once per mainloop iteration with the file descriptors
// that the mainloop waits for, and the time until its next timer.
static int mainloop_poll(struct pollfd* ufds, unsigned long nfds, int timeout, void* userdata) {
  audio_mixer_t* self = (audio_mixer_t*)userdata;
  self->mainloop_timeout_ms = timeout;

  // Collect the file descriptors that the mainloop reads from.
  int fds[MAX_WATCHES];
  int num_fds = 0;
  for (unsigned long i = 0; i < nfds; ++i) {
    if ((ufds[i].events & POLLIN) == 0 || ufds[i].fd < 0) {
      continue;
    }
    bool known = false;
    for (int k = 0; k < num_fds; ++k) {
      known = known || (fds[k] == ufds[i].fd);
    }
    if (!known && num_fds < MAX_WATCHES) {
      fds[num_fds++] = ufds[i].fd;
    }
  }

  // Let the main loop watch them. They rarely change (only when connecting and disconnecting).
  bool changed = (num_fds != self->num_watches);
  for (int i = 0; i < num_fds && !changed; ++i) {
    changed = (fds[i] != self->watch_fds[i]);
  }
  if (changed) {
    unwatch_mainloop(self);
    for (int i = 0; i < num_fds; ++i) {
      fd_watch_add(fds[i], on_mainloop_readable, self);
      self->watch_fds[i] = fds[i];
    }
    self->num_watches = num_fds;
  }

  // Never block: we only want to know what is ready right now.
  return poll(ufds, (nfds_t)nfds, 0);
}

static void disconnect(audio_mixer_t* self) {
  stop_playback(self);
  if (self->ctx != NULL) {
    finish_info_op(self);
    pa_context_set_state_callback(self->ctx, NULL, NULL);
    pa_context_set_subscribe_callback(self->ctx, NULL, NULL);
    pa_context_disconnect(self->ctx);
    pa_context_unref(self->ctx);
    self->ctx = NULL;
  }
  unwatch_mainloop(self);
  if (self->mainloop != NULL) {
    pa_mainloop_free(self->mainloop);
    self->mainloop = NULL;
  }
  self->mainloop_timer_ms = 0;
  self->failed = false;
  self->refresh_pending = false;
  for (int i = 0; i < NUM_DEVICES; ++i) {
    self->dev[i].name[0] = 0;
    self->dev[i].index = PA_INVALID_INDEX;
    self->dev[i].channels = 0;
    self->dev[i].info_received = false;
  }
  set_available(self, false);
  set_input_available(self, false);
}

// Start an asynchronous connection attempt. Returns false if the attempt could not be started.
static bool start_connect(audio_mixer_t* self) {
  self->mainloop = pa_mainloop_new();
  if (self->mainloop == NULL) {
    return false;
  }

  pa_mainloop_set_poll_func(self->mainloop, mainloop_poll, self);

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

  // Get the connection going (this is also what registers the event sources).
  if (!pump(self)) {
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
  if (self->pumping) {
    return true;
  }
  self->pumping = true;

  bool ok = true;
  for (int k = 0; k < MAX_ITERATIONS; ++k) {
    // Ask for an infinite timeout, so that the mainloop tells us (through mainloop_poll()) when
    // its next timer is due. If the poll function is not called, there is more work to do now.
    self->mainloop_timeout_ms = 0;
    int ret = pa_mainloop_prepare(self->mainloop, -1);
    if (ret >= 0) {
      ret = pa_mainloop_poll(self->mainloop);
    }
    if (ret >= 0) {
      ret = pa_mainloop_dispatch(self->mainloop);
    }
    if (ret < 0 || self->failed) {
      ok = false;
      break;
    }
    if (ret == 0) {
      break;
    }
  }

  if (ok) {
    self->mainloop_timer_ms =
        self->mainloop_timeout_ms < 0 ? 0 : time_now_ms() + (uint64_t)self->mainloop_timeout_ms;
  }
  self->pumping = false;
  return ok;
}

// Send the requests that have been issued (and handle whatever else is pending).
static void flush_requests(audio_mixer_t* self) {
  if (self->ctx != NULL && !pump(self)) {
    handle_failure(self, time_now_ms());
  }
}

// Check that a device can be controlled right now.
static bool device_controllable(const audio_mixer_t* self, audio_mixer_device_t device) {
  if (self == NULL || self->ctx == NULL || !self->available || (unsigned)device >= NUM_DEVICES) {
    return false;
  }
  if (device == AUDIO_MIXER_INPUT && !self->state.in_available) {
    return false;
  }
  return self->dev[device].channels > 0;
}

//-------------------------------------------------------------------------------------------------
// Public API.
//-------------------------------------------------------------------------------------------------

audio_mixer_t* audio_mixer_create(void) {
  if (s_instance == NULL) {
    audio_mixer_t* self = (audio_mixer_t*)calloc(1, sizeof(audio_mixer_t));
    if (self == NULL) {
      return NULL;
    }
    throttle_init(&self->retry, RETRY_INTERVAL_MS);
    for (int i = 0; i < NUM_DEVICES; ++i) {
      self->dev[i].index = PA_INVALID_INDEX;
    }
    s_instance = self;
  }
  ++s_instance->ref_count;
  return s_instance;
}

void audio_mixer_destroy(audio_mixer_t* self) {
  if (self == NULL || --self->ref_count > 0) {
    return;
  }
  s_instance = NULL;
  disconnect(self);
  free(self);
}

bool audio_mixer_update(audio_mixer_t* self, uint64_t now_ms) {
  if (self == NULL) {
    return false;
  }

  // The connection is serviced when there is something to read (see on_mainloop_readable()). Here
  // we only handle what is driven by time.
  if (self->ctx == NULL && throttle_ready(&self->retry, now_ms)) {
    (void)start_connect(self);
  }
  if (self->ctx != NULL && self->mainloop_timer_ms != 0 && now_ms >= self->mainloop_timer_ms &&
      !pump(self)) {
    handle_failure(self, now_ms);
  }

  if (self->ctx != NULL) {
    if (self->play_pending != NULL && self->play_connect_deadline_ms != 0 &&
        now_ms >= self->play_connect_deadline_ms) {
      LOG_WARN("the sound stream did not become ready");
      stop_playback(self);
      flush_requests(self);
    } else if (self->play_stream != NULL && self->play_cork_ms != 0 &&
               now_ms >= self->play_cork_ms) {
      set_play_corked(self, true);
      self->play_cork_ms = 0;
      flush_requests(self);
    }
  }

  // Ask to be called again when the next thing is due.
  if (self->ctx == NULL) {
    wake_at(self->retry.next_ms);
  } else {
    if (self->mainloop_timer_ms != 0) {
      wake_at(self->mainloop_timer_ms);
    }
    if (self->play_pending != NULL && self->play_connect_deadline_ms != 0) {
      wake_at(self->play_connect_deadline_ms);
    }
    if (self->play_stream != NULL && self->play_cork_ms != 0) {
      wake_at(self->play_cork_ms);
    }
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

static bool do_set_volume(audio_mixer_t* self, audio_mixer_device_t device, int volume) {
  if (!device_controllable(self, device)) {
    return false;
  }

  if (volume < 0) {
    volume = 0;
  } else if (volume > MAX_VOLUME) {
    volume = MAX_VOLUME;
  }

  const pa_device_t* dev = &self->dev[device];
  pa_cvolume cvolume;
  pa_cvolume_set(
      &cvolume, dev->channels, (pa_volume_t)(((int64_t)volume * PA_VOLUME_NORM + 50) / 100));
  pa_operation* op =
      (device == AUDIO_MIXER_OUTPUT)
          ? pa_context_set_sink_volume_by_name(self->ctx, dev->name, &cvolume, success_cb, NULL)
          : pa_context_set_source_volume_by_name(self->ctx, dev->name, &cvolume, success_cb, NULL);
  if (op == NULL) {
    LOG_WARN("failed to request a %s volume change", device_kind(device));
    return false;
  }
  pa_operation_unref(op);

  // Optimistic update; the device change event confirms (or corrects) it.
  const bool muted = (device == AUDIO_MIXER_OUTPUT) ? self->state.out_muted : self->state.in_muted;
  set_device_state(self, device, volume, muted);
  return true;
}

static bool do_set_muted(audio_mixer_t* self, audio_mixer_device_t device, bool muted) {
  if (!device_controllable(self, device)) {
    return false;
  }

  const pa_device_t* dev = &self->dev[device];
  pa_operation* op =
      (device == AUDIO_MIXER_OUTPUT)
          ? pa_context_set_sink_mute_by_name(self->ctx, dev->name, muted ? 1 : 0, success_cb, NULL)
          : pa_context_set_source_mute_by_name(
                self->ctx, dev->name, muted ? 1 : 0, success_cb, NULL);
  if (op == NULL) {
    LOG_WARN("failed to request a %s mute change", device_kind(device));
    return false;
  }
  pa_operation_unref(op);

  // Optimistic update; the device change event confirms (or corrects) it.
  const int volume =
      (device == AUDIO_MIXER_OUTPUT) ? self->state.out_volume : self->state.in_volume;
  set_device_state(self, device, volume, muted);
  return true;
}

static bool do_play_sound(audio_mixer_t* self, const sound_t* sound) {
  if (self == NULL || self->ctx == NULL || !self->available ||
      pa_context_get_state(self->ctx) != PA_CONTEXT_READY || sound == NULL ||
      sound->samples == NULL || sound->num_samples == 0 || sound->sample_rate <= 0 ||
      sound->num_samples > (SIZE_MAX / sizeof(int16_t))) {
    return false;
  }

  // A stream cannot change its sample rate, so reconnect if necessary.
  if (self->play_stream != NULL && self->play_rate != sound->sample_rate) {
    stop_playback(self);
  }

  if (self->play_stream != NULL) {
    const pa_stream_state_t state = pa_stream_get_state(self->play_stream);
    if (state == PA_STREAM_READY) {
      // Replace a sound that is still playing.
      pa_operation* op = pa_stream_flush(self->play_stream, NULL, NULL);
      if (op != NULL) {
        pa_operation_unref(op);
      }
      free(self->play_pending);
      self->play_pending = NULL;
      self->play_pending_bytes = 0;
      self->play_connect_deadline_ms = 0;
      return write_play_data(self, sound->samples, sound->num_samples);
    }
    if (state == PA_STREAM_CREATING || state == PA_STREAM_UNCONNECTED) {
      return queue_play_data(self, sound->samples, sound->num_samples);
    }
    stop_playback(self);
  }

  // No usable stream: create one and queue the sound for when it becomes ready.
  if (!queue_play_data(self, sound->samples, sound->num_samples)) {
    return false;
  }
  if (!start_play_stream(self, sound->sample_rate)) {
    stop_playback(self);
    return false;
  }
  return true;
}

static bool do_prewarm(audio_mixer_t* self, int sample_rate) {
  if (self == NULL || self->ctx == NULL || !self->available ||
      pa_context_get_state(self->ctx) != PA_CONTEXT_READY || sample_rate <= 0) {
    return false;
  }

  // Never disturb a sound that is queued or still playing.
  if (self->play_pending != NULL || self->play_cork_ms != 0) {
    return true;
  }

  // A stream cannot change its sample rate, so reconnect if necessary.
  if (self->play_stream != NULL && self->play_rate != sample_rate) {
    stop_playback(self);
  }

  static const int16_t silence[PLAY_PREWARM_SAMPLES] = {0};

  if (self->play_stream != NULL) {
    const pa_stream_state_t state = pa_stream_get_state(self->play_stream);
    if (state == PA_STREAM_READY) {
      // Start the (corked) stream with silence, so that the sink is kept awake.
      return write_play_data(self, silence, PLAY_PREWARM_SAMPLES);
    }
    if (state == PA_STREAM_CREATING || state == PA_STREAM_UNCONNECTED) {
      return queue_play_data(self, silence, PLAY_PREWARM_SAMPLES);
    }
    stop_playback(self);
  }

  // No usable stream: create one and start it with silence when it becomes ready.
  if (!queue_play_data(self, silence, PLAY_PREWARM_SAMPLES)) {
    return false;
  }
  if (!start_play_stream(self, sample_rate)) {
    stop_playback(self);
    return false;
  }
  return true;
}

// The requests are sent right away, so that they do not have to wait for the next event.

bool audio_mixer_set_volume(audio_mixer_t* self, audio_mixer_device_t device, int volume) {
  const bool result = do_set_volume(self, device, volume);
  if (self != NULL) {
    flush_requests(self);
  }
  return result;
}

bool audio_mixer_set_muted(audio_mixer_t* self, audio_mixer_device_t device, bool muted) {
  const bool result = do_set_muted(self, device, muted);
  if (self != NULL) {
    flush_requests(self);
  }
  return result;
}

bool audio_mixer_play_sound(audio_mixer_t* self, const sound_t* sound) {
  const bool result = do_play_sound(self, sound);
  if (self != NULL) {
    flush_requests(self);
  }
  return result;
}

bool audio_mixer_prewarm(audio_mixer_t* self, int sample_rate) {
  const bool result = do_prewarm(self, sample_rate);
  if (self != NULL) {
    flush_requests(self);
  }
  return result;
}
