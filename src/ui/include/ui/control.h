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

#ifndef MINIBAR_UI_CONTROL_H_
#define MINIBAR_UI_CONTROL_H_

#include <stdbool.h>
#include <stddef.h>

/// @brief The thing that a control command changes.
typedef enum {
  CONTROL_TARGET_VOLUME = 0,  ///< The volume of the default audio output ("volume").
  CONTROL_TARGET_MIC,         ///< The volume of the default audio input ("mic").
  CONTROL_TARGET_BRIGHTNESS,  ///< The screen brightness ("brightness").
} control_target_t;

/// @brief The operation of a control command.
typedef enum {
  CONTROL_OP_UP = 0,      ///< Increase by the configured step ("up").
  CONTROL_OP_DOWN,        ///< Decrease by the configured step ("down").
  CONTROL_OP_ADJUST,      ///< Change by a number of percent ("+N" or "-N").
  CONTROL_OP_SET,         ///< Set to a number of percent ("N").
  CONTROL_OP_TOGGLE_MUTE  ///< Toggle the mute state ("toggle-mute", audio targets only).
} control_op_t;

/// @brief A control command, e.g. from a media key ("volume:+5").
typedef struct {
  control_target_t target;  ///< What to change.
  control_op_t op;          ///< How to change it.
  int value;                ///< Percent: -100 to 100 for CONTROL_OP_ADJUST (never 0), 0 to 100
                            ///< for CONTROL_OP_SET, otherwise 0.
} control_t;

/// @brief Parse the name of a control target ("volume", "mic" or "brightness").
/// @param name The name.
/// @param[out] target The target.
/// @returns true if the name is valid.
bool control_parse_target(const char* name, control_target_t* target);

/// @brief Parse the argument of a control command for a target.
///
/// The accepted arguments are "up", "down", "+N" and "-N" (N = 1 to 100), "N" (N = 0 to 100) and
/// "toggle-mute" (only for the audio targets). Nothing else is accepted (no whitespace, no
/// trailing characters, no leading zeros).
/// @param target The target.
/// @param arg The argument.
/// @param[out] control The command (only set if the argument is valid).
/// @returns true if the argument is valid.
bool control_parse_arg(control_target_t target, const char* arg, control_t* control);

/// @brief Parse a control command in its wire format, "<target>:<argument>" (e.g. "volume:+5").
/// @param str The command.
/// @param[out] control The command (only set if the command is valid).
/// @returns true if the command is valid.
bool control_parse(const char* str, control_t* control);

/// @brief Get the name of a control target.
/// @param target The target.
/// @returns The name (e.g. "volume").
const char* control_target_name(control_target_t target);

#endif  // MINIBAR_UI_CONTROL_H_
