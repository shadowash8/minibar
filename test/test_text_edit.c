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

#include "../src/text_edit.h"

#include <string.h>

#include <minitest.h>

TEST_MAIN("text edit") {
  TEST_CASE("Insert and move by codepoint") {
    // GIVEN
    text_edit_t edit;
    text_edit_init(&edit);

    // WHEN
    CHECK_EQ_BOOL(text_edit_insert(&edit,
                                   "a\xc3\xa5"
                                   "b"),
                  true);

    // THEN
    CHECK_EQ_STR(text_edit_text(&edit),
                 "a\xc3\xa5"
                 "b");
    CHECK_EQ_UINT(edit.len, 4);
    CHECK_EQ_UINT(text_edit_cursor(&edit), 4);

    CHECK_EQ_BOOL(text_edit_left(&edit), true);
    CHECK_EQ_UINT(text_edit_cursor(&edit), 3);
    CHECK_EQ_BOOL(text_edit_left(&edit), true);
    CHECK_EQ_UINT(text_edit_cursor(&edit), 1);
    CHECK_EQ_BOOL(text_edit_left(&edit), true);
    CHECK_EQ_UINT(text_edit_cursor(&edit), 0);
    CHECK_EQ_BOOL(text_edit_left(&edit), false);
    CHECK_EQ_UINT(text_edit_cursor(&edit), 0);

    CHECK_EQ_BOOL(text_edit_right(&edit), true);
    CHECK_EQ_UINT(text_edit_cursor(&edit), 1);
    CHECK_EQ_BOOL(text_edit_right(&edit), true);
    CHECK_EQ_UINT(text_edit_cursor(&edit), 3);
    CHECK_EQ_BOOL(text_edit_right(&edit), true);
    CHECK_EQ_UINT(text_edit_cursor(&edit), 4);
    CHECK_EQ_BOOL(text_edit_right(&edit), false);
  }

  TEST_CASE("Home, end and insert in the middle") {
    // GIVEN
    text_edit_t edit;
    text_edit_init(&edit);
    CHECK_EQ_BOOL(text_edit_insert(&edit, "hello"), true);

    // WHEN
    CHECK_EQ_BOOL(text_edit_home(&edit), true);
    CHECK_EQ_BOOL(text_edit_insert(&edit, "X"), true);

    // THEN
    CHECK_EQ_STR(text_edit_text(&edit), "Xhello");
    CHECK_EQ_UINT(text_edit_cursor(&edit), 1);

    // WHEN
    CHECK_EQ_BOOL(text_edit_end(&edit), true);
    CHECK_EQ_BOOL(text_edit_insert(&edit, "!"), true);

    // THEN
    CHECK_EQ_STR(text_edit_text(&edit), "Xhello!");
    CHECK_EQ_UINT(text_edit_cursor(&edit), 7);
    CHECK_EQ_BOOL(text_edit_home(&edit), true);
    CHECK_EQ_BOOL(text_edit_home(&edit), false);
    CHECK_EQ_BOOL(text_edit_end(&edit), true);
    CHECK_EQ_BOOL(text_edit_end(&edit), false);
  }

  TEST_CASE("Backspace and delete use whole codepoints") {
    // GIVEN
    text_edit_t edit;
    text_edit_init(&edit);
    CHECK_EQ_BOOL(text_edit_insert(&edit,
                                   "a\xc3\xa5"
                                   "b"),
                  true);

    // WHEN
    CHECK_EQ_BOOL(text_edit_left(&edit), true);
    CHECK_EQ_BOOL(text_edit_backspace(&edit), true);

    // THEN
    CHECK_EQ_STR(text_edit_text(&edit), "ab");
    CHECK_EQ_UINT(edit.len, 2);
    CHECK_EQ_UINT(text_edit_cursor(&edit), 1);

    // WHEN
    CHECK_EQ_BOOL(text_edit_delete(&edit), true);

    // THEN
    CHECK_EQ_STR(text_edit_text(&edit), "a");
    CHECK_EQ_UINT(edit.len, 1);
    CHECK_EQ_UINT(text_edit_cursor(&edit), 1);
    CHECK_EQ_BOOL(text_edit_delete(&edit), false);

    CHECK_EQ_BOOL(text_edit_backspace(&edit), true);
    CHECK_EQ_STR(text_edit_text(&edit), "");
    CHECK_EQ_BOOL(text_edit_backspace(&edit), false);
  }

  TEST_CASE("Reject control characters and invalid UTF-8") {
    // GIVEN
    text_edit_t edit;
    text_edit_init(&edit);
    CHECK_EQ_BOOL(text_edit_insert(&edit, "ok"), true);

    // WHEN/THEN
    CHECK_EQ_BOOL(text_edit_insert(&edit, "\n"), false);
    CHECK_EQ_BOOL(text_edit_insert(&edit, "\t"), false);
    CHECK_EQ_BOOL(text_edit_insert(&edit, "\x7f"), false);
    CHECK_EQ_BOOL(text_edit_insert(&edit, "\xc2\x80"), false);
    CHECK_EQ_BOOL(text_edit_insert(&edit, "\xc0\x80"), false);
    CHECK_EQ_BOOL(text_edit_insert(&edit, "\xff"), false);
    CHECK_EQ_BOOL(text_edit_insert(&edit, "\xe2\x82"), false);
    CHECK_EQ_BOOL(text_edit_insert(&edit, ""), false);
    CHECK_EQ_STR(text_edit_text(&edit), "ok");
    CHECK_EQ_UINT(text_edit_cursor(&edit), 2);
  }

  TEST_CASE("Truncate on overflow without splitting codepoints") {
    // GIVEN
    text_edit_t edit;
    text_edit_init(&edit);

    char fill[TEXT_EDIT_MAX_BYTES + 20];
    for (size_t i = 0; i < sizeof(fill); ++i) {
      fill[i] = 'a';
    }
    fill[sizeof(fill) - 1] = 0;

    // WHEN
    CHECK_EQ_BOOL(text_edit_insert(&edit, fill), true);

    // THEN
    CHECK_EQ_UINT(edit.len, TEXT_EDIT_MAX_BYTES);
    CHECK_EQ_UINT(strlen(text_edit_text(&edit)), TEXT_EDIT_MAX_BYTES);

    // Leave one byte free, then try to insert a two-byte codepoint.
    text_edit_t edit2;
    text_edit_init(&edit2);
    CHECK_EQ_BOOL(text_edit_insert(&edit2, fill), true);
    CHECK_EQ_BOOL(text_edit_backspace(&edit2), true);
    CHECK_EQ_UINT(edit2.len, TEXT_EDIT_MAX_BYTES - 1);
    CHECK_EQ_BOOL(text_edit_insert(&edit2, "\xc3\xa5"), false);
    CHECK_EQ_UINT(edit2.len, TEXT_EDIT_MAX_BYTES - 1);
  }
}
