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

#include <ui/control.h>

#include <string.h>

#include <base/string_utils.h>

static const char* const TARGET_NAMES[] = {"volume", "mic", "brightness"};

#define NUM_TARGETS ((int)(sizeof(TARGET_NAMES) / sizeof(TARGET_NAMES[0])))

// Parse a percentage of 1 to 3 digits without leading zeros (0 to 100). Returns -1 if the string is
// not such a number.
static int parse_percent(const char* str) {
  const size_t len = strlen(str);
  if (len == 0 || len > 3 || (len > 1 && str[0] == '0')) {
    return -1;
  }
  int value = 0;
  for (size_t k = 0; k < len; ++k) {
    if (!is_digit(str[k])) {
      return -1;
    }
    value = (value * 10) + (str[k] - '0');
  }
  return value <= 100 ? value : -1;
}

bool control_parse_target(const char* name, control_target_t* target) {
  for (int k = 0; name != NULL && k < NUM_TARGETS; ++k) {
    if (strcmp(name, TARGET_NAMES[k]) == 0) {
      *target = (control_target_t)k;
      return true;
    }
  }
  return false;
}

bool control_parse_arg(control_target_t target, const char* arg, control_t* control) {
  if (arg == NULL || (int)target < 0 || (int)target >= NUM_TARGETS) {
    return false;
  }

  control_t result = {.target = target};
  if (strcmp(arg, "up") == 0) {
    result.op = CONTROL_OP_UP;
  } else if (strcmp(arg, "down") == 0) {
    result.op = CONTROL_OP_DOWN;
  } else if (strcmp(arg, "toggle-mute") == 0) {
    if (target == CONTROL_TARGET_BRIGHTNESS) {
      return false;
    }
    result.op = CONTROL_OP_TOGGLE_MUTE;
  } else if (arg[0] == '+' || arg[0] == '-') {
    const int value = parse_percent(&arg[1]);
    if (value < 1) {
      return false;
    }
    result.op = CONTROL_OP_ADJUST;
    result.value = arg[0] == '-' ? -value : value;
  } else {
    const int value = parse_percent(arg);
    if (value < 0) {
      return false;
    }
    result.op = CONTROL_OP_SET;
    result.value = value;
  }

  *control = result;
  return true;
}

bool control_parse(const char* str, control_t* control) {
  const char* colon = str != NULL ? strchr(str, ':') : NULL;
  if (colon == NULL) {
    return false;
  }
  char name[16];
  const size_t name_len = (size_t)(colon - str);
  if (name_len >= sizeof(name)) {
    return false;
  }
  memcpy(name, str, name_len);
  name[name_len] = '\0';

  control_target_t target = CONTROL_TARGET_VOLUME;
  return control_parse_target(name, &target) && control_parse_arg(target, colon + 1, control);
}

const char* control_target_name(control_target_t target) {
  return ((int)target >= 0 && (int)target < NUM_TARGETS) ? TARGET_NAMES[target] : "";
}
