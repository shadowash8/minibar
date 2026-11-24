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

#include <minitest.h>
#include <stdbool.h>
#include <stddef.h>

#include "uevent.h"

// A message as the kernel sends it: NUL-separated fields (sizeof includes the last terminator).
#define MSG_BACKLIGHT                     \
  "change@/devices/pci0000:00/backlight/" \
  "intel_backlight\0ACTION=change\0SUBSYSTEM=backlight\0SEQNUM=1"

TEST_MAIN("uevent") {
  TEST_CASE("the subsystem of a message is recognized") {
    const char msg[] = MSG_BACKLIGHT;
    CHECK(uevent_is_subsystem(msg, sizeof(msg), "backlight"));
  }

  TEST_CASE("another subsystem does not match") {
    const char msg[] = MSG_BACKLIGHT;
    CHECK(!uevent_is_subsystem(msg, sizeof(msg), "power_supply"));
  }

  TEST_CASE("a subsystem must match completely") {
    const char msg[] = MSG_BACKLIGHT;
    CHECK(!uevent_is_subsystem(msg, sizeof(msg), "back"));
    CHECK(!uevent_is_subsystem(msg, sizeof(msg), "backlight2"));
  }

  TEST_CASE("the subsystem is not looked for in the device path") {
    const char msg[] = "add@/devices/SUBSYSTEM=backlight/x\0ACTION=add\0SUBSYSTEM=usb";
    CHECK(!uevent_is_subsystem(msg, sizeof(msg), "backlight"));
    CHECK(uevent_is_subsystem(msg, sizeof(msg), "usb"));
  }

  TEST_CASE("a last field without a terminator is handled") {
    const char msg[] = "change@/x\0SUBSYSTEM=backlight";
    CHECK(uevent_is_subsystem(msg, sizeof(msg) - 1, "backlight"));

    // A truncated field is not read past the end of the message.
    CHECK(!uevent_is_subsystem(msg, sizeof(msg) - 2, "backlight"));
  }

  TEST_CASE("an empty message does not match") {
    CHECK(!uevent_is_subsystem("", 0, "backlight"));
  }
}
