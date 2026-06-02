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

#ifndef MINIBAR_CONFIG_H_
#define MINIBAR_CONFIG_H_

#include <stdint.h>

/// @brief Application configuration.
typedef struct {
  const char* font;         ///< Font name or path ("theme.font").
  int height;               ///< Bar height in pixels ("theme.height").
  uint32_t color_bg1;       ///< Background gradient top color, RGBA8888 ("theme.color_bg1").
  uint32_t color_bg2;       ///< Background gradient bottom color, RGBA8888 ("theme.color_bg2").
  uint32_t color_fg;        ///< Foreground text color, RGBA8888 ("theme.color_fg").
  const char* date_fmt;     ///< strftime format string for the clock ("clock.date_fmt").
  uint32_t color_charging;  ///< Battery charging color, RGBA8888 ("battery.color_charging").
  uint32_t color_low;       ///< Battery low color, RGBA8888 ("battery.color_low").
} config_t;

/// @brief Load configuration from a file.
/// @param config_filename Path to the INI configuration file.
/// @returns A pointer to the loaded configuration, or NULL on failure.
config_t* config_load(const char* config_filename);

/// @brief Destroy a configuration object and frees all associated resources.
/// @param self The configuration to destroy.
void config_destroy(config_t* self);

#endif  // MINIBAR_CONFIG_H_
