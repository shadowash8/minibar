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

#include <input/key_repeat.h>

#include <errno.h>
#include <stdint.h>
#include <stdlib.h>
#include <sys/timerfd.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#define LOG_MODULE "key_repeat"
#define LOG_ENABLE_DBG 0
#include <base/log.h>

// Defaults used until the compositor advertises its settings.
#define DEFAULT_REPEAT_RATE 25
#define DEFAULT_REPEAT_DELAY_MS 600

#define NS_PER_MS 1000000L
#define NS_PER_S 1000000000L

struct key_repeat_s {
  int fd;
  int32_t rate;      // Repeats per second (<= 0 disables repeats).
  int32_t delay_ms;  // Delay before the first repeat.
  uint32_t keycode;  // The currently repeating key code.
  bool active;       // A repeat is armed for keycode.
};

//-------------------------------------------------------------------------------------------------
// Helpers.
//-------------------------------------------------------------------------------------------------

static void set_timer(key_repeat_t* self, const struct itimerspec* spec) {
  if (timerfd_settime(self->fd, 0, spec, NULL) < 0) {
    LOG_ERRNO("failed to set key repeat timer");
  }
}

//-------------------------------------------------------------------------------------------------
// Public API.
//-------------------------------------------------------------------------------------------------

key_repeat_t* key_repeat_create(void) {
  key_repeat_t* self = (key_repeat_t*)calloc(1, sizeof(*self));
  if (self == NULL) {
    return NULL;
  }

  self->fd = timerfd_create(CLOCK_MONOTONIC, TFD_NONBLOCK | TFD_CLOEXEC);
  if (self->fd < 0) {
    LOG_ERRNO("failed to create key repeat timer");
    free(self);
    return NULL;
  }

  self->rate = DEFAULT_REPEAT_RATE;
  self->delay_ms = DEFAULT_REPEAT_DELAY_MS;

  return self;
}

void key_repeat_destroy(key_repeat_t* self) {
  if (self == NULL) {
    return;
  }

  close(self->fd);
  free(self);
}

int key_repeat_get_fd(const key_repeat_t* self) {
  return self != NULL ? self->fd : -1;
}

void key_repeat_set_info(key_repeat_t* self, int32_t rate, int32_t delay) {
  if (self == NULL) {
    return;
  }

  key_repeat_stop(self);
  self->rate = rate;
  self->delay_ms = delay > 0 ? delay : 0;
}

void key_repeat_start(key_repeat_t* self, uint32_t keycode) {
  if (self == NULL) {
    return;
  }

  key_repeat_stop(self);
  if (self->rate <= 0) {
    return;
  }

  // Note: An all-zero it_value disarms the timer, so use at least 1 ns for the initial delay.
  const long interval_ns = NS_PER_S / self->rate;
  const long delay_ns = (long)(self->delay_ms % 1000) * NS_PER_MS;
  const struct itimerspec spec = {
      .it_interval = {.tv_sec = interval_ns / NS_PER_S, .tv_nsec = interval_ns % NS_PER_S},
      .it_value = {.tv_sec = self->delay_ms / 1000, .tv_nsec = delay_ns > 0 ? delay_ns : 1},
  };
  set_timer(self, &spec);

  self->keycode = keycode;
  self->active = true;
}

void key_repeat_stop(key_repeat_t* self) {
  if (self == NULL || !self->active) {
    return;
  }

  // Disarming the timer also clears any pending expirations.
  const struct itimerspec spec = {0};
  set_timer(self, &spec);
  self->active = false;
}

void key_repeat_release(key_repeat_t* self, uint32_t keycode) {
  if (self != NULL && self->active && self->keycode == keycode) {
    key_repeat_stop(self);
  }
}

bool key_repeat_dispatch(key_repeat_t* self, uint32_t* keycode) {
  if (self == NULL || keycode == NULL) {
    return false;
  }

  uint64_t expirations = 0;
  const ssize_t count = read(self->fd, &expirations, sizeof(expirations));
  if (count != (ssize_t)sizeof(expirations)) {
    if (count < 0 && errno != EAGAIN && errno != EINTR) {
      LOG_ERRNO("failed to read key repeat timer");
    }
    return false;
  }

  if (!self->active || expirations == 0) {
    return false;
  }

  *keycode = self->keycode;
  return true;
}
