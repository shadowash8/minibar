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
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/eventfd.h>
#include <sys/types.h>
#include <threads.h>
#include <unistd.h>

#include <base/fd_watch.h>
#include <base/string_utils.h>
#include <system/sys_utils.h>

#define LOG_MODULE "audio_mixer"
#define LOG_ENABLE_DBG 0
#include <base/log.h>

//-------------------------------------------------------------------------------------------------
// Private.
//-------------------------------------------------------------------------------------------------

#define MAX_VOLUME 150           // Highest volume that can be set (%).
#define TOOL_TIMEOUT_MS 3000     // Time to wait for a backend tool to finish (ms).
#define PROBE_INTERVAL_MS 30000  // Time between backend probes while no backend works (ms).
#define RETRY_DELAY_MS 500       // Delay before a failed state query is retried (ms).
#define MAX_QUERY_FAILURES 3     // Consecutive query failures before the backend is dropped.
#define EVENT_SETTLE_MS 30       // Time to collect further events before querying (ms).
#define EVENT_PROBE_MS 100       // Time to verify that a new event source stays alive (ms).
#define OUTPUT_BUF_SIZE 1024     // Size of the tool output buffer.
#define INSPECT_BUF_SIZE 8192    // Size of the input inspection buffer (wpctl inspect is verbose).
#define CMD_BUF_SIZE 128         // Size of the command buffer.
#define LINE_BUF_SIZE 256        // Size of the event line buffer.
#define NUM_DEVICES 2            // Output and input.

// The external tool that is used to query and control the default audio output.
enum audio_mixer_backend_t {
  AUDIO_MIXER_BACKEND_NONE = 0,  ///< No usable backend.
  AUDIO_MIXER_BACKEND_PACTL,     ///< pactl (PulseAudio or pipewire-pulse).
  AUDIO_MIXER_BACKEND_WPCTL,     ///< wpctl (PipeWire with WirePlumber).
};

// The external tools are slow (fork + exec, up to TOOL_TIMEOUT_MS) so they are run by a worker
// thread. The worker is purely event-driven: it executes the change requests from the main thread
// and queries the state of the default output and input when the sound server reports a change
// through the backend's long-running event source child ("pactl subscribe" or "pw-mon"). There is
// no periodic polling. The worker publishes the state in the mutex-protected shared section; the
// main thread picks it up in audio_mixer_update().
struct audio_mixer_s {
  int ref_count;

  mtx_t mtx;
  thrd_t thread;
  bool thread_created;
  int wakeup_fd;  // eventfd used to wake up the worker (requests, termination).
  int notify_fd;  // eventfd used by the worker to wake up the main loop (new state published).

  // Shared between the threads (guarded by mtx). The request arrays are indexed by
  // audio_mixer_device_t.
  bool terminate;                      // Ask the worker to exit.
  bool volume_requested[NUM_DEVICES];  // A volume change is pending (latest wins).
  int requested_volume[NUM_DEVICES];   // The requested volume.
  bool mute_requested[NUM_DEVICES];    // A mute change is pending (latest wins).
  bool requested_mute[NUM_DEVICES];    // The requested mute state.
  bool shared_available;               // True if shared_state is valid.
  audio_mixer_state_t shared_state;    // The state published by the worker.
  uint32_t generation;                 // Bumped on every change of the published state.

  // Main thread only.
  bool available;             // Cached copy of shared_available.
  audio_mixer_state_t state;  // Cached copy of shared_state.
  uint32_t seen_generation;   // The generation that was last copied to the cache.

  // Worker thread only.
  enum audio_mixer_backend_t backend;  // The active backend (NONE if none works).
  int query_failures;                  // Consecutive failed state queries.
  pid_t event_pid;                     // The event source child (or -1).
  int event_fd;                        // The stdout pipe of the event source (or -1).
  char line_buf[LINE_BUF_SIZE];        // Partial event line.
  size_t line_len;
};

//-------------------------------------------------------------------------------------------------
// Backend definitions.
//-------------------------------------------------------------------------------------------------

// The commands that query and control one device (the default output or input).
typedef struct {
  const char* get_cmd;     // Command that reports the volume.
  const char* get_cmd2;    // Optional second command that reports the mute state (or NULL).
  const char* volume_fmt;  // Format of the command that sets the volume (%d = percent).
  const char* mute_cmd;    // Command that mutes the device.
  const char* unmute_cmd;  // Command that unmutes the device.
} device_cmds_t;

typedef struct {
  const char* name;                // Backend (and tool) name.
  device_cmds_t dev[NUM_DEVICES];  // Per device commands, indexed by audio_mixer_device_t.
  const char* in_check_cmd;        // Command that describes the default input (or NULL if the
                                   // input query fails on its own).
  const char* in_check_ok;         // Substring that the output must contain (or NULL).
  const char* in_check_bad;        // Substring that marks an unusable input (or NULL).
  const char* event_tool;          // Program of the event source (looked up on PATH).
  const char* event_cmd;           // Long-running command that reports sound server events.
  const char* const* event_keys;   // NULL-terminated substrings that mark a relevant event line.
} backend_def_t;

// pactl subscribe prints lines like "Event 'change' on sink #45", "Event 'change' on source #46"
// and "Event 'change' on server" (the latter e.g. when a default device changes). Other
// facilities (sink inputs, clients, ...) are ignored.
static const char* const s_pactl_event_keys[] = {
    " on sink #",
    " on source #",
    " on server",
    NULL,
};

// pw-mon (without properties and parameters) prints a block per object event, starting with a
// line "changed:", "added:" or "removed:". Any object change may affect the default sink (volume,
// mute, device hotplug, default sink metadata), and a follow-up query is cheap.
static const char* const s_wpctl_event_keys[] = {"changed:", "added:", "removed:", NULL};

static const backend_def_t s_backends[] = {
    [AUDIO_MIXER_BACKEND_NONE] = {.name = "none"},
    [AUDIO_MIXER_BACKEND_WPCTL] =
        {
            .name = "wpctl",
            .dev[AUDIO_MIXER_OUTPUT] =
                {
                    .get_cmd = "wpctl get-volume @DEFAULT_AUDIO_SINK@",
                    .get_cmd2 = NULL,
                    .volume_fmt = "wpctl set-volume @DEFAULT_AUDIO_SINK@ %d%%",
                    .mute_cmd = "wpctl set-mute @DEFAULT_AUDIO_SINK@ 1",
                    .unmute_cmd = "wpctl set-mute @DEFAULT_AUDIO_SINK@ 0",
                },
            .dev[AUDIO_MIXER_INPUT] =
                {
                    .get_cmd = "wpctl get-volume @DEFAULT_AUDIO_SOURCE@",
                    .get_cmd2 = NULL,
                    .volume_fmt = "wpctl set-volume @DEFAULT_AUDIO_SOURCE@ %d%%",
                    .mute_cmd = "wpctl set-mute @DEFAULT_AUDIO_SOURCE@ 1",
                    .unmute_cmd = "wpctl set-mute @DEFAULT_AUDIO_SOURCE@ 0",
                },
            // @DEFAULT_AUDIO_SOURCE@ may resolve to the sink when there is no real input, in which
            // case the volume query succeeds and mirrors the output. Check the media class.
            .in_check_cmd = "wpctl inspect @DEFAULT_AUDIO_SOURCE@",
            .in_check_ok = "media.class = \"Audio/Source\"",
            .in_check_bad = NULL,
            .event_tool = "pw-mon",
            // Note: -p (--print-separator) is not supported by all pw-mon versions.
            .event_cmd = "pw-mon -N -o -a",
            .event_keys = s_wpctl_event_keys,
        },
    [AUDIO_MIXER_BACKEND_PACTL] =
        {
            .name = "pactl",
            .dev[AUDIO_MIXER_OUTPUT] =
                {
                    .get_cmd = "pactl get-sink-volume @DEFAULT_SINK@",
                    .get_cmd2 = "pactl get-sink-mute @DEFAULT_SINK@",
                    .volume_fmt = "pactl set-sink-volume @DEFAULT_SINK@ %d%%",
                    .mute_cmd = "pactl set-sink-mute @DEFAULT_SINK@ 1",
                    .unmute_cmd = "pactl set-sink-mute @DEFAULT_SINK@ 0",
                },
            .dev[AUDIO_MIXER_INPUT] =
                {
                    .get_cmd = "pactl get-source-volume @DEFAULT_SOURCE@",
                    .get_cmd2 = "pactl get-source-mute @DEFAULT_SOURCE@",
                    .volume_fmt = "pactl set-source-volume @DEFAULT_SOURCE@ %d%%",
                    .mute_cmd = "pactl set-source-mute @DEFAULT_SOURCE@ 1",
                    .unmute_cmd = "pactl set-source-mute @DEFAULT_SOURCE@ 0",
                },
            // Without a real input the default source is a sink monitor ("*.monitor").
            .in_check_cmd = "pactl get-default-source",
            .in_check_ok = NULL,
            .in_check_bad = ".monitor",
            .event_tool = "pactl",
            .event_cmd = "pactl subscribe",
            .event_keys = s_pactl_event_keys,
        },
};

#define NUM_BACKENDS ((int)(sizeof(s_backends) / sizeof(s_backends[0])))

// Automatic selection order. wpctl comes first: it talks to PipeWire natively, which stays fast
// even while the PulseAudio compatibility server (pipewire-pulse) is busy serving another client
// (e.g. pavucontrol starting up stalls pactl for seconds), and it needs a single process per
// query. pactl serves PulseAudio proper and PipeWire setups without wpctl.
static const enum audio_mixer_backend_t s_auto_order[] = {
    AUDIO_MIXER_BACKEND_WPCTL,
    AUDIO_MIXER_BACKEND_PACTL,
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

// Parse a non-negative integer followed by a '%' sign. Returns true on success.
static bool parse_percent(const char* s, int* value) {
  s = skip_spaces(s);
  if (!isdigit((unsigned char)*s)) {
    return false;
  }
  char* end = NULL;
  int32_t v = 0;
  if (!string_to_int32(s, &v, &end) || *end != '%' || v < 0 || v > 1000) {
    return false;
  }
  *value = (int)v;
  return true;
}

static bool parse_wpctl(const char* output, int* volume, bool* muted) {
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
  double v = 0.0;
  if (!string_to_double(s, &v, &end) || v < 0.0 || v > 10.0) {
    return false;
  }
  *volume = (int)((v * 100.0) + 0.5);
  *muted = (strstr(end, "[MUTED]") != NULL);
  return true;
}

static bool parse_pactl(const char* output, int* volume, bool* muted) {
  // Example: "Volume: front-left: 39669 /  61% / -13.08 dB,   front-right: ...\nMute: no"
  const char* s = strstr(output, "Volume:");
  if (s == NULL) {
    return false;
  }
  s = strchr(s, '/');
  if (s == NULL || !parse_percent(s + 1, volume)) {
    return false;
  }
  *muted = false;
  s = strstr(output, "Mute:");
  if (s != NULL) {
    s = skip_spaces(s + strlen("Mute:"));
    *muted = (strncmp(s, "yes", 3) == 0);
  }
  return true;
}

static bool parse_device_state(enum audio_mixer_backend_t backend,
                               const char* output,
                               int* volume,
                               bool* muted) {
  if (output == NULL) {
    return false;
  }
  *volume = 0;
  *muted = false;
  switch (backend) {
    case AUDIO_MIXER_BACKEND_WPCTL:
      return parse_wpctl(output, volume, muted);
    case AUDIO_MIXER_BACKEND_PACTL:
      return parse_pactl(output, volume, muted);
    case AUDIO_MIXER_BACKEND_NONE:
      break;
  }
  return false;
}

static bool state_equals(const audio_mixer_state_t* a, const audio_mixer_state_t* b) {
  return a->out_volume == b->out_volume && a->out_muted == b->out_muted &&
         a->in_available == b->in_available && a->in_volume == b->in_volume &&
         a->in_muted == b->in_muted;
}

//-------------------------------------------------------------------------------------------------
// Backend handling (worker thread).
//-------------------------------------------------------------------------------------------------

// The outcome of a state query.
typedef enum {
  QUERY_OK = 0,   // The state was parsed.
  QUERY_NONE,     // The tool ran but reported nothing usable (e.g. the device does not exist).
  QUERY_TIMEOUT,  // The tool did not finish in time (the sound server is stalled).
} query_result_t;

// Query the state of one device through the given backend.
static query_result_t query_device(enum audio_mixer_backend_t backend,
                                   audio_mixer_device_t device,
                                   int* volume,
                                   bool* muted) {
  const backend_def_t* def = &s_backends[backend];
  const device_cmds_t* cmds = &def->dev[device];
  if (cmds->get_cmd == NULL) {
    return QUERY_NONE;
  }

  char output[OUTPUT_BUF_SIZE];
  if (!sys_run_capture(cmds->get_cmd, output, sizeof(output), TOOL_TIMEOUT_MS)) {
    return QUERY_TIMEOUT;
  }
  if (cmds->get_cmd2 != NULL) {
    size_t len = strlen(output);
    if (len < sizeof(output) - 1 &&
        !sys_run_capture(cmds->get_cmd2, &output[len], sizeof(output) - len, TOOL_TIMEOUT_MS)) {
      return QUERY_TIMEOUT;
    }
  }

  LOG_DBG("%s output: %s", def->name, output);
  return parse_device_state(backend, output, volume, muted) ? QUERY_OK : QUERY_NONE;
}

// Check if the backend has a real default input (not a sink monitor or the sink itself).
static query_result_t query_input_exists(enum audio_mixer_backend_t backend, bool* exists) {
  const backend_def_t* def = &s_backends[backend];
  const char* cmd = def->in_check_cmd;
  if (cmd == NULL) {
    // The input query itself fails when there is no input.
    *exists = true;
    return QUERY_OK;
  }

  char output[INSPECT_BUF_SIZE];
  if (!sys_run_capture(cmd, output, sizeof(output), TOOL_TIMEOUT_MS)) {
    return QUERY_TIMEOUT;
  }
  size_t len = strlen(output);
  while (len > 0 && isspace((unsigned char)output[len - 1])) {
    output[--len] = 0;
  }
  bool found = (len > 0);
  if (found && def->in_check_ok != NULL) {
    found = (strstr(output, def->in_check_ok) != NULL);
  }
  if (found && def->in_check_bad != NULL) {
    found = (strstr(output, def->in_check_bad) == NULL);
  }
  *exists = found;
  return QUERY_OK;
}

// Query the state of the output and the input through the given backend. The result describes the
// output query; a missing input only clears state->in_available.
static query_result_t query_state(enum audio_mixer_backend_t backend, audio_mixer_state_t* state) {
  *state = (audio_mixer_state_t){0};
  query_result_t result =
      query_device(backend, AUDIO_MIXER_OUTPUT, &state->out_volume, &state->out_muted);
  if (result != QUERY_OK) {
    return result;
  }

  bool exists = false;
  result = query_input_exists(backend, &exists);
  if (result == QUERY_TIMEOUT) {
    return result;
  }
  if (exists) {
    result = query_device(backend, AUDIO_MIXER_INPUT, &state->in_volume, &state->in_muted);
    if (result == QUERY_TIMEOUT) {
      return result;
    }
    state->in_available = (result == QUERY_OK);
  }
  return QUERY_OK;
}

// Run a command that does not produce interesting output. Returns true on success.
static bool run_command(const char* cmd) {
  char output[64];
  return sys_run_capture(cmd, output, sizeof(output), TOOL_TIMEOUT_MS);
}

// Stop the event source child, if any.
static void stop_event_source(audio_mixer_t* self) {
  if (self->event_fd >= 0) {
    close(self->event_fd);
    self->event_fd = -1;
  }
  if (self->event_pid > 0) {
    // SIGCHLD is ignored by the application, so the child is reaped automatically.
    kill(self->event_pid, SIGTERM);
    self->event_pid = -1;
  }
  self->line_len = 0;
}

// Start the event source child of the given backend. Returns true on success.
static bool start_event_source(audio_mixer_t* self, const backend_def_t* def) {
  self->event_fd = sys_spawn_capture(def->event_cmd, &self->event_pid);
  if (self->event_fd < 0) {
    self->event_pid = -1;
    LOG_WARN("failed to start \"%s\"", def->event_cmd);
    return false;
  }
  (void)fcntl(self->event_fd, F_SETFL, O_NONBLOCK);
  LOG_INFO("listening for events from \"%s\"", def->event_cmd);
  return true;
}

// Check that a freshly started event source is still running. A tool that does not understand the
// event command line exits immediately; such a backend is unusable even if its query tool works.
static bool event_source_alive(audio_mixer_t* self) {
  struct pollfd pfd = {.fd = self->event_fd, .events = POLLIN};
  int ret;
  do {
    ret = poll(&pfd, 1, EVENT_PROBE_MS);
  } while (ret < 0 && errno == EINTR);
  if (ret < 0) {
    return false;
  }
  // A timeout means that it is still running. Otherwise it must not have hung up.
  return ret == 0 || (pfd.revents & (POLLHUP | POLLERR)) == 0;
}

// Select the first working backend (automatic selection). A backend is usable if both its tool
// and its event source work.
static void probe_backends(audio_mixer_t* self) {
  for (size_t i = 0; i < sizeof(s_auto_order) / sizeof(s_auto_order[0]); ++i) {
    enum audio_mixer_backend_t backend = s_auto_order[i];
    const backend_def_t* def = &s_backends[backend];
    audio_mixer_state_t state;
    if (!sys_find_on_path(def->name) || query_state(backend, &state) != QUERY_OK ||
        !sys_find_on_path(def->event_tool) || !start_event_source(self, def)) {
      continue;
    }
    if (!event_source_alive(self)) {
      LOG_WARN("\"%s\" exited immediately", def->event_cmd);
      stop_event_source(self);
      continue;
    }
    LOG_INFO("using the %s backend", def->name);
    self->backend = backend;
    return;
  }
  LOG_INFO("no working audio backend found");
}

// Handle a failed backend: drop it so that it is re-probed later (e.g. when the sound server has
// been restarted).
static void handle_failure(audio_mixer_t* self) {
  LOG_WARN("the %s backend failed", s_backends[self->backend].name);
  stop_event_source(self);
  self->backend = AUDIO_MIXER_BACKEND_NONE;
}

// The change requests grabbed from the shared section (indexed by audio_mixer_device_t).
typedef struct {
  bool do_volume[NUM_DEVICES];
  int volume[NUM_DEVICES];
  bool do_mute[NUM_DEVICES];
  bool mute[NUM_DEVICES];
} requests_t;

// Execute the pending change requests (if any) and query the state. Returns true if the state
// was retrieved. A failure with an active backend is transient (e.g. the sound server is busy)
// and is handled by the caller.
static bool run_tools(audio_mixer_t* self, const requests_t* req, audio_mixer_state_t* state) {
  if (self->backend == AUDIO_MIXER_BACKEND_NONE) {
    probe_backends(self);
    if (self->backend == AUDIO_MIXER_BACKEND_NONE) {
      return false;
    }
  }
  const backend_def_t* def = &s_backends[self->backend];

  for (int i = 0; i < NUM_DEVICES; ++i) {
    const device_cmds_t* cmds = &def->dev[i];
    if (req->do_volume[i]) {
      char cmd[CMD_BUF_SIZE];
      snprintf(cmd, sizeof(cmd), cmds->volume_fmt, req->volume[i]);
      if (!run_command(cmd)) {
        LOG_WARN("\"%s\" failed", cmd);
      }
    }
    if (req->do_mute[i]) {
      const char* cmd = req->mute[i] ? cmds->mute_cmd : cmds->unmute_cmd;
      if (!run_command(cmd)) {
        LOG_WARN("\"%s\" failed", cmd);
      }
    }
  }
  return query_state(self->backend, state) == QUERY_OK;
}

// Whether any change request is pending (call with the mutex held).
static bool requests_pending(const audio_mixer_t* self) {
  for (int i = 0; i < NUM_DEVICES; ++i) {
    if (self->volume_requested[i] || self->mute_requested[i]) {
      return true;
    }
  }
  return false;
}

//-------------------------------------------------------------------------------------------------
// Event handling (worker thread).
//-------------------------------------------------------------------------------------------------

// Whether an event line may report a change of the default output (see the event_keys of the
// backend definitions).
static bool is_relevant_event(const backend_def_t* def, const char* line) {
  for (const char* const* key = def->event_keys; *key != NULL; ++key) {
    if (strstr(line, *key) != NULL) {
      return true;
    }
  }
  return false;
}

// Read (non-blocking) and parse the available event source output. Returns true if a relevant
// event was seen. Sets *eof if the event source has ended.
static bool read_events(audio_mixer_t* self, bool* eof) {
  bool relevant = false;
  *eof = false;
  while (true) {
    ssize_t n = read(self->event_fd,
                     &self->line_buf[self->line_len],
                     sizeof(self->line_buf) - 1 - self->line_len);
    if (n < 0) {
      if (errno == EINTR) {
        continue;
      }
      if (errno != EAGAIN) {
        *eof = true;
      }
      break;
    }
    if (n == 0) {
      *eof = true;
      break;
    }
    self->line_len += (size_t)n;
    self->line_buf[self->line_len] = 0;

    // Process the complete lines.
    char* start = self->line_buf;
    char* nl;
    while ((nl = strchr(start, '\n')) != NULL) {
      *nl = 0;
      LOG_DBG("event: %s", start);
      relevant = relevant || is_relevant_event(&s_backends[self->backend], start);
      start = nl + 1;
    }
    size_t rest = self->line_len - (size_t)(start - self->line_buf);
    if (rest == sizeof(self->line_buf) - 1) {
      // An overlong line: drop it.
      rest = 0;
    }
    memmove(self->line_buf, start, rest);
    self->line_len = rest;
    self->line_buf[rest] = 0;
  }
  return relevant;
}

// Wait until the state should be refreshed: a request or termination (wakeup), a relevant server
// event, the end of the event source (failure) or the timeout (-1 = none).
static void wait_for_refresh(audio_mixer_t* self, int timeout) {
  while (true) {
    struct pollfd fds[] = {
        {.fd = self->wakeup_fd, .events = POLLIN},
        {.fd = self->event_fd, .events = POLLIN},
    };
    int ret = poll(fds, sizeof(fds) / sizeof(fds[0]), timeout);
    if (ret < 0) {
      if (errno == EINTR) {
        continue;
      }
      LOG_ERRNO("poll");
      return;
    }
    if (ret == 0) {
      // Timeout: the next probe or retry is due, or the events have settled.
      return;
    }
    if (fds[0].revents != 0) {
      uint64_t value;
      (void)!read(self->wakeup_fd, &value, sizeof(value));
      return;
    }
    if (fds[1].revents != 0) {
      bool eof;
      bool relevant = read_events(self, &eof);
      if (eof || (fds[1].revents & (POLLHUP | POLLERR)) != 0) {
        LOG_WARN("the event source ended");
        handle_failure(self);
        // Wait for the regular probe interval before trying again. The next event source may die
        // just as quickly, and re-probing immediately would then spin.
        timeout = PROBE_INTERVAL_MS;
        continue;
      }
      if (relevant) {
        // Collect further events for a short while (e.g. while a volume slider is dragged) so
        // that a burst results in a single query.
        timeout = EVENT_SETTLE_MS;
      }
    }
  }
}

static int worker_thread(void* arg) {
  audio_mixer_t* self = (audio_mixer_t*)arg;

  while (true) {
    // Grab the pending requests.
    requests_t req;
    mtx_lock(&self->mtx);
    bool terminate = self->terminate;
    for (int i = 0; i < NUM_DEVICES; ++i) {
      req.do_volume[i] = self->volume_requested[i];
      req.volume[i] = self->requested_volume[i];
      req.do_mute[i] = self->mute_requested[i];
      req.mute[i] = self->requested_mute[i];
      self->volume_requested[i] = false;
      self->mute_requested[i] = false;
    }
    mtx_unlock(&self->mtx);
    if (terminate) {
      break;
    }

    // Run the (slow) tools without the lock held.
    audio_mixer_state_t state = {0};
    bool available = run_tools(self, &req, &state);

    // A failed query with an active backend is most likely transient (e.g. the sound server is
    // busy serving another client): keep the last state and retry a few times before giving up.
    int timeout = -1;
    bool publish = true;
    if (available) {
      self->query_failures = 0;
    } else if (self->backend != AUDIO_MIXER_BACKEND_NONE) {
      if (++self->query_failures < MAX_QUERY_FAILURES) {
        LOG_WARN("the %s state query failed (%d/%d); retrying",
                 s_backends[self->backend].name,
                 self->query_failures,
                 MAX_QUERY_FAILURES);
        timeout = RETRY_DELAY_MS;
        publish = false;
      } else {
        handle_failure(self);
        self->query_failures = 0;
      }
    }
    if (self->backend == AUDIO_MIXER_BACKEND_NONE) {
      timeout = PROBE_INTERVAL_MS;
    }

    // Publish the result, unless a new request arrived meanwhile (the result is then stale and
    // would momentarily undo the optimistic state set by the main thread).
    bool published = false;
    mtx_lock(&self->mtx);
    if (publish && !requests_pending(self) &&
        (available != self->shared_available || !state_equals(&state, &self->shared_state))) {
      self->shared_available = available;
      self->shared_state = state;
      ++self->generation;
      published = true;
    }
    mtx_unlock(&self->mtx);

    // Wake up the main loop, so that the new state is picked up right away.
    if (published) {
      const uint64_t value = 1;
      (void)!write(self->notify_fd, &value, sizeof(value));
    }

    // Sleep until the next refresh is due.
    wait_for_refresh(self, timeout);
  }

  stop_event_source(self);
  LOG_INFO("audio mixer thread exiting");
  return 0;
}

// Wake up the worker thread.
static void wake_worker(audio_mixer_t* self) {
  uint64_t value = 1;
  (void)!write(self->wakeup_fd, &value, sizeof(value));
}

//-------------------------------------------------------------------------------------------------
// Public API.
//-------------------------------------------------------------------------------------------------

// All users share a single instance (and thus a single worker thread).
static audio_mixer_t* s_instance;

// Called by the main loop when the worker has published a new state. The state is picked up by
// audio_mixer_update(), which is called as a consequence of the main loop waking up.
static void on_state_published(void* user_data) {
  audio_mixer_t* self = (audio_mixer_t*)user_data;
  uint64_t value;
  (void)!read(self->notify_fd, &value, sizeof(value));
}

audio_mixer_t* audio_mixer_create(void) {
  if (s_instance != NULL) {
    ++s_instance->ref_count;
    return s_instance;
  }

  audio_mixer_t* self = (audio_mixer_t*)calloc(1, sizeof(audio_mixer_t));
  if (self == NULL) {
    return NULL;
  }
  self->event_pid = -1;
  self->event_fd = -1;

  self->wakeup_fd = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
  self->notify_fd = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
  if (self->wakeup_fd < 0 || self->notify_fd < 0 ||
      mtx_init(&self->mtx, mtx_plain) != thrd_success) {
    LOG_ERRNO("failed to set up the audio mixer");
    if (self->wakeup_fd >= 0) {
      close(self->wakeup_fd);
    }
    if (self->notify_fd >= 0) {
      close(self->notify_fd);
    }
    free(self);
    return NULL;
  }
  fd_watch_add(self->notify_fd, on_state_published, self);

  // Start the worker thread. Without it the mixer is simply never available.
  if (thrd_create(&self->thread, worker_thread, self) == thrd_success) {
    self->thread_created = true;
  } else {
    LOG_WARN("failed to create the audio mixer thread");
  }

  self->ref_count = 1;
  s_instance = self;
  return self;
}

void audio_mixer_destroy(audio_mixer_t* self) {
  if (self == NULL || --self->ref_count > 0) {
    return;
  }
  s_instance = NULL;

  if (self->thread_created) {
    mtx_lock(&self->mtx);
    self->terminate = true;
    mtx_unlock(&self->mtx);
    wake_worker(self);
    thrd_join(self->thread, NULL);
  }
  mtx_destroy(&self->mtx);
  fd_watch_remove(self->notify_fd);
  close(self->notify_fd);
  close(self->wakeup_fd);
  free(self);
}

bool audio_mixer_update(audio_mixer_t* self, uint64_t now_ms) {
  (void)now_ms;
  if (self == NULL || !self->thread_created) {
    return false;
  }

  mtx_lock(&self->mtx);
  bool changed = (self->generation != self->seen_generation);
  if (changed) {
    self->seen_generation = self->generation;
    self->available = self->shared_available;
    self->state = self->shared_state;
  }
  mtx_unlock(&self->mtx);
  return changed;
}

bool audio_mixer_get_state(const audio_mixer_t* self, audio_mixer_state_t* state) {
  if (self == NULL || state == NULL || !self->available) {
    return false;
  }
  *state = self->state;
  return true;
}

// Check that a device can be controlled right now (main thread).
static bool device_controllable(const audio_mixer_t* self, audio_mixer_device_t device) {
  if (self == NULL || !self->thread_created || !self->available ||
      (unsigned)device >= NUM_DEVICES) {
    return false;
  }
  return device == AUDIO_MIXER_OUTPUT || self->state.in_available;
}

static int* state_volume(audio_mixer_state_t* state, audio_mixer_device_t device) {
  return device == AUDIO_MIXER_OUTPUT ? &state->out_volume : &state->in_volume;
}

static bool* state_muted(audio_mixer_state_t* state, audio_mixer_device_t device) {
  return device == AUDIO_MIXER_OUTPUT ? &state->out_muted : &state->in_muted;
}

bool audio_mixer_set_volume(audio_mixer_t* self, audio_mixer_device_t device, int volume) {
  if (!device_controllable(self, device)) {
    return false;
  }
  if (volume < 0) {
    volume = 0;
  } else if (volume > MAX_VOLUME) {
    volume = MAX_VOLUME;
  }

  // Hand the request to the worker and update the cached state optimistically. The worker
  // confirms (or corrects) it with a state query right after the change.
  mtx_lock(&self->mtx);
  self->volume_requested[device] = true;
  self->requested_volume[device] = volume;
  *state_volume(&self->shared_state, device) = volume;
  mtx_unlock(&self->mtx);
  wake_worker(self);
  *state_volume(&self->state, device) = volume;
  return true;
}

bool audio_mixer_set_muted(audio_mixer_t* self, audio_mixer_device_t device, bool muted) {
  if (!device_controllable(self, device)) {
    return false;
  }

  // Hand the request to the worker and update the cached state optimistically. The worker
  // confirms (or corrects) it with a state query right after the change.
  mtx_lock(&self->mtx);
  self->mute_requested[device] = true;
  self->requested_mute[device] = muted;
  *state_muted(&self->shared_state, device) = muted;
  mtx_unlock(&self->mtx);
  wake_worker(self);
  *state_muted(&self->state, device) = muted;
  return true;
}

bool audio_mixer_play_sound(audio_mixer_t* self, const sound_t* sound) {
  // TODO(m): Implement playback support.
  (void)self;
  (void)sound;
  return false;
}

bool audio_mixer_prewarm(audio_mixer_t* self, int sample_rate) {
  // TODO(m): Implement playback support.
  (void)self;
  (void)sample_rate;
  return false;
}
