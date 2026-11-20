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

#ifndef MINIBAR_SYS_INFO_H_
#define MINIBAR_SYS_INFO_H_

#include <stdint.h>

/// @brief Information about the computer and the operating system.
///
/// Any string may be NULL, and any number may be zero, if the information is not available.
typedef struct {
  char* hostname;           ///< The computer (host) name.
  char* os_name;            ///< The OS/distribution name and version (e.g. "Ubuntu 26.04 LTS").
  char* kernel;             ///< The kernel name and version (e.g. "Linux 6.8.0-31-generic").
  char* arch;               ///< The machine architecture (e.g. "x86_64").
  char* cpu_model;          ///< The processor model (e.g. "AMD Ryzen 9 3950X").
  int cpu_count;            ///< The number of online logical processors.
  uint64_t ram_bytes;       ///< The amount of installed memory (bytes).
  uint64_t ram_used_bytes;  ///< The amount of memory currently in use (bytes).
  uint64_t disk_bytes;      ///< The total capacity of all fixed disks (bytes).
  char* gpu;                ///< The graphics card (e.g. "AMD Radeon RX 7600").
  uint64_t gpu_vram_bytes;  ///< Amount of installed VRAM (zero if not detected).
} sys_info_t;

/// @brief Query information about the system.
///
/// The information is collected from procfs, sysfs and a few small system files. No external
/// programs are started.
/// @returns the system information (free it with sys_info_destroy()), or NULL on failure.
sys_info_t* sys_info_query(void);

/// @brief Free system information.
/// @param info The system information to free (may be NULL).
void sys_info_destroy(sys_info_t* info);

#endif  // MINIBAR_SYS_INFO_H_
