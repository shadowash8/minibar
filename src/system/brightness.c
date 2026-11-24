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

#include <system/brightness.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#ifdef __linux__
#include <dirent.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/types.h>
#include <unistd.h>
#endif  // __linux__

#include <base/string_utils.h>
#include <base/time_utils.h>
#include <base/wake.h>
#include <system/logind.h>
#define LOG_MODULE "brightness"
#define LOG_ENABLE_DBG 0
#include <base/log.h>

#include "uevent.h"

#ifdef __linux__

#define BACKLIGHT_DIR "/sys/class/backlight"
#define SYSFS_PATH_MAX 256
#define DEVICE_NAME_MAX 64

// After a change that was made here, the requested brightness is kept for a while, regardless of
// what the kernel reports, so that a series of changes (e.g. when dragging a slider) does not make
// the widget jump back to an outdated value while the request is still in flight.
#define LOCAL_HOLD_MS 500

// Fallback for systems where uevents are unavailable: read the state this often.
#define REFRESH_INTERVAL_MS 30000

#endif  // __linux__

struct brightness_s {
  int ref_count;
  brightness_state_t state;
#ifdef __linux__
  bool have_uevents;             // True if the kernel tells us about backlight events.
  int actual_fd;                 // The "actual_brightness" attribute of the backlight, or -1.
  int brightness_fd;             // The "brightness" attribute of the backlight, or -1.
  bool writable;                 // True if the "brightness" attribute was opened for writing.
  int max_value;                 // The cached maximum brightness value.
  char device[DEVICE_NAME_MAX];  // The name of the backlight device.
  bool refresh_pending;          // True if the state shall be read in the next update.
  uint64_t hold_until_ms;        // Time until a local change wins over the kernel state (0 = none).
  uint64_t next_refresh_ms;      // Time of the next fallback refresh (0 = none).
#endif
  logind_t* logind;  // Sets the brightness with the privileges of the session (may be NULL).
};

static brightness_t* s_instance;

#ifdef __linux__

//-------------------------------------------------------------------------------------------------
// Backlight attributes (sysfs).
//-------------------------------------------------------------------------------------------------

static int open_attribute(const char* device, const char* name, int flags) {
  char path[SYSFS_PATH_MAX];
  if (snprintf(path, sizeof(path), "%s/%s/%s", BACKLIGHT_DIR, device, name) >= (int)sizeof(path)) {
    return -1;
  }
  return open(path, flags | O_CLOEXEC);
}

// Read the first line of an open sysfs attribute into buf (NUL-terminated). Sysfs regenerates the
// contents for every read from the start of the file, so the file is kept open.
static bool read_attribute(int fd, char* buf, size_t buf_size) {
  const ssize_t len = pread(fd, buf, buf_size - 1, 0);
  if (len <= 0) {
    return false;
  }
  buf[len] = 0;
  char* newline = strchr(buf, '\n');
  if (newline != NULL) {
    *newline = 0;
  }
  return true;
}

static bool read_attribute_int(int fd, int* value) {
  char buf[32];
  if (!read_attribute(fd, buf, sizeof(buf))) {
    return false;
  }
  int32_t v;
  if (!string_to_int32(buf, &v, NULL)) {
    return false;
  }
  *value = (int)v;
  return true;
}

static void close_device(brightness_t* self) {
  if (self->actual_fd >= 0) {
    close(self->actual_fd);
    self->actual_fd = -1;
  }
  if (self->brightness_fd >= 0) {
    close(self->brightness_fd);
    self->brightness_fd = -1;
  }
  self->max_value = 0;
  self->writable = false;
  self->device[0] = 0;
}

// Check if a backlight device is driven by the firmware. Such devices (e.g. "acpi_video0") only
// offer a few coarse brightness steps, so a platform device is preferred when there is one.
static bool is_firmware_device(const char* device) {
  const int fd = open_attribute(device, "type", O_RDONLY);
  if (fd < 0) {
    return false;
  }
  char buf[32];
  const bool firmware = read_attribute(fd, buf, sizeof(buf)) && strcmp(buf, "firmware") == 0;
  close(fd);
  return firmware;
}

static bool open_device(brightness_t* self, const char* device) {
  // The device name is also passed to logind, so never truncate it.
  if (strlen(device) >= sizeof(self->device)) {
    LOG_WARN("backlight device name is too long: %s", device);
    return false;
  }

  const int max_fd = open_attribute(device, "max_brightness", O_RDONLY);
  if (max_fd < 0) {
    return false;
  }

  // The maximum never changes for a device, so it is only read here.
  int max_value;
  const bool have_max = read_attribute_int(max_fd, &max_value) && max_value > 0;
  close(max_fd);
  if (!have_max) {
    return false;
  }

  // The "brightness" attribute is opened for writing too, as a fallback for when logind is not
  // available. A read-only attribute is still useful for showing the current level.
  int brightness_fd = open_attribute(device, "brightness", O_RDWR);
  const bool writable = brightness_fd >= 0;
  if (brightness_fd < 0) {
    brightness_fd = open_attribute(device, "brightness", O_RDONLY);
  }
  if (brightness_fd < 0) {
    return false;
  }

  self->brightness_fd = brightness_fd;
  self->writable = writable;
  self->actual_fd = open_attribute(device, "actual_brightness", O_RDONLY);
  self->max_value = max_value;
  snprintf(self->device, sizeof(self->device), "%s", device);

  LOG_DBG("found backlight %s (max %d)", device, max_value);
  return true;
}

// Look for a backlight device and open its attributes. Returns true if one was found.
static bool open_backlight(brightness_t* self) {
  DIR* dir = opendir(BACKLIGHT_DIR);
  if (dir == NULL) {
    return false;
  }

  char fallback[DEVICE_NAME_MAX] = "";
  bool found = false;
  struct dirent* entry;
  while (!found && (entry = readdir(dir)) != NULL) {
    if (entry->d_name[0] == '.') {
      continue;
    }
    if (is_firmware_device(entry->d_name)) {
      if (fallback[0] == 0) {
        snprintf(fallback, sizeof(fallback), "%s", entry->d_name);
      }
      continue;
    }
    found = open_device(self, entry->d_name);
  }
  if (!found && fallback[0] != 0) {
    found = open_device(self, fallback);
  }

  closedir(dir);
  return found;
}

// Read the current brightness. Returns false if the device has gone away.
static bool read_device(brightness_t* self) {
  if (self->brightness_fd < 0 && !open_backlight(self)) {
    return false;
  }

  int value;
  // Some drivers expose actual_brightness but fail to read it. Fall back to brightness in that case
  // (as well as when the attribute is not present at all).
  const bool have_value = (self->actual_fd >= 0 && read_attribute_int(self->actual_fd, &value)) ||
                          read_attribute_int(self->brightness_fd, &value);
  if (!have_value) {
    close_device(self);
    return false;
  }
  const int max_value = self->max_value;

  if (value < 0) {
    value = 0;
  } else if (value > max_value) {
    value = max_value;
  }

  self->state.available = true;
  self->state.percent = (int)(((int64_t)value * 100 + max_value / 2) / max_value);

  LOG_DBG("brightness %d/%d (%d%%)", value, max_value, self->state.percent);
  return true;
}

// A readable backlight is not necessarily controllable. logind can change it even when the sysfs
// attribute is read-only.
static void update_state_flags(brightness_t* self) {
  self->state.controllable =
      self->state.available && (self->writable || logind_is_connected(self->logind));
}

static void refresh(brightness_t* self) {
  if (!read_device(self)) {
    // The device may have been replaced (e.g. a module was reloaded). Look for a new one.
    if (!open_backlight(self) || !read_device(self)) {
      close_device(self);
      self->state = (brightness_state_t){0};
    }
  }
  update_state_flags(self);
}

// Write the brightness attribute directly (requires write permission).
static bool write_sysfs(brightness_t* self, int absolute) {
  if (self->brightness_fd < 0) {
    return false;
  }
  char buf[16];
  const int len = snprintf(buf, sizeof(buf), "%d\n", absolute);
  return len > 0 && pwrite(self->brightness_fd, buf, (size_t)len, 0) == len;
}

// Show a local change immediately. The kernel state is read again after LOCAL_HOLD_MS.
static void apply_local_change(brightness_t* self, int percent) {
  self->state.percent = percent;
  self->hold_until_ms = time_now_ms() + LOCAL_HOLD_MS;
  wake_at(self->hold_until_ms);
}

//-------------------------------------------------------------------------------------------------
// Kernel uevents.
//-------------------------------------------------------------------------------------------------

static void on_uevent(void* user_data) {
  brightness_t* self = (brightness_t*)user_data;
  self->refresh_pending = true;
}

#endif  // __linux__

//-------------------------------------------------------------------------------------------------
// Public API.
//-------------------------------------------------------------------------------------------------

brightness_t* brightness_create(void) {
  if (s_instance == NULL) {
    s_instance = (brightness_t*)calloc(1, sizeof(brightness_t));
    if (s_instance == NULL) {
      return NULL;
    }
    s_instance->logind = logind_create();
#ifdef __linux__
    s_instance->actual_fd = -1;
    s_instance->brightness_fd = -1;
    s_instance->have_uevents = uevent_subscribe("backlight", on_uevent, s_instance);
    s_instance->refresh_pending = true;
#endif
  }
  ++s_instance->ref_count;
  return s_instance;
}

void brightness_destroy(brightness_t* self) {
  if (self == NULL || --self->ref_count > 0) {
    return;
  }
  s_instance = NULL;
#ifdef __linux__
  uevent_unsubscribe(on_uevent, self);
  close_device(self);
#endif
  logind_destroy(self->logind);
  free(self);
}

void brightness_update(brightness_t* self, uint64_t now_ms) {
  if (self == NULL) {
    return;
  }
  logind_update(self->logind, now_ms);
#ifdef __linux__
  update_state_flags(self);
  if (self->hold_until_ms != 0) {
    if (now_ms < self->hold_until_ms) {
      // Come back when the local change has had time to take effect.
      wake_at(self->hold_until_ms);
      return;
    }
    self->hold_until_ms = 0;
    self->refresh_pending = true;
  }
  if (self->refresh_pending || (self->next_refresh_ms != 0 && now_ms >= self->next_refresh_ms)) {
    self->refresh_pending = false;
    refresh(self);

    // Without uevents, a change that is made elsewhere is only found by looking for it.
    self->next_refresh_ms = self->have_uevents ? 0 : now_ms + REFRESH_INTERVAL_MS;
  }
  if (self->next_refresh_ms != 0) {
    wake_at(self->next_refresh_ms);
  }
#else
  (void)now_ms;
#endif
}

const brightness_state_t* brightness_get_state(const brightness_t* self) {
  return &self->state;
}

bool brightness_set_percent(brightness_t* self, int percent) {
  if (self == NULL || !self->state.available) {
    return false;
  }

  // Note: We don't allow 0% since that might turn off the display - which complicates the UX.
  if (percent < 1) {
    percent = 1;
  } else if (percent > 100) {
    percent = 100;
  }

#ifdef __linux__
  const int absolute = (int)(((int64_t)percent * self->max_value + 50) / 100);

  // logind is preferred, since it needs no write access to the device. A request that it rejects
  // is not retried: the state is read back when the hold expires, which undoes the local change.
  const bool ok = logind_set_brightness(self->logind, self->device, (uint32_t)absolute) ||
                  write_sysfs(self, absolute);
  if (ok) {
    apply_local_change(self, percent);
  }

  return ok;
#else
  return false;
#endif
}
