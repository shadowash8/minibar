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

#include "battery.h"

#include <stddef.h>
#include <stdlib.h>
#ifdef __linux__
#include <dirent.h>
#include <stdio.h>
#include <string.h>
#endif  // __linux__

#define LOG_MODULE "battery"
#define LOG_ENABLE_DBG 0
#include "log.h"

#ifdef __linux__

#define POWER_SUPPLY_DIR "/sys/class/power_supply"
#define SYSFS_PATH_MAX 256

struct battery_s {
  char path[SYSFS_PATH_MAX];  // sysfs directory for the battery, or "" if none found
};

// Reads the first line of a sysfs file into buf (up to buf_size bytes, NUL-terminated).
// Returns true on success.
static bool read_sysfs_file(const char* dir, const char* filename, char* buf, size_t buf_size) {
  char path[SYSFS_PATH_MAX];
  if (snprintf(path, sizeof(path), "%s/%s", dir, filename) >= (int)sizeof(path)) {
    return false;
  }

  FILE* f = fopen(path, "r");
  if (f == NULL) {
    return false;
  }

  bool ok = (fgets(buf, (int)buf_size, f) != NULL);
  fclose(f);

  if (ok) {
    // Strip trailing newline.
    size_t len = strlen(buf);
    if (len > 0 && buf[len - 1] == '\n') {
      buf[len - 1] = '\0';
    }
  }

  return ok;
}

#else

struct battery_s {
  int dummy;
};

#endif  // __linux__

//-------------------------------------------------------------------------------------------------
// Public API.
//-------------------------------------------------------------------------------------------------

battery_t* battery_create(void) {
  battery_t* bat = malloc(sizeof(battery_t));
  if (bat == NULL) {
    return NULL;
  }

#ifdef __linux__
  bat->path[0] = '\0';

  DIR* dir = opendir(POWER_SUPPLY_DIR);
  if (dir == NULL) {
    LOG_WARN("could not open " POWER_SUPPLY_DIR);
    return bat;
  }

  struct dirent* entry;
  while ((entry = readdir(dir)) != NULL) {
    if (strncmp(entry->d_name, "BAT", 3) == 0) {
      if (snprintf(bat->path, sizeof(bat->path), "%s/%s", POWER_SUPPLY_DIR, entry->d_name) >=
          (int)sizeof(bat->path)) {
        bat->path[0] = '\0';
        LOG_WARN("battery sysfs path too long, ignoring");
      } else {
        LOG_DBG("found battery at %s", bat->path);
      }
      break;
    }
  }

  closedir(dir);

  if (bat->path[0] == '\0') {
    LOG_WARN("no battery found in " POWER_SUPPLY_DIR);
  }
#else
  bat->dummy = 0;
#endif  // __linux__

  return bat;
}

void battery_destroy(battery_t* bat) {
  free(bat);
}

battery_status_t battery_query(battery_t* bat) {
  battery_status_t status = {.present = false, .charging = false, .percent = 0};

#ifdef __linux__
  if (bat == NULL || bat->path[0] == '\0') {
    return status;
  }

  // Check whether the battery is physically present.
  char buf[32];
  if (!read_sysfs_file(bat->path, "present", buf, sizeof(buf))) {
    return status;
  }
  if (strcmp(buf, "1") != 0) {
    return status;
  }
  status.present = true;

  // Read charge percentage.
  if (read_sysfs_file(bat->path, "capacity", buf, sizeof(buf))) {
    int cap = atoi(buf);
    if (cap < 0) {
      cap = 0;
    } else if (cap > 100) {
      cap = 100;
    }
    status.percent = cap;
  }

  // Determine charging state.
  if (read_sysfs_file(bat->path, "status", buf, sizeof(buf))) {
    status.charging = (strcmp(buf, "Charging") == 0 || strcmp(buf, "Full") == 0);
  }
#else
  (void)bat;
#endif  // __linux__

  return status;
}
