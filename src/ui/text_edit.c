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

#include <ui/text_edit.h>

#include <stdint.h>
#include <string.h>

#include <base/string_utils.h>

//-------------------------------------------------------------------------------------------------
// Private.
//-------------------------------------------------------------------------------------------------

static size_t next_cursor(const text_edit_t* self) {
  if (self->cursor >= self->len) {
    return self->cursor;
  }
  const char* ptr = &self->text[self->cursor];
  (void)utf8_decode(&ptr);
  return (size_t)(ptr - self->text);
}

static size_t prev_cursor(const text_edit_t* self) {
  if (self->cursor == 0) {
    return 0;
  }

  size_t pos = self->cursor - 1;
  while (pos > 0 && ((unsigned char)self->text[pos] & 0xc0U) == 0x80U) {
    --pos;
  }
  return pos;
}

//-------------------------------------------------------------------------------------------------
// Public API.
//-------------------------------------------------------------------------------------------------

void text_edit_init(text_edit_t* self) {
  if (self == NULL) {
    return;
  }
  self->text[0] = 0;
  self->len = 0;
  self->cursor = 0;
}

bool text_edit_insert(text_edit_t* self, const char* text) {
  if (self == NULL || text == NULL) {
    return false;
  }

  const size_t text_len = strlen(text);

  // Validate the whole string before modifying the buffer.
  const char* ptr = text;
  while (*ptr != 0) {
    if (is_control_codepoint(utf8_decode(&ptr))) {
      return false;
    }
  }

  bool changed = false;
  size_t pos = 0;
  while (pos < text_len) {
    const char* next = &text[pos];
    (void)utf8_decode(&next);
    const size_t seq_len = (size_t)(next - &text[pos]);
    if (self->len + seq_len > TEXT_EDIT_MAX_BYTES) {
      break;
    }

    memmove(&self->text[self->cursor + seq_len],
            &self->text[self->cursor],
            self->len - self->cursor + 1);
    memcpy(&self->text[self->cursor], &text[pos], seq_len);
    self->len += seq_len;
    self->cursor += seq_len;
    pos += seq_len;
    changed = true;
  }

  return changed;
}

bool text_edit_backspace(text_edit_t* self) {
  if (self == NULL || self->cursor == 0) {
    return false;
  }

  const size_t start = prev_cursor(self);
  const size_t count = self->cursor - start;
  memmove(&self->text[start], &self->text[self->cursor], self->len - self->cursor + 1);
  self->len -= count;
  self->cursor = start;
  return true;
}

bool text_edit_delete(text_edit_t* self) {
  if (self == NULL || self->cursor >= self->len) {
    return false;
  }

  const size_t end = next_cursor(self);
  const size_t count = end - self->cursor;
  memmove(&self->text[self->cursor], &self->text[end], self->len - end + 1);
  self->len -= count;
  return true;
}

bool text_edit_left(text_edit_t* self) {
  if (self == NULL || self->cursor == 0) {
    return false;
  }
  self->cursor = prev_cursor(self);
  return true;
}

bool text_edit_right(text_edit_t* self) {
  if (self == NULL || self->cursor >= self->len) {
    return false;
  }
  self->cursor = next_cursor(self);
  return true;
}

bool text_edit_home(text_edit_t* self) {
  if (self == NULL || self->cursor == 0) {
    return false;
  }
  self->cursor = 0;
  return true;
}

bool text_edit_end(text_edit_t* self) {
  if (self == NULL || self->cursor == self->len) {
    return false;
  }
  self->cursor = self->len;
  return true;
}

const char* text_edit_text(const text_edit_t* self) {
  return self != NULL ? self->text : "";
}

size_t text_edit_cursor(const text_edit_t* self) {
  return self != NULL ? self->cursor : 0;
}
