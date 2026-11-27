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

#include <minitest.h>

//-------------------------------------------------------------------------------------------------
// Helpers.
//-------------------------------------------------------------------------------------------------

// Parse a command and check the result (op and value), or that it is rejected (op < 0).
static bool parses_to(const char* str, int op, int value) {
  control_t control = {.op = CONTROL_OP_UP, .value = 12345};
  const bool ok = control_parse(str, &control);
  if (op < 0) {
    return !ok && control.value == 12345;
  }
  return ok && (int)control.op == op && control.value == value;
}

//-------------------------------------------------------------------------------------------------
// Unit tests.
//-------------------------------------------------------------------------------------------------

static void test_targets(void) {
  TEST_CASE("Targets") {
    control_target_t target = CONTROL_TARGET_BRIGHTNESS;
    CHECK(control_parse_target("volume", &target) && target == CONTROL_TARGET_VOLUME);
    CHECK(control_parse_target("mic", &target) && target == CONTROL_TARGET_MIC);
    CHECK(control_parse_target("brightness", &target) && target == CONTROL_TARGET_BRIGHTNESS);
    CHECK(!control_parse_target("Volume", &target));
    CHECK(!control_parse_target("", &target));
    CHECK(!control_parse_target(NULL, &target));
    CHECK_EQ_STR(control_target_name(CONTROL_TARGET_MIC), "mic");

    control_t control;
    CHECK(control_parse("mic:up", &control) && control.target == CONTROL_TARGET_MIC);
    CHECK(control_parse("brightness:5", &control) && control.target == CONTROL_TARGET_BRIGHTNESS);
    CHECK(!control_parse("speaker:up", &control));
    CHECK(!control_parse("volume", &control));
    CHECK(!control_parse(":up", &control));
    CHECK(!control_parse("averyveryverylongtargetname:up", &control));
    CHECK(!control_parse(NULL, &control));
  }
}

static void test_operations(void) {
  TEST_CASE("Operations") {
    CHECK(parses_to("volume:up", CONTROL_OP_UP, 0));
    CHECK(parses_to("volume:down", CONTROL_OP_DOWN, 0));
    CHECK(parses_to("volume:toggle-mute", CONTROL_OP_TOGGLE_MUTE, 0));
    CHECK(parses_to("mic:toggle-mute", CONTROL_OP_TOGGLE_MUTE, 0));
    CHECK(parses_to("volume:+5", CONTROL_OP_ADJUST, 5));
    CHECK(parses_to("volume:-10", CONTROL_OP_ADJUST, -10));
    CHECK(parses_to("volume:+100", CONTROL_OP_ADJUST, 100));
    CHECK(parses_to("volume:0", CONTROL_OP_SET, 0));
    CHECK(parses_to("volume:50", CONTROL_OP_SET, 50));
    CHECK(parses_to("brightness:100", CONTROL_OP_SET, 100));

    // Brightness can not be muted.
    CHECK(parses_to("brightness:toggle-mute", -1, 0));
  }
}

static void test_invalid(void) {
  TEST_CASE("Invalid arguments are rejected") {
    CHECK(parses_to("volume:", -1, 0));
    CHECK(parses_to("volume:+", -1, 0));
    CHECK(parses_to("volume:-", -1, 0));
    CHECK(parses_to("volume:+0", -1, 0));
    CHECK(parses_to("volume:+101", -1, 0));
    CHECK(parses_to("volume:101", -1, 0));
    CHECK(parses_to("volume:1000", -1, 0));
    CHECK(parses_to("volume:99999999999", -1, 0));
    CHECK(parses_to("volume:+5x", -1, 0));
    CHECK(parses_to("volume:5%", -1, 0));
    CHECK(parses_to("volume: 5", -1, 0));
    CHECK(parses_to("volume:5 ", -1, 0));
    CHECK(parses_to("volume:05", -1, 0));
    CHECK(parses_to("volume:+-5", -1, 0));
    CHECK(parses_to("volume:--5", -1, 0));
    CHECK(parses_to("volume:UP", -1, 0));
    CHECK(parses_to("volume:up:down", -1, 0));
    CHECK(parses_to("volume:toggle", -1, 0));
  }
}

TEST_MAIN("control") {
  test_targets();
  test_operations();
  test_invalid();
}
