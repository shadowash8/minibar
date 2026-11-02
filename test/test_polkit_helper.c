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

#include <polkit/polkit_helper.h>

#include <minitest.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

static void send_str(int fd, const char* str) {
  ssize_t count = write(fd, str, strlen(str));
  (void)count;
}

TEST_MAIN("polkit helper") {
  TEST_CASE("Parse prompt lines") {
    // GIVEN
    char line[] = "PAM_PROMPT_ECHO_OFF Password: ";
    polkit_helper_event_t event;

    // WHEN
    polkit_helper_parse_line(line, &event);

    // THEN
    CHECK_EQ_INT(event.kind, POLKIT_HELPER_EVENT_PROMPT_ECHO_OFF);
    CHECK_EQ_STR(event.text, "Password: ");
  }

  TEST_CASE("Parse and unescape messages") {
    // GIVEN
    char line[] = "PAM_ERROR_MSG a\\tb\\\\c\\\"d\\nx\\303\\245";
    polkit_helper_event_t event;

    // WHEN
    polkit_helper_parse_line(line, &event);

    // THEN
    CHECK_EQ_INT(event.kind, POLKIT_HELPER_EVENT_ERROR_MSG);
    CHECK_EQ_STR(event.text, "a\tb\\c\"d\nx\xc3\xa5");
  }

  TEST_CASE("Parse final and unknown lines") {
    // GIVEN
    char success[] = "SUCCESS";
    char failure[] = "FAILURE";
    char unknown[] = "GARBAGE";
    polkit_helper_event_t event;

    // WHEN / THEN
    polkit_helper_parse_line(success, &event);
    CHECK_EQ_INT(event.kind, POLKIT_HELPER_EVENT_SUCCESS);
    polkit_helper_parse_line(failure, &event);
    CHECK_EQ_INT(event.kind, POLKIT_HELPER_EVENT_FAILURE);
    polkit_helper_parse_line(unknown, &event);
    CHECK_EQ_INT(event.kind, POLKIT_HELPER_EVENT_FAILURE);
  }

  TEST_CASE("Conversation over a socket") {
    // GIVEN
    int sv[2];
    CHECK_EQ_INT(socketpair(AF_UNIX, SOCK_STREAM, 0, sv), 0);
    polkit_helper_t* helper = polkit_helper_create_for_fd(sv[0]);
    CHECK(helper != NULL);
    polkit_helper_event_t event;

    // WHEN: A partial line arrives.
    send_str(sv[1], "PAM_TEXT_INFO hel");
    polkit_helper_read(helper);

    // THEN: No event yet.
    CHECK_EQ_BOOL(polkit_helper_next_event(helper, &event), false);

    // WHEN: The rest of the line and a prompt arrive.
    send_str(sv[1], "lo\nPAM_PROMPT_ECHO_OFF Password: \n");
    polkit_helper_read(helper);

    // THEN
    CHECK_EQ_BOOL(polkit_helper_next_event(helper, &event), true);
    CHECK_EQ_INT(event.kind, POLKIT_HELPER_EVENT_TEXT_INFO);
    CHECK_EQ_STR(event.text, "hello");
    CHECK_EQ_BOOL(polkit_helper_next_event(helper, &event), true);
    CHECK_EQ_INT(event.kind, POLKIT_HELPER_EVENT_PROMPT_ECHO_OFF);
    CHECK_EQ_STR(event.text, "Password: ");
    CHECK_EQ_BOOL(polkit_helper_next_event(helper, &event), false);

    // WHEN: The agent responds.
    CHECK_EQ_BOOL(polkit_helper_respond(helper, "secret"), true);
    CHECK_EQ_BOOL(polkit_helper_respond(helper, "bad\nresponse"), false);

    // THEN: The helper receives the response with a newline terminator.
    char buf[64] = {0};
    ssize_t count = read(sv[1], buf, sizeof(buf) - 1);
    CHECK_EQ_INT((int)count, 7);
    CHECK_EQ_STR(buf, "secret\n");

    // WHEN: The helper reports success.
    send_str(sv[1], "SUCCESS\nPAM_TEXT_INFO ignored\n");
    polkit_helper_read(helper);

    // THEN: Nothing is reported after the final event.
    CHECK_EQ_BOOL(polkit_helper_next_event(helper, &event), true);
    CHECK_EQ_INT(event.kind, POLKIT_HELPER_EVENT_SUCCESS);
    CHECK_EQ_BOOL(polkit_helper_next_event(helper, &event), false);

    polkit_helper_destroy(helper);
    close(sv[1]);
  }

  TEST_CASE("Closed connection is a failure") {
    // GIVEN
    int sv[2];
    CHECK_EQ_INT(socketpair(AF_UNIX, SOCK_STREAM, 0, sv), 0);
    polkit_helper_t* helper = polkit_helper_create_for_fd(sv[0]);
    polkit_helper_event_t event;

    // WHEN
    send_str(sv[1], "PAM_PROMPT_ECHO_OFF Password: \n");
    close(sv[1]);
    polkit_helper_read(helper);

    // THEN
    CHECK_EQ_BOOL(polkit_helper_next_event(helper, &event), true);
    CHECK_EQ_INT(event.kind, POLKIT_HELPER_EVENT_PROMPT_ECHO_OFF);
    CHECK_EQ_BOOL(polkit_helper_next_event(helper, &event), true);
    CHECK_EQ_INT(event.kind, POLKIT_HELPER_EVENT_FAILURE);
    CHECK_EQ_BOOL(polkit_helper_next_event(helper, &event), false);
    CHECK_EQ_BOOL(polkit_helper_respond(helper, "secret"), false);

    polkit_helper_destroy(helper);
  }
}
