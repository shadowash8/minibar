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

#include <system/battery.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#ifdef __linux__
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/netlink.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <unistd.h>
#endif  // __linux__

#ifdef __linux__
#include <base/fd_watch.h>
#include <base/string_utils.h>
#include <base/wake.h>
#endif  // __linux__

#define LOG_MODULE "battery"
#define LOG_ENABLE_DBG 0
#include <base/log.h>

#ifdef __linux__

#define POWER_SUPPLY_DIR "/sys/class/power_supply"
#define SYSFS_PATH_MAX 256

// Reading a battery attribute is expensive on ACPI systems (the kernel evaluates the battery status
// method of the firmware, which talks to the embedded controller), so the status is only read when
// the kernel reports a power supply event, and this often as a fallback for changes that the
// firmware does not report (e.g. a slowly changing charge level).
#define REFRESH_INTERVAL_MS 30000

// The kernel uevent multicast group.
#define UEVENT_GROUP_KERNEL 1U

#endif  // __linux__

struct battery_s {
  int ref_count;
  battery_status_t status;
#ifdef __linux__
  int uevent_fd;             // Kernel uevent socket, or -1 if not available.
  int capacity_fd;           // The "capacity" attribute of the battery, or -1 if no battery.
  int status_fd;             // The "status" attribute of the battery, or -1 if no battery.
  bool refresh_pending;      // True if the status shall be read in the next update.
  uint64_t next_refresh_ms;  // Time of the next fallback refresh (0 = none).
#endif
};

static battery_t* s_instance;

#ifdef __linux__

//-------------------------------------------------------------------------------------------------
// Battery attributes (sysfs).
//-------------------------------------------------------------------------------------------------

static void close_battery(battery_t* self) {
  if (self->capacity_fd >= 0) {
    close(self->capacity_fd);
    self->capacity_fd = -1;
  }
  if (self->status_fd >= 0) {
    close(self->status_fd);
    self->status_fd = -1;
  }
}

static int open_attribute(const char* dir, const char* name) {
  char path[SYSFS_PATH_MAX];
  if (snprintf(path, sizeof(path), "%s/%s/%s", POWER_SUPPLY_DIR, dir, name) >= (int)sizeof(path)) {
    return -1;
  }
  return open(path, O_RDONLY | O_CLOEXEC);
}

// Look for a battery and open its attributes. Returns true if a battery was found.
static bool open_battery(battery_t* self) {
  DIR* dir = opendir(POWER_SUPPLY_DIR);
  if (dir == NULL) {
    return false;
  }

  struct dirent* entry;
  while ((entry = readdir(dir)) != NULL) {
    if (strncmp(entry->d_name, "BAT", 3) != 0) {
      continue;
    }
    self->capacity_fd = open_attribute(entry->d_name, "capacity");
    self->status_fd = open_attribute(entry->d_name, "status");
    if (self->capacity_fd >= 0 && self->status_fd >= 0) {
      LOG_DBG("found battery %s", entry->d_name);
      break;
    }
    close_battery(self);
  }

  closedir(dir);
  return self->capacity_fd >= 0;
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

// Read the status of the open battery. Returns false if the battery is not present (reading the
// attributes of a missing battery fails).
static bool read_battery(battery_t* self, battery_status_t* status) {
  char buf[32];

  if (!read_attribute(self->capacity_fd, buf, sizeof(buf))) {
    return false;
  }
  int32_t capacity = 0;
  (void)string_to_int32(buf, &capacity, NULL);
  if (capacity < 0) {
    capacity = 0;
  } else if (capacity > 100) {
    capacity = 100;
  }
  status->percent = (int)capacity;

  if (!read_attribute(self->status_fd, buf, sizeof(buf))) {
    return false;
  }
  status->charging = (strcmp(buf, "Charging") == 0 || strcmp(buf, "Full") == 0);

  status->present = true;
  return true;
}

static void refresh(battery_t* self, uint64_t now_ms) {
  battery_status_t status = {.present = false, .charging = false, .percent = 0};

  bool have_battery = self->capacity_fd >= 0 || open_battery(self);
  if (have_battery && !read_battery(self, &status)) {
    // The battery has been removed. Look for it (or another one) again.
    close_battery(self);
    have_battery = open_battery(self) && read_battery(self, &status);
  }
  self->status = status;

  // Without a battery we rely on the kernel to tell us when one appears (if it can).
  const bool need_timer = have_battery || self->uevent_fd < 0;
  self->next_refresh_ms = need_timer ? now_ms + REFRESH_INTERVAL_MS : 0;

  LOG_DBG("present=%d charging=%d percent=%d", status.present, status.charging, status.percent);
}

//-------------------------------------------------------------------------------------------------
// Kernel uevents.
//-------------------------------------------------------------------------------------------------

// Check whether a uevent message ("action@devpath\0KEY=value\0...") is about a power supply.
static bool is_power_supply_event(const char* msg, size_t len) {
  static const char key[] = "SUBSYSTEM=power_supply";
  size_t pos = 0;
  while (pos < len) {
    const char* field = &msg[pos];
    const size_t field_len = strnlen(field, len - pos);
    if (field_len == sizeof(key) - 1 && memcmp(field, key, field_len) == 0) {
      return true;
    }
    pos += field_len + 1;
  }
  return false;
}

static void on_uevent(void* user_data) {
  battery_t* self = (battery_t*)user_data;

  // Drain the socket. Several events usually come in a burst (e.g. both the AC adapter and the
  // battery report a change when the power is connected), and they all lead to a single refresh.
  for (;;) {
    char buf[4096];
    struct sockaddr_nl sender = {0};
    socklen_t sender_len = sizeof(sender);
    const ssize_t len =
        recvfrom(self->uevent_fd, buf, sizeof(buf), 0, (struct sockaddr*)&sender, &sender_len);
    if (len < 0) {
      if (errno == ENOBUFS) {
        // Events were lost, so we can not tell whether any of them was relevant.
        self->refresh_pending = true;
        continue;
      }
      break;
    }
    const bool from_kernel = sender_len == sizeof(sender) && sender.nl_pid == 0;
    if (from_kernel && is_power_supply_event(buf, (size_t)len)) {
      self->refresh_pending = true;
    }
  }
}

static int open_uevent_socket(void) {
  const int fd =
      socket(AF_NETLINK, SOCK_DGRAM | SOCK_NONBLOCK | SOCK_CLOEXEC, NETLINK_KOBJECT_UEVENT);
  if (fd < 0) {
    LOG_WARN("could not create a uevent socket: %s", strerror(errno));
    return -1;
  }
  struct sockaddr_nl addr = {.nl_family = AF_NETLINK, .nl_groups = UEVENT_GROUP_KERNEL};
  if (bind(fd, (struct sockaddr*)&addr, sizeof(addr)) < 0) {
    LOG_WARN("could not bind the uevent socket: %s", strerror(errno));
    close(fd);
    return -1;
  }
  return fd;
}

#endif  // __linux__

//-------------------------------------------------------------------------------------------------
// Public API.
//-------------------------------------------------------------------------------------------------

battery_t* battery_create(void) {
  if (s_instance == NULL) {
    s_instance = (battery_t*)calloc(1, sizeof(battery_t));
    if (s_instance == NULL) {
      return NULL;
    }
#ifdef __linux__
    s_instance->capacity_fd = -1;
    s_instance->status_fd = -1;
    s_instance->uevent_fd = open_uevent_socket();
    if (s_instance->uevent_fd >= 0) {
      fd_watch_add(s_instance->uevent_fd, on_uevent, s_instance);
    }
    s_instance->refresh_pending = true;
#endif
  }
  ++s_instance->ref_count;
  return s_instance;
}

void battery_destroy(battery_t* self) {
  if (self == NULL || --self->ref_count > 0) {
    return;
  }
  s_instance = NULL;
#ifdef __linux__
  if (self->uevent_fd >= 0) {
    fd_watch_remove(self->uevent_fd);
    close(self->uevent_fd);
  }
  close_battery(self);
#endif
  free(self);
}

void battery_update(battery_t* self, uint64_t now_ms) {
#ifdef __linux__
  if (self == NULL) {
    return;
  }
  if (self->refresh_pending || (self->next_refresh_ms != 0 && now_ms >= self->next_refresh_ms)) {
    self->refresh_pending = false;
    refresh(self, now_ms);
  }
  if (self->next_refresh_ms != 0) {
    wake_at(self->next_refresh_ms);
  }
#else
  (void)self;
  (void)now_ms;
#endif
}

const battery_status_t* battery_get_status(const battery_t* self) {
  return &self->status;
}
