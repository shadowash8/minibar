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

#include "text_edit.h"

#include <stdint.h>
#include <string.h>

//-------------------------------------------------------------------------------------------------
// UTF-8 helpers.
//-------------------------------------------------------------------------------------------------

static bool is_control_codepoint(uint32_t cp) {
  return cp < 0x20U || (cp >= 0x7fU && cp <= 0x9fU);
}

static size_t utf8_sequence_length(unsigned char lead) {
  if (lead < 0x80U) {
    return 1;
  }
  if ((lead & 0xe0U) == 0xc0U) {
    return 2;
  }
  if ((lead & 0xf0U) == 0xe0U) {
    return 3;
  }
  if ((lead & 0xf8U) == 0xf0U) {
    return 4;
  }
  return 0;
}

// Decode the UTF-8 codepoint starting at |offset|. Returns false for invalid sequences.
static bool utf8_decode(const char* text,
                        size_t len,
                        size_t offset,
                        uint32_t* codepoint,
                        size_t* seq_len) {
  if (offset >= len) {
    return false;
  }

  const unsigned char lead = (unsigned char)text[offset];
  const size_t n = utf8_sequence_length(lead);
  if (n == 0 || offset + n > len) {
    return false;
  }

  for (size_t i = 1; i < n; ++i) {
    if (((unsigned char)text[offset + i] & 0xc0U) != 0x80U) {
      return false;
    }
  }

  uint32_t cp = 0;
  switch (n) {
    case 1:
      cp = lead;
      break;
    case 2:
      cp = (uint32_t)(lead & 0x1fU);
      break;
    case 3:
      cp = (uint32_t)(lead & 0x0fU);
      break;
    case 4:
      cp = (uint32_t)(lead & 0x07U);
      break;
    default:
      return false;
  }
  for (size_t i = 1; i < n; ++i) {
    cp = (cp << 6) | (uint32_t)((unsigned char)text[offset + i] & 0x3fU);
  }

  if ((n == 2 && cp < 0x80U) || (n == 3 && cp < 0x800U) || (n == 4 && cp < 0x10000U) ||
      cp > 0x10ffffU || (cp >= 0xd800U && cp <= 0xdfffU)) {
    return false;
  }

  *codepoint = cp;
  *seq_len = n;
  return true;
}

static size_t next_cursor(const text_edit_t* self) {
  size_t seq_len = 0;
  uint32_t codepoint = 0;
  if (utf8_decode(self->text, self->len, self->cursor, &codepoint, &seq_len)) {
    return self->cursor + seq_len;
  }
  return self->cursor < self->len ? self->cursor + 1 : self->cursor;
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
  size_t pos = 0;
  while (pos < text_len) {
    uint32_t codepoint = 0;
    size_t seq_len = 0;
    if (!utf8_decode(text, text_len, pos, &codepoint, &seq_len) ||
        is_control_codepoint(codepoint)) {
      return false;
    }
    pos += seq_len;
  }

  bool changed = false;
  pos = 0;
  while (pos < text_len) {
    uint32_t codepoint = 0;
    size_t seq_len = 0;
    if (!utf8_decode(text, text_len, pos, &codepoint, &seq_len)) {
      break;
    }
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
