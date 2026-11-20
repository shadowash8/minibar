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
#include <dlfcn.h>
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

// Read the first line of a file, without surrounding whitespace.
static bool read_line(const char* path, char* buf, size_t size) {
  FILE* file = fopen(path, "re");
  if (file == NULL) {
    return false;
  }
  const bool ok = fgets(buf, (int)size, file) != NULL;
  fclose(file);
  if (ok) {
    str_trim(buf);
  }
  return ok;
}

static bool read_u64_str(const char* path, int base, uint64_t* value) {
  char buf[64];
  if (!read_line(path, buf, sizeof(buf))) {
    return false;
  }
  if (base == 10) {
    int64_t v = 0;
    const bool ok = string_to_int64(buf, &v, NULL) && v >= 0;
    *value = ok ? (uint64_t)v : 0;
    return ok;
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
    if (!is_line_start || !str_starts_with(line, key)) {
      continue;
    }
    const char* pos = &line[key_len];
    while (*pos == ' ' || *pos == '\t') {
      ++pos;
    }
    if (*pos != sep) {
      continue;
    }
    (void)str_copy(buf, pos + 1, size);
    str_trim(buf);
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
// Device tree (DT) vendor,model string conversion.
//-------------------------------------------------------------------------------------------------

// Display names of device tree vendor prefixes that are not formatted correctly by the default
// rule (see format_dt_vendor()).
static const struct {
  const char* prefix;
  const char* name;
} DT_VENDORS[] = {
    {"andestech", "Andes"},
    {"apple", "Apple"},
    {"brcm", "Broadcom"},
    {"csky", "C-SKY"},
    {"mips", "MIPS"},
    {"mti", "MIPS"},
    {"nvidia", "NVIDIA"},
    {"qcom", "Qualcomm"},
    {"sifive", "SiFive"},
    {"spacemit", "SpacemiT"},
    {"thead", "T-Head"},
};

// Format a device tree vendor prefix (in place). Short prefixes are taken to be acronyms (e.g.
// "arm" -> "ARM"), and longer ones to be names (e.g. "intel" -> "Intel").
static void format_dt_vendor(char* vendor, size_t size) {
  for (size_t i = 0; i < sizeof(DT_VENDORS) / sizeof(DT_VENDORS[0]); ++i) {
    if (strcmp(vendor, DT_VENDORS[i].prefix) == 0) {
      (void)str_copy(vendor, DT_VENDORS[i].name, size);
      return;
    }
  }
  if (strlen(vendor) <= 3) {
    str_to_upper(vendor);
  } else {
    vendor[0] = to_upper(vendor[0]);
  }
}

// Format a word of a device tree model name (in place), given its length and the formatted vendor.
// Returns true if the word starts with the vendor name (e.g. "arm926ej" for "ARM").
static bool format_dt_model_word(char* word, size_t len, const char* vendor) {
  bool has_upper = false;
  for (size_t i = 0; i < len; ++i) {
    has_upper = has_upper || (word[i] >= 'A' && word[i] <= 'Z');
  }
  size_t letters = 0;
  while (letters < len && is_alpha(word[letters])) {
    ++letters;
  }
  const bool is_part_number = letters < len && is_digit(word[letters]);
  const bool repeats_vendor =
      is_part_number && letters == strlen(vendor) && str_starts_with_ignore_case(word, vendor);

  // By default only the first letter is upper cased. Words that already have upper case letters
  // (e.g. "mips24KEc") are kept, except for the vendor name.
  size_t upper_len = len > 0 ? 1 : 0;
  if (repeats_vendor) {
    // E.g. "arm926ej" -> "ARM926EJ" and "mips24KEc" -> "MIPS24KEc".
    upper_len = has_upper ? letters : len;
  } else if (!has_upper && ((is_part_number && letters <= 3) || (letters == len && len <= 2))) {
    // Short part numbers (e.g. "a78ae" -> "A78AE" and "sa1100" -> "SA1100") and abbreviations (e.g.
    // "mc" -> "MC").
    upper_len = len;
  }
  for (size_t i = 0; i < upper_len; ++i) {
    word[i] = to_upper(word[i]);
  }
  return repeats_vendor;
}

// Turn a device tree "vendor,model" compatible string into a CPU/GPU name, e.g. "arm,cortex-a78ae"
// into "ARM Cortex-A78AE", "qcom,kryo485" into "Qualcomm Kryo485" and "arm,arm926ej-s" into
// "ARM926EJ-S". Returns false for generic strings without a vendor (e.g. "riscv").
static bool format_dt_vendor_model(const char* compatible, char* name, size_t size) {
  const char* comma = strchr(compatible, ',');
  if (comma == NULL) {
    return false;
  }

  // The vendor and the model are sized so that "<vendor> <model>" always fits in NAME_SIZE.
  char vendor[32];
  (void)str_copy(vendor, compatible, sizeof(vendor));
  vendor[strcspn(vendor, ",")] = 0;
  format_dt_vendor(vendor, sizeof(vendor));

  char model[NAME_SIZE - sizeof(vendor)];
  (void)str_copy(model, comma + 1, sizeof(model));
  str_replace_char(model, '_', ' ');
  bool repeats_vendor = false;
  for (char* word = model; *word != 0;) {
    const size_t len = strcspn(word, " -");
    const bool word_repeats_vendor = format_dt_model_word(word, len, vendor);
    repeats_vendor = repeats_vendor || (word == model && word_repeats_vendor);
    word += len;
    if (*word != 0) {
      ++word;
    }
  }

  // Don't repeat the vendor name if the model starts with it.
  if (repeats_vendor) {
    (void)str_copy(name, model, size);
  } else {
    snprintf(name, size, "%s %s", vendor, model);
  }
  return true;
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
    str_remove_all(name, NOISE[i]);
  }

  // Drop the clock frequency.
  char* at = strstr(name, " @ ");
  if (at != NULL) {
    *at = 0;
  }

  str_collapse_whitespace(name);

  str_strip_suffix(name, " CPU");
  str_strip_suffix(name, " Processor");

  // Drop a trailing core count (e.g. "16-Core" or "Eight-Core").
  char* last_word = strrchr(name, ' ');
  if (last_word != NULL && str_strip_suffix(last_word, "-Core")) {
    *last_word = 0;
  }
}

static char* query_cpu_model_from_dt(void) {
  // On device-tree systems the CPU core is identified by a "vendor,model" compatible string such as
  // "arm,cortex-a76". This avoids embedding a MIDR-to-name table in the binary.
  static const char* const PATHS[] = {
      "/sys/devices/system/cpu/cpu0/of_node/compatible",
      "/sys/firmware/devicetree/base/cpus/cpu@0/compatible",
  };
  char compatible[NAME_SIZE];
  char name[NAME_SIZE];
  for (size_t i = 0; i < sizeof(PATHS) / sizeof(PATHS[0]); ++i) {
    // The property is a list of NUL-terminated strings, so this reads the first (most specific).
    if (!read_line(PATHS[i], compatible, sizeof(compatible)) ||
        !format_dt_vendor_model(compatible, name, sizeof(name))) {
      continue;
    }
    clean_cpu_name(name);
    if (name[0] != 0) {
      return strdup(name);
    }
  }
  return NULL;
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
  return query_cpu_model_from_dt();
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
  if (read_u64_str(path, 16, &block_size)) {
    uint64_t num_blocks = 0;
    DIR* dir = opendir(MEMORY_DIR);
    if (dir != NULL) {
      const struct dirent* entry;
      while ((entry = readdir(dir)) != NULL) {
        uint64_t online = 0;
        if (!str_starts_with(entry->d_name, "memory") || !is_digit(entry->d_name[6])) {
          continue;
        }
        snprintf(path, sizeof(path), "%s/%s/online", MEMORY_DIR, entry->d_name);
        if (read_u64_str(path, 10, &online) && online != 0) {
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
    int64_t kib = 0;
    if (string_to_int64(value, &kib, NULL) && kib > 0) {
      return (uint64_t)kib * 1024U;
    }
  }
  return 0;
}

static uint64_t query_ram_used_bytes(void) {
  FILE* file = fopen("/proc/meminfo", "re");
  if (file == NULL) {
    return 0;
  }

  enum {
    RAM_TOTAL,
    RAM_AVAILABLE,
    RAM_FREE,
    RAM_BUFFERS,
    RAM_CACHED,
    RAM_RECLAIMABLE,
    RAM_NUM_VALUES,
  };
  static const char* const KEYS[RAM_NUM_VALUES] = {
      [RAM_TOTAL] = "MemTotal:",
      [RAM_AVAILABLE] = "MemAvailable:",
      [RAM_FREE] = "MemFree:",
      [RAM_BUFFERS] = "Buffers:",
      [RAM_CACHED] = "Cached:",
      [RAM_RECLAIMABLE] = "SReclaimable:",
  };
  uint64_t values[RAM_NUM_VALUES] = {0};

  char line[LINE_SIZE];
  while (fgets(line, sizeof(line), file) != NULL) {
    for (size_t i = 0; i < RAM_NUM_VALUES; ++i) {
      if (!str_starts_with(line, KEYS[i])) {
        continue;
      }
      int64_t kib = 0;
      if (string_to_int64(line + strlen(KEYS[i]), &kib, NULL) && kib > 0) {
        values[i] = (uint64_t)kib;
      }
      break;
    }
  }
  fclose(file);

  if (values[RAM_TOTAL] == 0) {
    return 0;
  }

  // We use RAM_AVAILABLE when available (the kernel’s estimate of how much RAM could be used to
  // start new applications without swapping), otherwise fall back to a more custom approximation
  // (similar to what the Linux tool "free" does).
  const uint64_t available =
      (values[RAM_AVAILABLE] > 0U)
          ? values[RAM_AVAILABLE]
          : (values[RAM_FREE] + values[RAM_BUFFERS] + values[RAM_CACHED] + values[RAM_RECLAIMABLE]);
  const uint64_t used_kib = values[RAM_TOTAL] > available ? values[RAM_TOTAL] - available : 0;

  return used_kib * 1024U;
}

//-------------------------------------------------------------------------------------------------
// Disks.
//-------------------------------------------------------------------------------------------------

static bool is_virtual_disk(const char* name) {
  for (size_t i = 0; i < sizeof(VIRTUAL_DISK_PREFIXES) / sizeof(VIRTUAL_DISK_PREFIXES[0]); ++i) {
    if (str_starts_with(name, VIRTUAL_DISK_PREFIXES[i])) {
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
      if (read_u64_str(path, 10, &removable) && removable != 0) {
        continue;
      }
      snprintf(path, sizeof(path), "/sys/block/%s/size", entry->d_name);
      if (read_u64_str(path, 10, &sectors)) {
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
      (void)str_copy(name, end, size);
      str_trim(name);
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
    (void)str_copy(name, end + 1, size);
    str_trim(name);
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

  int64_t best_index = -1;
  const struct dirent* entry;
  while ((entry = readdir(dir)) != NULL) {
    // Cards are named "card<N>" (connectors are named "card<N>-<connector>").
    if (!str_starts_with(entry->d_name, "card") || !is_digit(entry->d_name[4])) {
      continue;
    }
    char* end = NULL;
    int64_t index = 0;
    if (!string_to_int64(&entry->d_name[4], &index, &end) || *end != 0) {
      continue;
    }

    char path[PATH_SIZE];
    uint64_t boot_vga = 0;
    snprintf(path, sizeof(path), "/sys/class/drm/%s/device/boot_vga", entry->d_name);
    const bool is_boot = read_u64_str(path, 10, &boot_vga) && boot_vga != 0;
    if (is_boot || best_index < 0 || index < best_index) {
      best_index = index;
      (void)str_copy(card, entry->d_name, size);
      if (is_boot) {
        break;
      }
    }
  }
  closedir(dir);
  return best_index >= 0;
}

// Look up the name of a graphics card from the device tree of its device node, e.g. "brcm,2712-v3d"
// for a Broadcom V3D GPU (Raspberry Pi). Returns false if the card has no device tree information.
static bool gpu_lookup_from_dt(const char* card, char* name, size_t size) {
  char path[PATH_SIZE];
  snprintf(path, sizeof(path), "/sys/class/drm/%s/device/of_node/compatible", card);
  char compatible[NAME_SIZE];
  if (!read_line(path, compatible, sizeof(compatible))) {
    return false;
  }
  return format_dt_vendor_model(compatible, name, size);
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

  // Graphics cards that are not PCI devices (e.g. in a SoC) are only known by their driver, but
  // the device tree usually identifies the vendor and the model as well (e.g. "brcm,2712-v3d" for a
  // Broadcom V3D GPU).
  uint64_t vendor = 0;
  uint64_t device = 0;
  snprintf(path, sizeof(path), "/sys/class/drm/%s/device/vendor", card);
  const bool has_vendor = read_u64_str(path, 16, &vendor);
  snprintf(path, sizeof(path), "/sys/class/drm/%s/device/device", card);
  if (!has_vendor || !read_u64_str(path, 16, &device)) {
    // The device tree gives the vendor and the model of the GPU, e.g. "brcm,2712-v3d" for a
    // Broadcom V3D.
    char dt_name[NAME_SIZE] = "";
    if (gpu_lookup_from_dt(card, dt_name, sizeof(dt_name))) {
      return strdup(dt_name);
    }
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
  if (!found && vendor == AMD_VENDOR_ID && read_u64_str(path, 16, &revision)) {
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
    if (vendor_name != NULL && !str_starts_with(name, vendor_name)) {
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

static uint64_t drm_vram_size(void) {
  DIR* drm = opendir("/sys/class/drm");
  if (!drm) {
    return 0;
  }

  uint64_t largest = 0;
  struct dirent* entry;
  while ((entry = readdir(drm)) != NULL) {
    // Match cardN entries, not connector entries such as card0-HDMI-A-1.
    if (strncmp(entry->d_name, "card", 4) != 0) {
      continue;
    }

    char* end = NULL;
    int64_t index = 0;
    if (!string_to_int64(entry->d_name + 4, &index, &end) || *end != '\0') {
      continue;
    }

    char path[512];
    uint64_t bytes = 0;

    // AMDGPU and Intel discrete GPUs using the i915 driver.
    if (snprintf(path, sizeof path, "/sys/class/drm/%s/device/mem_info_vram_total", entry->d_name) <
            (int)sizeof path &&
        read_u64_str(path, 10, &bytes) && bytes > largest) {
      largest = bytes;
    }

    // Intel Xe: probe tile 0's first VRAM region, where exposed.
    if (snprintf(
            path, sizeof path, "/sys/class/drm/%s/device/tile0/vram0/total_bytes", entry->d_name) <
            (int)sizeof path &&
        read_u64_str(path, 10, &bytes) && bytes > largest) {
      largest = bytes;
    }
  }

  closedir(drm);
  return largest;
}

// We hardcode the parts of the NVIDIA NVML API that we use, and use dlopen() to open the library
// rather than requiring it as a compile time dependency.
typedef void* nvmlDevice_t;
typedef int nvmlReturn_t;

typedef struct {
  unsigned long long total;
  unsigned long long free;
  unsigned long long used;
} nvmlMemory_t;

typedef nvmlReturn_t (*nvmlInit_v2_fn)(void);
typedef nvmlReturn_t (*nvmlShutdown_fn)(void);
typedef nvmlReturn_t (*nvmlDeviceGetCount_v2_fn)(unsigned int*);
typedef nvmlReturn_t (*nvmlDeviceGetHandleByIndex_v2_fn)(unsigned int, nvmlDevice_t*);
typedef nvmlReturn_t (*nvmlDeviceGetMemoryInfo_fn)(nvmlDevice_t, nvmlMemory_t*);

static void load_symbol(void* lib, const char* name, void* function_pointer, size_t pointer_size) {
  void* symbol = dlsym(lib, name);
  if (symbol && pointer_size == sizeof symbol) {
    memcpy(function_pointer, (const void*)&symbol, pointer_size);
  }
}

static uint64_t nvidia_vram_size(void) {
  void* lib = dlopen("libnvidia-ml.so.1", RTLD_NOW | RTLD_LOCAL);
  if (lib == NULL) {
    return 0;
  }

  static const nvmlReturn_t NVML_SUCCESS = 0;

  nvmlInit_v2_fn nvmlInit_v2 = NULL;
  nvmlShutdown_fn nvmlShutdown = NULL;
  nvmlDeviceGetCount_v2_fn nvmlDeviceGetCount_v2 = NULL;
  nvmlDeviceGetHandleByIndex_v2_fn nvmlDeviceGetHandleByIndex_v2 = NULL;
  nvmlDeviceGetMemoryInfo_fn nvmlDeviceGetMemoryInfo = NULL;

  // Load symbols.
  load_symbol(lib, "nvmlInit_v2", (void*)&nvmlInit_v2, sizeof nvmlInit_v2);
  load_symbol(lib, "nvmlShutdown", (void*)&nvmlShutdown, sizeof nvmlShutdown);
  load_symbol(
      lib, "nvmlDeviceGetCount_v2", (void*)&nvmlDeviceGetCount_v2, sizeof nvmlDeviceGetCount_v2);
  load_symbol(lib,
              "nvmlDeviceGetHandleByIndex_v2",
              (void*)&nvmlDeviceGetHandleByIndex_v2,
              sizeof nvmlDeviceGetHandleByIndex_v2);
  load_symbol(lib,
              "nvmlDeviceGetMemoryInfo",
              (void*)&nvmlDeviceGetMemoryInfo,
              sizeof nvmlDeviceGetMemoryInfo);
  if (nvmlInit_v2 == NULL || nvmlShutdown == NULL || nvmlDeviceGetCount_v2 == NULL ||
      nvmlDeviceGetHandleByIndex_v2 == NULL || nvmlDeviceGetMemoryInfo == NULL) {
    dlclose(lib);
    return 0U;
  }

  uint64_t largest = 0;

  // Query memory stats using the NVML API.
  if (nvmlInit_v2() == NVML_SUCCESS) {
    unsigned int count = 0;

    if (nvmlDeviceGetCount_v2(&count) == NVML_SUCCESS) {
      for (unsigned int i = 0; i < count; ++i) {
        nvmlDevice_t device;
        nvmlMemory_t memory;

        if (nvmlDeviceGetHandleByIndex_v2(i, &device) == NVML_SUCCESS &&
            nvmlDeviceGetMemoryInfo(device, &memory) == NVML_SUCCESS && memory.total > largest) {
          largest = (uint64_t)memory.total;
        }
      }
    }

    nvmlShutdown();
  }

  dlclose(lib);
  return largest;
}

static uint64_t video_memory_size(void) {
  const uint64_t drm_bytes = drm_vram_size();
  const uint64_t nvidia_bytes = nvidia_vram_size();
  return drm_bytes > nvidia_bytes ? drm_bytes : nvidia_bytes;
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
  str_trim(kernel);

  info->hostname = strdup_non_empty(uts.nodename);
  info->os_name = query_os_name(&uts);
  info->kernel = strdup_non_empty(kernel);
  info->arch = strdup_non_empty(uts.machine);
  info->cpu_model = query_cpu_model();
  const long cpu_count = sysconf(_SC_NPROCESSORS_ONLN);
  info->cpu_count = cpu_count > 0 ? (int)cpu_count : 0;
  info->ram_bytes = query_ram_bytes();
  info->ram_used_bytes = query_ram_used_bytes();
  info->disk_bytes = query_disk_bytes();
  info->gpu = query_gpu();
  info->gpu_vram_bytes = video_memory_size();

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
