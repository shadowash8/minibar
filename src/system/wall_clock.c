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

#include <system/wall_clock.h>

#include <stddef.h>
#include <string.h>

#ifdef __linux__
#include <sys/timerfd.h>
#include <unistd.h>

#include <base/fd_watch.h>
#endif

#define LOG_MODULE "wall_clock"
#define LOG_ENABLE_DBG 0
#include <base/log.h>

static int s_ref_count;
static uint32_t s_generation;

#ifdef __linux__

// A timer that is set to expire in the far future, and that is cancelled by the kernel when the
// wall clock jumps.
static int s_timer_fd = -1;

static void arm_timer(void) {
  struct itimerspec spec = {0};
  spec.it_value.tv_sec = time(NULL) + (time_t)(365 * 24 * 3600);
  if (timerfd_settime(s_timer_fd, TFD_TIMER_ABSTIME | TFD_TIMER_CANCEL_ON_SET, &spec, NULL) != 0) {
    LOG_ERRNO("failed to arm the wall clock timer");
  }
}

// Called by the main loop when the timer was cancelled (the wall clock jumped), or has expired.
static void on_timer(void* user_data) {
  (void)user_data;
  uint64_t expirations;
  (void)!read(s_timer_fd, &expirations, sizeof(expirations));
  ++s_generation;
  LOG_DBG("the wall clock jumped");
  arm_timer();
}

#endif  // __linux__

void wall_clock_watch(void) {
  ++s_ref_count;
  if (s_ref_count > 1) {
    return;
  }
#ifdef __linux__
  s_timer_fd = timerfd_create(CLOCK_REALTIME, TFD_NONBLOCK | TFD_CLOEXEC);
  if (s_timer_fd < 0) {
    LOG_ERRNO("failed to create the wall clock timer");
    return;
  }
  arm_timer();
  fd_watch_add(s_timer_fd, on_timer, NULL);
#endif
}

void wall_clock_unwatch(void) {
  if (s_ref_count == 0) {
    return;
  }
  --s_ref_count;
  if (s_ref_count > 0) {
    return;
  }
#ifdef __linux__
  if (s_timer_fd >= 0) {
    fd_watch_remove(s_timer_fd);
    close(s_timer_fd);
    s_timer_fd = -1;
  }
#endif
}

uint32_t wall_clock_generation(void) {
  return s_generation;
}

uint32_t wall_clock_ms_until_next(const struct timespec* now, bool minute) {
  // Time into the current second or minute (ms), rounded down.
  const uint32_t period_ms = minute ? 60000U : 1000U;
  uint32_t elapsed_ms = (uint32_t)(now->tv_nsec / 1000000L);
  if (minute) {
    int64_t sec = (int64_t)now->tv_sec % 60;
    if (sec < 0) {
      sec += 60;
    }
    elapsed_ms += (uint32_t)sec * 1000U;
  }
  if (elapsed_ms >= period_ms) {
    elapsed_ms = period_ms - 1U;
  }

  // Rounding the elapsed time down rounds the remaining time up, so that we never end up just
  // before the second or the minute.
  return period_ms - elapsed_ms;
}

bool wall_clock_format_has_seconds(const char* format) {
  if (format == NULL) {
    return false;
  }
  for (const char* p = format; *p != 0; ++p) {
    if (*p != '%') {
      continue;
    }

    // Skip flags, the field width and modifiers.
    ++p;
    while (*p != 0 && strchr("_-0^#123456789EO", *p) != NULL) {
      ++p;
    }
    if (*p == 0) {
      break;
    }

    // Seconds, time (24 h), seconds since the epoch, the date and time of the locale, the time of
    // the locale, time (12 h) and the date and time in the date(1) format.
    if (strchr("STscXr+", *p) != NULL) {
      return true;
    }
  }
  return false;
}
