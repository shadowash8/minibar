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

#include <system/sys_info.h>

#include <dirent.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/statvfs.h>
#include <sys/utsname.h>
#include <unistd.h>

#include <base/string_utils.h>

#define LOG_MODULE "sys_info"
#define LOG_ENABLE_DBG 0
#include <base/log.h>

//-------------------------------------------------------------------------------------------------
// Private.
//-------------------------------------------------------------------------------------------------

#define PATH_SIZE 512
#define LINE_SIZE 512
#define NAME_SIZE 128

#define AMD_VENDOR_ID 0x1002U
#define INTEL_VENDOR_ID 0x8086U
#define NVIDIA_VENDOR_ID 0x10deU

// PCI vendors with a well known short name.
static const struct {
  unsigned id;
  const char* name;
} PCI_VENDORS[] = {
    {AMD_VENDOR_ID, "AMD"},
    {INTEL_VENDOR_ID, "Intel"},
    {NVIDIA_VENDOR_ID, "NVIDIA"},
};

// Block devices that are not fixed disks.
static const char* const VIRTUAL_DISK_PREFIXES[] =
    {"loop", "ram", "zram", "dm-", "md", "sr", "fd", "nbd"};

// Strip leading and trailing whitespace (in place).
static void trim(char* str) {
  size_t len = strlen(str);
  while (len > 0 && is_whitespace(str[len - 1])) {
    str[--len] = 0;
  }
  size_t start = 0;
  while (is_whitespace(str[start])) {
    ++start;
  }
  memmove(str, &str[start], len - start + 1);
}

static bool starts_with(const char* str, const char* prefix) {
  return strncmp(str, prefix, strlen(prefix)) == 0;
}

// Remove a suffix from a string (in place). Returns true if the suffix was removed.
static bool strip_suffix(char* str, const char* suffix) {
  const size_t len = strlen(str);
  const size_t suffix_len = strlen(suffix);
  if (len < suffix_len || strcmp(&str[len - suffix_len], suffix) != 0) {
    return false;
  }
  str[len - suffix_len] = 0;
  return true;
}

// Remove all occurrences of a substring (in place).
static void remove_all(char* str, const char* sub) {
  const size_t sub_len = strlen(sub);
  char* pos = str;
  while ((pos = strstr(pos, sub)) != NULL) {
    memmove(pos, pos + sub_len, strlen(pos + sub_len) + 1);
  }
}

// Read the first line of a file, without surrounding whitespace.
static bool read_line(const char* path, char* buf, size_t size) {
  FILE* file = fopen(path, "re");
  if (file == NULL) {
    return false;
  }
  const bool ok = fgets(buf, (int)size, file) != NULL;
  fclose(file);
  if (ok) {
    trim(buf);
  }
  return ok;
}

static bool read_u64(const char* path, int base, uint64_t* value) {
  char buf[64];
  if (!read_line(path, buf, sizeof(buf))) {
    return false;
  }
  char* end = NULL;
  *value = strtoull(buf, &end, base);
  return end != buf;
}

// Find the first "key<sep>value" line of a file and get its value, without surrounding whitespace
// and quotes.
static bool find_value(const char* path, const char* key, char sep, char* buf, size_t size) {
  FILE* file = fopen(path, "re");
  if (file == NULL) {
    return false;
  }

  const size_t key_len = strlen(key);
  bool found = false;
  bool at_line_start = true;
  char line[LINE_SIZE];
  while (!found && fgets(line, sizeof(line), file) != NULL) {
    // Long lines are read in several chunks. Only the first chunk can hold the key.
    const bool is_line_start = at_line_start;
    at_line_start = strchr(line, '\n') != NULL;
    if (!is_line_start || !starts_with(line, key)) {
      continue;
    }
    const char* pos = &line[key_len];
    while (*pos == ' ' || *pos == '\t') {
      ++pos;
    }
    if (*pos != sep) {
      continue;
    }
    snprintf(buf, size, "%s", pos + 1);
    trim(buf);
    const size_t len = strlen(buf);
    if (len >= 2 && (buf[0] == '"' || buf[0] == '\'') && buf[len - 1] == buf[0]) {
      buf[len - 1] = 0;
      memmove(buf, &buf[1], len - 1);
    }
    found = true;
  }
  fclose(file);
  return found;
}

static char* strdup_non_empty(const char* str) {
  return str[0] != 0 ? strdup(str) : NULL;
}

//-------------------------------------------------------------------------------------------------
// Operating system.
//-------------------------------------------------------------------------------------------------

static char* query_os_name(const struct utsname* uts) {
  char name[NAME_SIZE];
  if (find_value("/etc/os-release", "PRETTY_NAME", '=', name, sizeof(name)) ||
      find_value("/usr/lib/os-release", "PRETTY_NAME", '=', name, sizeof(name))) {
    if (name[0] != 0) {
      return strdup(name);
    }
  }
  return strdup_non_empty(uts->sysname);
}

//-------------------------------------------------------------------------------------------------
// Processor.
//-------------------------------------------------------------------------------------------------

// Turn a raw processor name into a compact one, e.g. "Intel(R) Core(TM) i7-8559U CPU @ 2.70GHz"
// into "Intel Core i7-8559U" and "AMD Ryzen 9 3950X 16-Core Processor" into "AMD Ryzen 9 3950X".
static void clean_cpu_name(char* name) {
  static const char* const NOISE[] = {"(R)", "(r)", "(TM)", "(tm)"};
  for (size_t i = 0; i < sizeof(NOISE) / sizeof(NOISE[0]); ++i) {
    remove_all(name, NOISE[i]);
  }

  // Drop the clock frequency.
  char* at = strstr(name, " @ ");
  if (at != NULL) {
    *at = 0;
  }

  // Collapse consecutive whitespace.
  size_t len = 0;
  for (size_t i = 0; name[i] != 0; ++i) {
    const bool is_space = is_whitespace(name[i]);
    if (is_space && (len == 0 || name[len - 1] == ' ')) {
      continue;
    }
    if (is_space) {
      name[len++] = ' ';
    } else {
      name[len++] = name[i];
    }
  }
  name[len] = 0;
  trim(name);

  strip_suffix(name, " CPU");
  strip_suffix(name, " Processor");

  // Drop a trailing core count (e.g. "16-Core" or "Eight-Core").
  char* last_word = strrchr(name, ' ');
  if (last_word != NULL && strip_suffix(last_word, "-Core")) {
    *last_word = 0;
  }
}

static char* query_cpu_model(void) {
  // The key that holds the processor name depends on the architecture.
  static const char* const KEYS[] = {"model name", "Hardware", "cpu model", "uarch", "cpu"};
  char name[NAME_SIZE];
  for (size_t i = 0; i < sizeof(KEYS) / sizeof(KEYS[0]); ++i) {
    if (find_value("/proc/cpuinfo", KEYS[i], ':', name, sizeof(name))) {
      clean_cpu_name(name);
      if (name[0] != 0) {
        return strdup(name);
      }
    }
  }
  return NULL;
}

//-------------------------------------------------------------------------------------------------
// Memory.
//-------------------------------------------------------------------------------------------------

static uint64_t query_ram_bytes(void) {
  // The online memory blocks give the installed memory size. The total memory that is reported by
  // the kernel is smaller, since it excludes memory that is reserved by the firmware and kernel.
  static const char MEMORY_DIR[] = "/sys/devices/system/memory";
  char path[PATH_SIZE];
  uint64_t block_size = 0;
  snprintf(path, sizeof(path), "%s/block_size_bytes", MEMORY_DIR);
  if (read_u64(path, 16, &block_size)) {
    uint64_t num_blocks = 0;
    DIR* dir = opendir(MEMORY_DIR);
    if (dir != NULL) {
      const struct dirent* entry;
      while ((entry = readdir(dir)) != NULL) {
        uint64_t online = 0;
        if (!starts_with(entry->d_name, "memory") || !is_digit(entry->d_name[6])) {
          continue;
        }
        snprintf(path, sizeof(path), "%s/%s/online", MEMORY_DIR, entry->d_name);
        if (read_u64(path, 10, &online) && online != 0) {
          ++num_blocks;
        }
      }
      closedir(dir);
    }
    if (num_blocks > 0) {
      return num_blocks * block_size;
    }
  }

  char value[64];
  if (find_value("/proc/meminfo", "MemTotal", ':', value, sizeof(value))) {
    return strtoull(value, NULL, 10) * 1024U;
  }
  return 0;
}

//-------------------------------------------------------------------------------------------------
// Disks.
//-------------------------------------------------------------------------------------------------

static bool is_virtual_disk(const char* name) {
  for (size_t i = 0; i < sizeof(VIRTUAL_DISK_PREFIXES) / sizeof(VIRTUAL_DISK_PREFIXES[0]); ++i) {
    if (starts_with(name, VIRTUAL_DISK_PREFIXES[i])) {
      return true;
    }
  }
  return false;
}

static uint64_t query_disk_bytes(void) {
  // Sum the sizes of all fixed disks.
  uint64_t total = 0;
  DIR* dir = opendir("/sys/block");
  if (dir != NULL) {
    const struct dirent* entry;
    while ((entry = readdir(dir)) != NULL) {
      if (entry->d_name[0] == '.' || is_virtual_disk(entry->d_name)) {
        continue;
      }
      char path[PATH_SIZE];
      uint64_t removable = 0;
      uint64_t sectors = 0;
      snprintf(path, sizeof(path), "/sys/block/%s/removable", entry->d_name);
      if (read_u64(path, 10, &removable) && removable != 0) {
        continue;
      }
      snprintf(path, sizeof(path), "/sys/block/%s/size", entry->d_name);
      if (read_u64(path, 10, &sectors)) {
        // The size is always given in 512-byte sectors.
        total += sectors * 512U;
      }
    }
    closedir(dir);
  }
  if (total > 0) {
    return total;
  }

  // Fall back to the size of the root file system.
  struct statvfs fs;
  if (statvfs("/", &fs) == 0) {
    return (uint64_t)fs.f_blocks * (uint64_t)fs.f_frsize;
  }
  return 0;
}

//-------------------------------------------------------------------------------------------------
// Graphics card.
//-------------------------------------------------------------------------------------------------

// If a PCI name has a bracketed part, keep only that part (e.g. "Navi 33 [Radeon RX 7600]" becomes
// "Radeon RX 7600").
static void keep_bracketed(char* name) {
  char* open = strrchr(name, '[');
  if (open == NULL) {
    return;
  }
  char* close = strchr(open, ']');
  if (close == NULL || close == open + 1) {
    return;
  }
  *close = 0;
  memmove(name, open + 1, (size_t)(close - open));
}

// Look up the name of a PCI device in a PCI ID database file.
static bool pci_lookup_device(const char* path,
                              unsigned vendor,
                              unsigned device,
                              char* name,
                              size_t size) {
  FILE* file = fopen(path, "re");
  if (file == NULL) {
    return false;
  }

  // Vendors are "vvvv  name" lines, and are followed by their devices as "\tdddd  name" lines.
  bool found = false;
  bool in_vendor = false;
  char line[LINE_SIZE];
  while (fgets(line, sizeof(line), file) != NULL) {
    if (line[0] == '#' || line[0] == '\n') {
      continue;
    }
    const bool is_device = line[0] == '\t';
    if (in_vendor && !is_device) {
      break;
    }
    char* end = NULL;
    const unsigned long id = strtoul(is_device ? &line[1] : line, &end, 16);
    if (end != &line[is_device ? 5 : 4]) {
      continue;
    }
    if (!is_device) {
      in_vendor = id == vendor;
    } else if (in_vendor && id == device) {
      snprintf(name, size, "%s", end);
      trim(name);
      found = name[0] != 0;
      break;
    }
  }
  fclose(file);
  return found;
}

// Look up the product name of an AMD graphics card in the libdrm AMD GPU ID database, which (unlike
// the PCI ID database) tells cards that share a device ID apart by their revision.
static bool amdgpu_lookup_device(const char* path,
                                 unsigned device,
                                 unsigned revision,
                                 char* name,
                                 size_t size) {
  FILE* file = fopen(path, "re");
  if (file == NULL) {
    return false;
  }

  // Devices are "device_id,\trevision_id,\tproduct_name" lines (the IDs are hexadecimal).
  bool found = false;
  char line[LINE_SIZE];
  while (!found && fgets(line, sizeof(line), file) != NULL) {
    char* end = NULL;
    if (strtoul(line, &end, 16) != device || end == line || *end != ',') {
      continue;
    }
    const char* revision_str = end + 1;
    if (strtoul(revision_str, &end, 16) != revision || end == revision_str || *end != ',') {
      continue;
    }
    snprintf(name, size, "%s", end + 1);
    trim(name);
    found = name[0] != 0;
  }
  fclose(file);
  return found;
}

// Find the primary graphics card: the boot display if there is one, otherwise the first card.
static bool find_gpu_card(char* card, size_t size) {
  DIR* dir = opendir("/sys/class/drm");
  if (dir == NULL) {
    return false;
  }

  long best_index = -1;
  const struct dirent* entry;
  while ((entry = readdir(dir)) != NULL) {
    // Cards are named "card<N>" (connectors are named "card<N>-<connector>").
    if (!starts_with(entry->d_name, "card") || !is_digit(entry->d_name[4])) {
      continue;
    }
    char* end = NULL;
    const long index = strtol(&entry->d_name[4], &end, 10);
    if (*end != 0) {
      continue;
    }

    char path[PATH_SIZE];
    uint64_t boot_vga = 0;
    snprintf(path, sizeof(path), "/sys/class/drm/%s/device/boot_vga", entry->d_name);
    const bool is_boot = read_u64(path, 10, &boot_vga) && boot_vga != 0;
    if (is_boot || best_index < 0 || index < best_index) {
      best_index = index;
      snprintf(card, size, "%s", entry->d_name);
      if (is_boot) {
        break;
      }
    }
  }
  closedir(dir);
  return best_index >= 0;
}

static char* query_gpu(void) {
  static const char* const PCI_ID_FILES[] = {"/usr/share/hwdata/pci.ids",
                                             "/usr/share/misc/pci.ids"};
  char card[32];
  if (!find_gpu_card(card, sizeof(card))) {
    return NULL;
  }

  char path[PATH_SIZE];
  char driver[NAME_SIZE] = "";
  snprintf(path, sizeof(path), "/sys/class/drm/%s/device/uevent", card);
  (void)find_value(path, "DRIVER", '=', driver, sizeof(driver));

  // Graphics cards that are not PCI devices (e.g. in a SoC) are only known by their driver.
  uint64_t vendor = 0;
  uint64_t device = 0;
  snprintf(path, sizeof(path), "/sys/class/drm/%s/device/vendor", card);
  const bool has_vendor = read_u64(path, 16, &vendor);
  snprintf(path, sizeof(path), "/sys/class/drm/%s/device/device", card);
  if (!has_vendor || !read_u64(path, 16, &device)) {
    return strdup_non_empty(driver);
  }

  const char* vendor_name = NULL;
  for (size_t i = 0; i < sizeof(PCI_VENDORS) / sizeof(PCI_VENDORS[0]); ++i) {
    if (PCI_VENDORS[i].id == vendor) {
      vendor_name = PCI_VENDORS[i].name;
    }
  }

  // Prefer the names that the graphics drivers use, since they identify the exact product: the
  // NVIDIA kernel driver reports the model, and the AMD drivers use the libdrm AMD GPU ID database.
  char name[NAME_SIZE] = "";
  char slot[64];
  uint64_t revision = 0;
  snprintf(path, sizeof(path), "/sys/class/drm/%s/device/uevent", card);
  bool found = false;
  if (find_value(path, "PCI_SLOT_NAME", '=', slot, sizeof(slot))) {
    snprintf(path, sizeof(path), "/proc/driver/nvidia/gpus/%s/information", slot);
    found = find_value(path, "Model", ':', name, sizeof(name)) && name[0] != 0;
  }
  snprintf(path, sizeof(path), "/sys/class/drm/%s/device/revision", card);
  if (!found && vendor == AMD_VENDOR_ID && read_u64(path, 16, &revision)) {
    found = amdgpu_lookup_device(
        "/usr/share/libdrm/amdgpu.ids", (unsigned)device, (unsigned)revision, name, sizeof(name));
  }

  // Fall back to the PCI ID database, where a name can cover several products.
  for (size_t i = 0; !found && i < sizeof(PCI_ID_FILES) / sizeof(PCI_ID_FILES[0]); ++i) {
    if (pci_lookup_device(
            PCI_ID_FILES[i], (unsigned)vendor, (unsigned)device, name, sizeof(name))) {
      keep_bracketed(name);
      found = true;
    }
  }

  char result[(2 * NAME_SIZE) + 8];
  if (found) {
    if (vendor_name != NULL && !starts_with(name, vendor_name)) {
      snprintf(result, sizeof(result), "%s %s", vendor_name, name);
      return strdup(result);
    }
    return strdup(name);
  }

  // The device name is unknown.
  if (vendor_name != NULL && driver[0] != 0) {
    snprintf(result, sizeof(result), "%s (%s)", vendor_name, driver);
    return strdup(result);
  }
  return strdup_non_empty(vendor_name != NULL ? vendor_name : driver);
}

//-------------------------------------------------------------------------------------------------
// Public API.
//-------------------------------------------------------------------------------------------------

sys_info_t* sys_info_query(void) {
  sys_info_t* info = (sys_info_t*)calloc(1, sizeof(sys_info_t));
  if (info == NULL) {
    return NULL;
  }

  struct utsname uts;
  if (uname(&uts) != 0) {
    memset(&uts, 0, sizeof(uts));
  }

  char kernel[sizeof(uts.sysname) + sizeof(uts.release) + 1];
  snprintf(kernel, sizeof(kernel), "%s %s", uts.sysname, uts.release);
  trim(kernel);

  info->hostname = strdup_non_empty(uts.nodename);
  info->os_name = query_os_name(&uts);
  info->kernel = strdup_non_empty(kernel);
  info->arch = strdup_non_empty(uts.machine);
  info->cpu_model = query_cpu_model();
  const long cpu_count = sysconf(_SC_NPROCESSORS_ONLN);
  info->cpu_count = cpu_count > 0 ? (int)cpu_count : 0;
  info->ram_bytes = query_ram_bytes();
  info->disk_bytes = query_disk_bytes();
  info->gpu = query_gpu();

  LOG_DBG("os=%s cpu=%s gpu=%s", info->os_name, info->cpu_model, info->gpu);

  return info;
}

void sys_info_destroy(sys_info_t* info) {
  if (info == NULL) {
    return;
  }
  free(info->hostname);
  free(info->os_name);
  free(info->kernel);
  free(info->arch);
  free(info->cpu_model);
  free(info->gpu);
  free(info);
}
