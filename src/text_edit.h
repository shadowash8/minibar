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

#ifndef MINIBAR_TEXT_EDIT_H_
#define MINIBAR_TEXT_EDIT_H_

#include <stdbool.h>
#include <stddef.h>

/// @brief Maximum number of bytes (excluding the NUL terminator) in an edit buffer.
#define TEXT_EDIT_MAX_BYTES 256

/// @brief A small UTF-8 aware single-line text edit buffer.
///
/// The cursor is always kept on a UTF-8 codepoint boundary.
typedef struct {
  char text[TEXT_EDIT_MAX_BYTES + 1];  ///< NUL terminated UTF-8 string.
  size_t len;                          ///< Length of the string in bytes.
  size_t cursor;                       ///< Cursor position (byte offset).
} text_edit_t;

/// @brief Initialize an empty edit buffer.
/// @param self The edit buffer.
void text_edit_init(text_edit_t* self);

/// @brief Insert UTF-8 text at the cursor.
///
/// Control characters are rejected. If the text does not fit, as many complete codepoints as
/// possible are inserted.
/// @param self The edit buffer.
/// @param text The UTF-8 text to insert. Must not be NULL.
/// @returns true if the buffer changed.
bool text_edit_insert(text_edit_t* self, const char* text);

/// @brief Delete the codepoint before the cursor.
/// @param self The edit buffer.
/// @returns true if the buffer changed.
bool text_edit_backspace(text_edit_t* self);

/// @brief Delete the codepoint after the cursor.
/// @param self The edit buffer.
/// @returns true if the buffer changed.
bool text_edit_delete(text_edit_t* self);

/// @brief Move the cursor one codepoint to the left.
/// @param self The edit buffer.
/// @returns true if the cursor moved.
bool text_edit_left(text_edit_t* self);

/// @brief Move the cursor one codepoint to the right.
/// @param self The edit buffer.
/// @returns true if the cursor moved.
bool text_edit_right(text_edit_t* self);

/// @brief Move the cursor to the beginning of the buffer.
/// @param self The edit buffer.
/// @returns true if the cursor moved.
bool text_edit_home(text_edit_t* self);

/// @brief Move the cursor to the end of the buffer.
/// @param self The edit buffer.
/// @returns true if the cursor moved.
bool text_edit_end(text_edit_t* self);

/// @brief Get the NUL terminated text.
/// @param self The edit buffer (may be NULL).
/// @returns The text, or an empty string if @p self is NULL.
const char* text_edit_text(const text_edit_t* self);

/// @brief Get the cursor position.
/// @param self The edit buffer (may be NULL).
/// @returns The cursor byte offset, or zero if @p self is NULL.
size_t text_edit_cursor(const text_edit_t* self);

#endif  // MINIBAR_TEXT_EDIT_H_
