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

#include <limits.h>
#include <math.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/eventfd.h>
#include <unistd.h>

#include <pipewire/context.h>
#include <pipewire/core.h>
#include <pipewire/extensions/metadata.h>
#include <pipewire/keys.h>
#include <pipewire/node.h>
#include <pipewire/pipewire.h>
#include <pipewire/properties.h>
#include <pipewire/proxy.h>
#include <pipewire/stream.h>
#include <pipewire/thread-loop.h>
#include <spa/param/audio/raw-utils.h>
#include <spa/param/param.h>
#include <spa/param/props.h>
#include <spa/pod/builder.h>
#include <spa/pod/iter.h>
#include <spa/utils/dict.h>
#include <spa/utils/hook.h>
#include <spa/utils/json.h>
#include <spa/utils/result.h>
#include <spa/utils/string.h>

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
#define DEVICE_NAME_SIZE 256     // Size of the default device name buffers.
#define NUM_DEVICES 2            // Output and input.

// Low-latency playback of short sounds.
#define PLAY_STREAM_NAME "minibar"
#define PLAY_WARM_MS 30000  // Keep the stream and sink awake after the last sound (ms).

// Default metadata keys, as stored by WirePlumber.
#define DEFAULT_SINK_KEY "default.audio.sink"
#define DEFAULT_SOURCE_KEY "default.audio.source"
#define DEFAULT_METADATA_NAME "default"

// A sink or source node known to the registry.
typedef struct pw_audio_node {
  struct pw_audio_node* next;
  struct audio_mixer_s* mixer;
  uint32_t id;                  // Global id.
  bool is_sink;                 // True for Audio/Sink, false for Audio/Source.
  char name[DEVICE_NAME_SIZE];  // node.name (empty if the node has no name).
  int priority_session;         // priority.session (higher is preferred).
  struct pw_node* node;         // Bound proxy.
  struct spa_hook listener;
  bool props_known;  // True once a Props event has been received.
  uint32_t channels;
  int volume;  // Percent.
  bool muted;
} pw_audio_node_t;

struct audio_mixer_s {
  struct pw_thread_loop* thread_loop;
  struct pw_context* context;
  struct pw_core* core;
  struct pw_registry* registry;
  pw_audio_node_t* nodes;
  struct pw_metadata* metadata;
  struct pw_stream* play_stream;
  int16_t* play_buf;
  size_t play_len;
  size_t play_pos;
  uint64_t play_warm_until_ms;  // Deactivate the stream when the warm period is over (0 = none).
  int ref_count;
  int notify_fd;  // eventfd used by the PipeWire thread to wake up the main loop.
  pw_audio_node_t* active[NUM_DEVICES];  // Selected default devices.
  throttle_t retry;
  struct spa_hook core_listener;
  struct spa_hook registry_listener;
  struct spa_hook metadata_listener;
  struct spa_hook play_listener;
  uint32_t metadata_id;
  uint32_t generation;
  uint32_t seen_generation;
  int play_rate;
  audio_mixer_state_t state;
  audio_mixer_state_t snapshot;
  bool failed;  // The core reported a fatal error (reconnect when the throttle is due).
  bool available;
  bool snapshot_available;
  bool play_active;
  bool play_failed;  // The stream failed; tear it down from audio_mixer_update().
  char default_name[NUM_DEVICES][DEVICE_NAME_SIZE];
};

// All users share a single instance (and thus a single connection to PipeWire).
static audio_mixer_t* s_instance;

// Wake up the main loop, so that audio_mixer_update() is called (from any thread).
static void notify_main_loop(audio_mixer_t* self) {
  const uint64_t value = 1;
  (void)!write(self->notify_fd, &value, sizeof(value));
}

// Called by the main loop when it has been woken up by notify_main_loop(). The new state is picked
// up by audio_mixer_update(), which is called as a consequence of the main loop waking up.
static void on_notified(void* user_data) {
  audio_mixer_t* self = (audio_mixer_t*)user_data;
  uint64_t value;
  (void)!read(self->notify_fd, &value, sizeof(value));
}

static void select_defaults(audio_mixer_t* self);
static void refresh_public_state(audio_mixer_t* self);
static void destroy_play_stream(audio_mixer_t* self);
static bool ensure_play_stream(audio_mixer_t* self, int sample_rate);
static void disconnect(audio_mixer_t* self);

// The linear volume is mapped to a cubic scale, like wpctl and pavucontrol do.
static int percent_from_linear(float linear) {
  if (!(linear > 0.0f)) {
    return 0;
  }
  const float percent = cbrtf(linear) * 100.0f;
  if (percent >= (float)MAX_VOLUME) {
    return MAX_VOLUME;
  }
  return (int)lroundf(percent);
}

static float linear_from_percent(int volume) {
  int percent = volume;
  if (percent < 0) {
    percent = 0;
  } else if (percent > MAX_VOLUME) {
    percent = MAX_VOLUME;
  }
  const float linear = (float)percent / 100.0f;
  return linear * linear * linear;
}

static void mixer_lock(audio_mixer_t* self) {
  if (self->thread_loop != NULL) {
    pw_thread_loop_lock(self->thread_loop);
  }
}

static void mixer_unlock(audio_mixer_t* self) {
  if (self->thread_loop != NULL) {
    pw_thread_loop_unlock(self->thread_loop);
  }
}

static pw_audio_node_t* find_node_by_id(const audio_mixer_t* self, uint32_t id) {
  for (pw_audio_node_t* node = self->nodes; node != NULL; node = node->next) {
    if (node->id == id) {
      return node;
    }
  }
  return NULL;
}

static pw_audio_node_t* find_node_by_name(const audio_mixer_t* self,
                                          const char* name,
                                          bool is_sink) {
  for (pw_audio_node_t* node = self->nodes; node != NULL; node = node->next) {
    if (node->is_sink == is_sink && node->name[0] != '\0' && strcmp(node->name, name) == 0) {
      return node;
    }
  }
  return NULL;
}

static pw_audio_node_t* find_best_node(const audio_mixer_t* self, bool is_sink) {
  pw_audio_node_t* best = NULL;
  for (pw_audio_node_t* node = self->nodes; node != NULL; node = node->next) {
    if (node->is_sink != is_sink) {
      continue;
    }
    if (best == NULL || node->priority_session > best->priority_session) {
      best = node;
    }
  }
  return best;
}

static void refresh_public_state(audio_mixer_t* self) {
  const pw_audio_node_t* out = self->active[AUDIO_MIXER_OUTPUT];
  const pw_audio_node_t* in = self->active[AUDIO_MIXER_INPUT];
  const bool available = (out != NULL) && out->props_known;
  const bool in_available = (in != NULL) && in->props_known;
  const int out_volume = available ? out->volume : 0;
  const bool out_muted = available && out->muted;
  const int in_volume = in_available ? in->volume : 0;
  const bool in_muted = in_available && in->muted;

  if (self->available == available && self->state.in_available == in_available &&
      self->state.out_volume == out_volume && self->state.out_muted == out_muted &&
      self->state.in_volume == in_volume && self->state.in_muted == in_muted) {
    return;
  }

  self->available = available;
  self->state.out_volume = out_volume;
  self->state.out_muted = out_muted;
  self->state.in_available = in_available;
  self->state.in_volume = in_volume;
  self->state.in_muted = in_muted;
  ++self->generation;
  notify_main_loop(self);
}

static void select_defaults(audio_mixer_t* self) {
  for (int i = 0; i < NUM_DEVICES; ++i) {
    const audio_mixer_device_t device = (audio_mixer_device_t)i;
    const bool is_sink = device == AUDIO_MIXER_OUTPUT;

    // Prefer the device that the session manager reports as the default. Fall back to the
    // highest priority device if there is no default (or if it is not in the graph).
    pw_audio_node_t* node = NULL;
    if (self->default_name[i][0] != '\0') {
      node = find_node_by_name(self, self->default_name[i], is_sink);
    }
    if (node == NULL) {
      node = find_best_node(self, is_sink);
    }

    if (node != self->active[device]) {
      if (device == AUDIO_MIXER_OUTPUT) {
        // The playback stream is bound to the sink it was connected to.
        destroy_play_stream(self);
      }
      self->active[device] = node;
    }
  }
  refresh_public_state(self);
}

static void parse_props(pw_audio_node_t* node, const struct spa_pod* param) {
  if (!spa_pod_is_object_type(param, SPA_TYPE_OBJECT_Props)) {
    return;
  }

  bool updated = false;
  const struct spa_pod_prop* prop = spa_pod_find_prop(param, NULL, SPA_PROP_channelVolumes);
  if (prop != NULL) {
    uint32_t n_values = 0;
    const void* values = spa_pod_get_array(&prop->value, &n_values);
    const uint32_t value_type = SPA_POD_ARRAY_VALUE_TYPE(&prop->value);
    const uint32_t value_size = SPA_POD_ARRAY_VALUE_SIZE(&prop->value);
    if (values != NULL && value_type == SPA_TYPE_Float && value_size == sizeof(float) &&
        n_values > 0) {
      const float* floats = (const float*)values;
      const uint32_t n = n_values < SPA_AUDIO_MAX_CHANNELS ? n_values : SPA_AUDIO_MAX_CHANNELS;
      double sum = 0.0;
      for (uint32_t i = 0; i < n; ++i) {
        sum += (double)floats[i];
      }
      node->channels = n_values;
      node->volume = percent_from_linear((float)(sum / (double)n));
      updated = true;
    }
  } else {
    prop = spa_pod_find_prop(param, NULL, SPA_PROP_volume);
    if (prop != NULL) {
      float linear = 0.0f;
      if (spa_pod_get_float(&prop->value, &linear) == 0) {
        node->volume = percent_from_linear(linear);
        updated = true;
      }
    }
  }

  prop = spa_pod_find_prop(param, NULL, SPA_PROP_mute);
  if (prop != NULL) {
    bool muted = false;
    if (spa_pod_get_bool(&prop->value, &muted) == 0) {
      node->muted = muted;
      updated = true;
    }
  }

  if (updated) {
    node->props_known = true;
  }
}

static void node_param_cb(void* data,
                          int seq,
                          uint32_t id,
                          uint32_t index,
                          uint32_t next,
                          const struct spa_pod* param) {
  (void)seq;
  (void)index;
  (void)next;
  pw_audio_node_t* node = (pw_audio_node_t*)data;
  if (id != SPA_PARAM_Props) {
    return;
  }
  parse_props(node, param);
  refresh_public_state(node->mixer);
}

static const struct pw_node_events node_events = {
    PW_VERSION_NODE_EVENTS,
    .param = node_param_cb,
};

static bool node_set_volume(pw_audio_node_t* node, int volume) {
  uint8_t buffer[512];
  struct spa_pod_builder builder = SPA_POD_BUILDER_INIT(buffer, sizeof(buffer));
  const float linear = linear_from_percent(volume);

  const struct spa_pod* param;
  if (node->channels == 0) {
    param = spa_pod_builder_add_object(
        &builder, SPA_TYPE_OBJECT_Props, SPA_PARAM_Props, SPA_PROP_volume, SPA_POD_Float(linear));
  } else {
    const uint32_t channels =
        node->channels < SPA_AUDIO_MAX_CHANNELS ? node->channels : SPA_AUDIO_MAX_CHANNELS;
    float values[SPA_AUDIO_MAX_CHANNELS];
    for (uint32_t i = 0; i < channels; ++i) {
      values[i] = linear;
    }
    param =
        spa_pod_builder_add_object(&builder,
                                   SPA_TYPE_OBJECT_Props,
                                   SPA_PARAM_Props,
                                   SPA_PROP_channelVolumes,
                                   SPA_POD_Array(sizeof(float), SPA_TYPE_Float, channels, values));
  }

  if (param == NULL) {
    return false;
  }
  return pw_node_set_param(node->node, SPA_PARAM_Props, 0, param) >= 0;
}

static bool node_set_muted(pw_audio_node_t* node, bool muted) {
  uint8_t buffer[128];
  struct spa_pod_builder builder = SPA_POD_BUILDER_INIT(buffer, sizeof(buffer));
  const struct spa_pod* param = spa_pod_builder_add_object(
      &builder, SPA_TYPE_OBJECT_Props, SPA_PARAM_Props, SPA_PROP_mute, SPA_POD_Bool(muted));
  if (param == NULL) {
    return false;
  }
  return pw_node_set_param(node->node, SPA_PARAM_Props, 0, param) >= 0;
}

static pw_audio_node_t* controllable_node(const audio_mixer_t* self, audio_mixer_device_t device) {
  if (device != AUDIO_MIXER_OUTPUT && device != AUDIO_MIXER_INPUT) {
    return NULL;
  }
  if (self->thread_loop == NULL) {
    return NULL;
  }
  pw_audio_node_t* node = self->active[device];
  if (node == NULL || node->node == NULL || !node->props_known) {
    return NULL;
  }
  return node;
}

static void play_state_changed_cb(void* data,
                                  enum pw_stream_state old,
                                  enum pw_stream_state state,
                                  const char* error) {
  (void)old;
  audio_mixer_t* self = (audio_mixer_t*)data;
  if (state == PW_STREAM_STATE_ERROR) {
    LOG_WARN("the sound stream failed: %s", error != NULL ? error : "unknown error");
    self->play_failed = true;
    notify_main_loop(self);
  }
}

static void play_process_cb(void* data) {
  audio_mixer_t* self = (audio_mixer_t*)data;
  if (self->play_stream == NULL) {
    return;
  }

  struct pw_buffer* buffer = pw_stream_dequeue_buffer(self->play_stream);
  if (buffer == NULL) {
    return;
  }

  struct spa_buffer* spa_buffer = buffer->buffer;
  struct spa_data* spa_data = spa_buffer->n_datas > 0 ? &spa_buffer->datas[0] : NULL;
  if (spa_data == NULL || spa_data->data == NULL) {
    (void)pw_stream_queue_buffer(self->play_stream, buffer);
    return;
  }

  uint32_t stride = (uint32_t)sizeof(int16_t);
  if (spa_data->chunk != NULL && spa_data->chunk->stride > 0) {
    stride = (uint32_t)spa_data->chunk->stride;
  }

  size_t frames = (size_t)(spa_data->maxsize / stride);
  if (buffer->requested > 0 && buffer->requested < (uint64_t)frames) {
    frames = (size_t)buffer->requested;
  }

  const size_t remaining = self->play_pos < self->play_len ? self->play_len - self->play_pos : 0;
  const size_t num_samples = frames < remaining ? frames : remaining;
  if (num_samples > 0) {
    memcpy(spa_data->data, &self->play_buf[self->play_pos], num_samples * sizeof(int16_t));
    self->play_pos += num_samples;
  }
  if (frames > num_samples) {
    memset((uint8_t*)spa_data->data + (num_samples * sizeof(int16_t)),
           0,
           (frames - num_samples) * sizeof(int16_t));
  }

  if (spa_data->chunk != NULL) {
    spa_data->chunk->offset = 0;
    spa_data->chunk->stride = (int32_t)stride;
    spa_data->chunk->size = (uint32_t)(frames * stride);
  }
  (void)pw_stream_queue_buffer(self->play_stream, buffer);
}

static const struct pw_stream_events play_stream_events = {
    PW_VERSION_STREAM_EVENTS,
    .state_changed = play_state_changed_cb,
    .process = play_process_cb,
};

static void destroy_play_stream(audio_mixer_t* self) {
  if (self->play_stream != NULL) {
    pw_stream_destroy(self->play_stream);
    self->play_stream = NULL;
  }
  self->play_rate = 0;
  self->play_len = 0;
  self->play_pos = 0;
  self->play_active = false;
  self->play_warm_until_ms = 0;
  self->play_failed = false;
}

static bool ensure_play_stream(audio_mixer_t* self, int sample_rate) {
  if (sample_rate <= 0) {
    return false;
  }
  if (self->play_stream != NULL && self->play_rate == sample_rate) {
    return true;
  }

  // A stream cannot change its sample rate.
  destroy_play_stream(self);

  struct pw_properties* props = pw_properties_new(PW_KEY_MEDIA_TYPE,
                                                  "Audio",
                                                  PW_KEY_MEDIA_CATEGORY,
                                                  "Playback",
                                                  PW_KEY_MEDIA_ROLE,
                                                  "Notification",
                                                  PW_KEY_APP_NAME,
                                                  "minibar",
                                                  NULL);
  if (props == NULL) {
    return false;
  }
  self->play_stream = pw_stream_new(self->core, PLAY_STREAM_NAME, props);
  if (self->play_stream == NULL) {
    return false;
  }
  pw_stream_add_listener(self->play_stream, &self->play_listener, &play_stream_events, self);

  struct spa_audio_info_raw info = {
      .format = SPA_AUDIO_FORMAT_S16,
      .rate = (uint32_t)sample_rate,
      .channels = 1,
  };
  uint8_t buffer[256];
  struct spa_pod_builder builder = SPA_POD_BUILDER_INIT(buffer, sizeof(buffer));
  const struct spa_pod* params[1];
  params[0] = spa_format_audio_raw_build(&builder, SPA_PARAM_EnumFormat, &info);
  if (params[0] == NULL) {
    destroy_play_stream(self);
    return false;
  }

  // Suppress false positive: Combining PW_STREAM_FLAG_* values is the intended PipeWire API usage.
  // NOLINTBEGIN(clang-analyzer-optin.core.EnumCastOutOfRange)
  const int result = pw_stream_connect(
      self->play_stream,
      PW_DIRECTION_OUTPUT,
      PW_ID_ANY,
      PW_STREAM_FLAG_AUTOCONNECT | PW_STREAM_FLAG_INACTIVE | PW_STREAM_FLAG_MAP_BUFFERS,
      params,
      1);
  // NOLINTEND(clang-analyzer-optin.core.EnumCastOutOfRange)
  if (result < 0) {
    LOG_WARN("failed to connect the sound stream: %s", spa_strerror(result));
    destroy_play_stream(self);
    return false;
  }

  self->play_rate = sample_rate;
  return true;
}

static uint64_t play_duration_ms(int sample_rate, size_t num_samples) {
  return ((uint64_t)num_samples * 1000ULL) / (uint64_t)(unsigned)sample_rate;
}

static bool set_play_buffer(audio_mixer_t* self, const int16_t* samples, size_t num_samples) {
  const size_t num_bytes = num_samples * sizeof(int16_t);
  int16_t* buffer = (int16_t*)malloc(num_bytes);
  if (buffer == NULL) {
    return false;
  }
  memcpy(buffer, samples, num_bytes);
  free(self->play_buf);
  self->play_buf = buffer;
  self->play_len = num_samples;
  self->play_pos = 0;
  return true;
}

static void add_node(audio_mixer_t* self,
                     uint32_t id,
                     bool is_sink,
                     uint32_t version,
                     const struct spa_dict* props) {
  if (find_node_by_id(self, id) != NULL) {
    return;
  }

  pw_audio_node_t* node = (pw_audio_node_t*)calloc(1, sizeof(pw_audio_node_t));
  if (node == NULL) {
    return;
  }
  node->mixer = self;
  node->id = id;
  node->is_sink = is_sink;

  const char* name = spa_dict_lookup(props, PW_KEY_NODE_NAME);
  if (name != NULL) {
    (void)snprintf(node->name, sizeof(node->name), "%s", name);
  }
  const char* priority = spa_dict_lookup(props, PW_KEY_PRIORITY_SESSION);
  if (priority != NULL) {
    node->priority_session = (int)strtol(priority, NULL, 10);
  }

  node->node =
      (struct pw_node*)pw_registry_bind(self->registry,
                                        id,
                                        PW_TYPE_INTERFACE_Node,
                                        version > PW_VERSION_NODE ? PW_VERSION_NODE : version,
                                        0);
  if (node->node == NULL) {
    free(node);
    return;
  }

  pw_node_add_listener(node->node, &node->listener, &node_events, node);
  uint32_t ids[] = {SPA_PARAM_Props};
  (void)pw_node_subscribe_params(node->node, ids, 1);
  (void)pw_node_enum_params(node->node, 1, SPA_PARAM_Props, 0, UINT32_MAX, NULL);

  node->next = self->nodes;
  self->nodes = node;

  LOG_DBG(
      "new %s: %s (priority %d)", is_sink ? "sink" : "source", node->name, node->priority_session);
  select_defaults(self);
}

static void remove_node(audio_mixer_t* self, uint32_t id) {
  pw_audio_node_t** link = &self->nodes;
  while (*link != NULL) {
    pw_audio_node_t* node = *link;
    if (node->id != id) {
      link = &node->next;
      continue;
    }

    *link = node->next;
    if (self->active[AUDIO_MIXER_OUTPUT] == node) {
      self->active[AUDIO_MIXER_OUTPUT] = NULL;
      destroy_play_stream(self);
    }
    if (self->active[AUDIO_MIXER_INPUT] == node) {
      self->active[AUDIO_MIXER_INPUT] = NULL;
    }
    spa_hook_remove(&node->listener);
    pw_proxy_destroy((struct pw_proxy*)node->node);
    LOG_DBG("removed device: %s", node->name);
    free(node);
    break;
  }
  select_defaults(self);
}

// More recent versions of PipeWire have spa_json_str_object_find(), but for compatibility with
// older versions we use the more generic spa_json helpers.
static int json_object_find_string(const char* obj,
                                   int obj_len,
                                   const char* key,
                                   char* value,
                                   int value_size) {
  struct spa_json iter;
  struct spa_json sub;
  char k[64];
  const char* v = NULL;

  spa_json_init(&iter, obj, (size_t)obj_len);
  if (spa_json_enter_container(&iter, &sub, '{') <= 0) {
    return -1;
  }
  while (spa_json_get_string(&sub, k, (int)sizeof(k)) > 0) {
    int vlen = spa_json_next(&sub, &v);
    if (vlen <= 0) {
      return -1;
    }
    if (spa_streq(k, key)) {
      return spa_json_parse_stringn(v, vlen, value, value_size);
    }
  }
  return -1;
}

static void set_default_name(audio_mixer_t* self, audio_mixer_device_t device, const char* value) {
  char name[DEVICE_NAME_SIZE] = "";
  if (value != NULL && value[0] != '\0') {
    const size_t len = strlen(value);
    if (len <= (size_t)INT_MAX) {
      // WirePlumber stores the default as a JSON object: {"name":"..."}.
      if (json_object_find_string(value, (int)len, "name", name, (int)sizeof(name)) <= 0) {
        if (value[0] == '"') {
          (void)spa_json_parse_stringn(value, (int)len, name, (int)sizeof(name));
        } else {
          (void)snprintf(name, sizeof(name), "%s", value);
        }
      }
    }
  }

  if (strcmp(self->default_name[device], name) == 0) {
    return;
  }
  (void)snprintf(self->default_name[device], DEVICE_NAME_SIZE, "%s", name);
  LOG_DBG("default %s: %s", device == AUDIO_MIXER_OUTPUT ? "sink" : "source", name);
  select_defaults(self);
}

static int metadata_property_cb(void* data,
                                uint32_t subject,
                                const char* key,
                                const char* type,
                                const char* value) {
  (void)subject;
  (void)type;
  audio_mixer_t* self = (audio_mixer_t*)data;

  if (key == NULL) {
    for (int i = 0; i < NUM_DEVICES; ++i) {
      set_default_name(self, (audio_mixer_device_t)i, NULL);
    }
  } else if (spa_streq(key, DEFAULT_SINK_KEY)) {
    set_default_name(self, AUDIO_MIXER_OUTPUT, value);
  } else if (spa_streq(key, DEFAULT_SOURCE_KEY)) {
    set_default_name(self, AUDIO_MIXER_INPUT, value);
  }
  return 0;
}

static const struct pw_metadata_events metadata_events = {
    PW_VERSION_METADATA_EVENTS,
    .property = metadata_property_cb,
};

static void registry_global_cb(void* data,
                               uint32_t id,
                               uint32_t permissions,
                               const char* type,
                               uint32_t version,
                               const struct spa_dict* props) {
  (void)permissions;
  audio_mixer_t* self = (audio_mixer_t*)data;

  if (spa_streq(type, PW_TYPE_INTERFACE_Metadata)) {
    if (self->metadata != NULL) {
      return;
    }
    const char* name = spa_dict_lookup(props, PW_KEY_METADATA_NAME);
    if (!spa_streq(name, DEFAULT_METADATA_NAME)) {
      return;
    }
    self->metadata = (struct pw_metadata*)pw_registry_bind(
        self->registry,
        id,
        PW_TYPE_INTERFACE_Metadata,
        version > PW_VERSION_METADATA ? PW_VERSION_METADATA : version,
        0);
    if (self->metadata == NULL) {
      return;
    }
    self->metadata_id = id;
    pw_metadata_add_listener(self->metadata, &self->metadata_listener, &metadata_events, self);
  } else if (spa_streq(type, PW_TYPE_INTERFACE_Node)) {
    const char* media_class = spa_dict_lookup(props, PW_KEY_MEDIA_CLASS);
    if (spa_streq(media_class, "Audio/Sink")) {
      add_node(self, id, true, version, props);
    } else if (spa_streq(media_class, "Audio/Source")) {
      add_node(self, id, false, version, props);
    }
  }
}

static void registry_global_remove_cb(void* data, uint32_t id) {
  audio_mixer_t* self = (audio_mixer_t*)data;

  if (self->metadata != NULL && id == self->metadata_id) {
    spa_hook_remove(&self->metadata_listener);
    pw_proxy_destroy((struct pw_proxy*)self->metadata);
    self->metadata = NULL;
    self->metadata_id = 0;
    for (int i = 0; i < NUM_DEVICES; ++i) {
      set_default_name(self, (audio_mixer_device_t)i, NULL);
    }
    return;
  }

  remove_node(self, id);
}

static const struct pw_registry_events registry_events = {
    PW_VERSION_REGISTRY_EVENTS,
    .global = registry_global_cb,
    .global_remove = registry_global_remove_cb,
};

static void core_error_cb(void* data, uint32_t id, int seq, int res, const char* message) {
  (void)seq;
  audio_mixer_t* self = (audio_mixer_t*)data;
  LOG_WARN(
      "PipeWire error: %s (%s)", message != NULL ? message : "unknown error", spa_strerror(res));
  if (id == PW_ID_CORE) {
    // Only errors on the core itself are fatal for the connection. Errors on other objects (e.g. a
    // rejected parameter) are reported for debugging only.
    self->failed = true;
    notify_main_loop(self);
  }
}

static const struct pw_core_events core_events = {
    PW_VERSION_CORE_EVENTS,
    .error = core_error_cb,
};

// Start an asynchronous connection attempt. Returns false if the attempt could not be started.
static bool start_connect(audio_mixer_t* self) {
  self->thread_loop = pw_thread_loop_new("minibar", NULL);
  if (self->thread_loop == NULL) {
    return false;
  }
  if (pw_thread_loop_start(self->thread_loop) < 0) {
    pw_thread_loop_destroy(self->thread_loop);
    self->thread_loop = NULL;
    return false;
  }

  pw_thread_loop_lock(self->thread_loop);
  bool ok = false;
  self->context = pw_context_new(pw_thread_loop_get_loop(self->thread_loop), NULL, 0);
  if (self->context != NULL) {
    self->core = pw_context_connect(self->context, NULL, 0);
  }
  if (self->core != NULL) {
    pw_core_add_listener(self->core, &self->core_listener, &core_events, self);
    self->registry = pw_core_get_registry(self->core, PW_VERSION_REGISTRY, 0);
  }
  if (self->registry != NULL) {
    pw_registry_add_listener(self->registry, &self->registry_listener, &registry_events, self);
    ok = true;
  }
  pw_thread_loop_unlock(self->thread_loop);

  if (!ok) {
    LOG_WARN("failed to connect to PipeWire");
    disconnect(self);
    return false;
  }
  LOG_INFO("connecting to PipeWire");
  return true;
}

static void reset_state(audio_mixer_t* self) {
  const bool had_state = self->available || self->state.in_available;
  self->available = false;
  self->state = (audio_mixer_state_t){0};
  self->snapshot = self->state;
  self->snapshot_available = false;
  self->default_name[AUDIO_MIXER_OUTPUT][0] = 0;
  self->default_name[AUDIO_MIXER_INPUT][0] = 0;
  if (had_state) {
    ++self->generation;
  }
}

static void disconnect(audio_mixer_t* self) {
  mixer_lock(self);
  destroy_play_stream(self);
  free(self->play_buf);
  self->play_buf = NULL;

  if (self->metadata != NULL) {
    spa_hook_remove(&self->metadata_listener);
    pw_proxy_destroy((struct pw_proxy*)self->metadata);
    self->metadata = NULL;
  }
  self->metadata_id = 0;

  pw_audio_node_t* node = self->nodes;
  while (node != NULL) {
    pw_audio_node_t* next = node->next;
    spa_hook_remove(&node->listener);
    pw_proxy_destroy((struct pw_proxy*)node->node);
    free(node);
    node = next;
  }
  self->nodes = NULL;
  self->active[AUDIO_MIXER_OUTPUT] = NULL;
  self->active[AUDIO_MIXER_INPUT] = NULL;

  if (self->registry != NULL) {
    pw_proxy_destroy((struct pw_proxy*)self->registry);
    self->registry = NULL;
  }
  if (self->core != NULL) {
    pw_core_disconnect(self->core);
    self->core = NULL;
  }
  if (self->context != NULL) {
    pw_context_destroy(self->context);
    self->context = NULL;
  }
  self->failed = false;
  mixer_unlock(self);

  if (self->thread_loop != NULL) {
    pw_thread_loop_stop(self->thread_loop);
    pw_thread_loop_destroy(self->thread_loop);
    self->thread_loop = NULL;
  }

  reset_state(self);
}

//-------------------------------------------------------------------------------------------------
// Public API.
//-------------------------------------------------------------------------------------------------

audio_mixer_t* audio_mixer_create(void) {
  if (s_instance != NULL) {
    ++s_instance->ref_count;
    return s_instance;
  }

  audio_mixer_t* self = (audio_mixer_t*)calloc(1, sizeof(audio_mixer_t));
  if (self == NULL) {
    return NULL;
  }
  self->notify_fd = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
  if (self->notify_fd < 0) {
    LOG_ERRNO("eventfd");
    free(self);
    return NULL;
  }
  fd_watch_add(self->notify_fd, on_notified, self);

  pw_init(NULL, NULL);
  throttle_init(&self->retry, RETRY_INTERVAL_MS);
  self->ref_count = 1;
  s_instance = self;
  return self;
}

void audio_mixer_destroy(audio_mixer_t* self) {
  if (self == NULL || --self->ref_count > 0) {
    return;
  }
  s_instance = NULL;
  disconnect(self);
  pw_deinit();
  fd_watch_remove(self->notify_fd);
  close(self->notify_fd);
  free(self);
}

bool audio_mixer_update(audio_mixer_t* self, uint64_t now_ms) {
  if (self == NULL) {
    return false;
  }

  if (self->thread_loop == NULL && throttle_ready(&self->retry, now_ms)) {
    (void)start_connect(self);
  }

  if (self->thread_loop != NULL) {
    pw_thread_loop_lock(self->thread_loop);
    const bool failed = self->failed;
    pw_thread_loop_unlock(self->thread_loop);
    if (failed) {
      LOG_INFO("lost the connection to PipeWire");
      disconnect(self);
      throttle_restart(&self->retry, now_ms);
    }
  }

  uint32_t generation;
  if (self->thread_loop != NULL) {
    pw_thread_loop_lock(self->thread_loop);
    self->snapshot = self->state;
    self->snapshot_available = self->available;

    if (self->play_failed) {
      self->play_failed = false;
      destroy_play_stream(self);
    } else if (self->play_active && self->play_stream != NULL &&
               now_ms >= self->play_warm_until_ms) {
      // The warm period is over; cork the stream until the next sound.
      (void)pw_stream_set_active(self->play_stream, false);
      self->play_active = false;
    }

    // Ask to be called again when the warm period is over.
    if (self->play_active && self->play_stream != NULL) {
      wake_at(self->play_warm_until_ms);
    }

    generation = self->generation;
    pw_thread_loop_unlock(self->thread_loop);
  } else {
    generation = self->generation;

    // Ask to be called again for the next connection attempt.
    wake_at(self->retry.next_ms);
  }

  const bool changed = generation != self->seen_generation;
  self->seen_generation = generation;
  return changed;
}

bool audio_mixer_get_state(const audio_mixer_t* self, audio_mixer_state_t* state) {
  if (self == NULL || state == NULL || !self->snapshot_available) {
    return false;
  }
  *state = self->snapshot;
  return true;
}

bool audio_mixer_set_volume(audio_mixer_t* self, audio_mixer_device_t device, int volume) {
  if (self == NULL) {
    return false;
  }
  if (volume < 0) {
    volume = 0;
  } else if (volume > MAX_VOLUME) {
    volume = MAX_VOLUME;
  }

  bool result = false;
  mixer_lock(self);
  pw_audio_node_t* node = controllable_node(self, device);
  if (node != NULL && node_set_volume(node, volume)) {
    // Optimistic update; the device's Props event confirms (or corrects) it.
    node->volume = volume;
    refresh_public_state(self);
    self->snapshot = self->state;
    self->snapshot_available = self->available;
    result = true;
  }
  mixer_unlock(self);
  return result;
}

bool audio_mixer_set_muted(audio_mixer_t* self, audio_mixer_device_t device, bool muted) {
  if (self == NULL) {
    return false;
  }

  bool result = false;
  mixer_lock(self);
  pw_audio_node_t* node = controllable_node(self, device);
  if (node != NULL && node_set_muted(node, muted)) {
    // Optimistic update; the device's Props event confirms (or corrects) it.
    node->muted = muted;
    refresh_public_state(self);
    self->snapshot = self->state;
    self->snapshot_available = self->available;
    result = true;
  }
  mixer_unlock(self);
  return result;
}

bool audio_mixer_play_sound(audio_mixer_t* self, const sound_t* sound) {
  if (self == NULL || sound == NULL || sound->samples == NULL || sound->num_samples == 0 ||
      sound->sample_rate <= 0 || sound->num_samples > (SIZE_MAX / sizeof(int16_t))) {
    return false;
  }

  bool result = false;
  mixer_lock(self);
  if (self->thread_loop != NULL && self->core != NULL && self->available &&
      self->active[AUDIO_MIXER_OUTPUT] != NULL && ensure_play_stream(self, sound->sample_rate) &&
      set_play_buffer(self, sound->samples, sound->num_samples)) {
    // Replace a sound that is still playing or queued.
    (void)pw_stream_flush(self->play_stream, false);
    (void)pw_stream_set_active(self->play_stream, true);
    self->play_active = true;
    self->play_warm_until_ms =
        time_now_ms() + play_duration_ms(sound->sample_rate, sound->num_samples) + PLAY_WARM_MS;
    result = true;
  }
  mixer_unlock(self);
  return result;
}

bool audio_mixer_prewarm(audio_mixer_t* self, int sample_rate) {
  if (self == NULL || sample_rate <= 0) {
    return false;
  }

  bool result = false;
  mixer_lock(self);
  if (self->thread_loop != NULL && self->core != NULL && self->available &&
      self->active[AUDIO_MIXER_OUTPUT] != NULL) {
    // Never disturb a sound that is queued or still playing.
    if (self->play_active && self->play_pos < self->play_len) {
      result = true;
    } else if (ensure_play_stream(self, sample_rate)) {
      (void)pw_stream_set_active(self->play_stream, true);
      self->play_active = true;
      self->play_warm_until_ms = time_now_ms() + PLAY_WARM_MS;
      result = true;
    }
  }
  mixer_unlock(self);
  return result;
}
