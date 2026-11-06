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

#include <base/ini.h>

#include <locale.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <base/string_utils.h>

#define LOG_MODULE "ini"
#define LOG_ENABLE_DBG 1
#include <base/log.h>

//-------------------------------------------------------------------------------------------------
// Private.
//-------------------------------------------------------------------------------------------------

#define MAX_KEY_SIZE 255  //  Excluding zero termination.

struct ini_s {
  FILE* f;
  int line_no;
  locale_t c_locale;
  char* line_buf;
  size_t line_buf_size;
  char* value_buf;
  size_t value_buf_size;
  char section[MAX_KEY_SIZE + 1];
  size_t section_len;
  char key[MAX_KEY_SIZE + 1];
  size_t key_len;
  const char* value;
  size_t value_len;
};

static size_t min_size_t(size_t a, size_t b) {
  return (a < b) ? a : b;
}

// Read the next line into self->line_buf. Same return value as getline().
static ssize_t ini_read_line(ini_t* self) {
  char* buf = self->line_buf;
  size_t size = self->line_buf_size;
  const ssize_t len = getline(&buf, &size, self->f);
  self->line_buf = buf;
  self->line_buf_size = size;
  return len;
}

//-------------------------------------------------------------------------------------------------
// Public API.
//-------------------------------------------------------------------------------------------------

ini_t* ini_open(const char* filename) {
  ini_t* self = (ini_t*)malloc(sizeof(ini_t));
  if (self == NULL) {
    return NULL;
  }
  *self = (ini_t){
      .line_no = 0,
      .value_buf = NULL,
      .value_buf_size = 0,
  };

  self->f = fopen(filename, "rb");
  if (self->f == NULL) {
    free(self);
    return NULL;
  }

  self->c_locale = newlocale(LC_NUMERIC_MASK, "C", (locale_t)0);
  if (self->c_locale == NULL) {
    fclose(self->f);
    free(self);
    return NULL;
  }

  return self;
}

void ini_close(ini_t* self) {
  if (self == NULL) {
    return;
  }
  free(self->line_buf);
  free(self->value_buf);
  freelocale(self->c_locale);
  fclose(self->f);
  free(self);
}

bool ini_next(ini_t* self) {
  if (self == NULL) {
    return false;
  }

  // Read the line from the file.
  ssize_t line_len = ini_read_line(self);
  if (line_len < 0) {
    return false;
  }
  self->line_no += 1;

  // Trim and parse the line.
  const size_t len = (size_t)line_len;
  size_t pos = 0;

  // First, get the key.
  for (; pos < len && is_whitespace(self->line_buf[pos]); ++pos) {
  }
  const char* key_start = &self->line_buf[pos];
  if (*key_start == '#') {
    // Comment.
    goto empty_line;
  }

  // Was this a section?
  if (*key_start == '[') {
    // Find the closing ']'.
    ++pos;
    const char* sec_start = &self->line_buf[pos];
    while (pos < len && self->line_buf[pos] != ']') {
      ++pos;
    }
    if (pos < len) {
      size_t sec_len = min_size_t((size_t)(&self->line_buf[pos] - sec_start), MAX_KEY_SIZE);
      memcpy(self->section, sec_start, sec_len);
      self->section[sec_len] = 0;
      self->section_len = sec_len;
    }
    goto empty_line;
  }

  // Read key until '='. Allow spaces in key names.
  const char* key_end = key_start;
  for (; pos < len && self->line_buf[pos] != '='; ++pos) {
    if (!is_whitespace(self->line_buf[pos])) {
      key_end = &self->line_buf[pos + 1];
    }
  }

  // Ensure that we have an equals sign, and skip it.
  if (pos >= len || self->line_buf[pos] != '=') {
    if (pos < len && self->line_buf[pos] != '#') {
      LOG_WARN("line %d: malformed line: \"%s\"", self->line_no, self->line_buf);
    }
    goto empty_line;
  }
  ++pos;

  // Construct the "section.key" string.
  size_t partial_key_len = (size_t)(key_end - key_start);
  if (partial_key_len > 0) {
    const size_t sec_len = min_size_t(self->section_len, MAX_KEY_SIZE);
    size_t full_key_len = sec_len;
    memcpy(self->key, self->section, sec_len);
    if (sec_len < MAX_KEY_SIZE) {
      self->key[sec_len] = '.';
      const size_t bytes_left = min_size_t(partial_key_len, MAX_KEY_SIZE - sec_len - 1);
      memcpy(&self->key[sec_len + 1], key_start, bytes_left);
      full_key_len = sec_len + 1 + bytes_left;
    }
    self->key[full_key_len] = 0;
    self->key_len = full_key_len;
  } else {
    self->key[0] = 0;
    self->key_len = 0;
  }

  // Second, get the value.
  for (; pos < len && is_whitespace(self->line_buf[pos]); ++pos) {
  }
  char* value_start = &self->line_buf[pos];
  char str_end = 0;
  if (*value_start == '"' || *value_start == '\'') {
    str_end = *value_start;
    ++pos;
    ++value_start;
  }
  char* value_end = value_start;
  const size_t value_offset = (size_t)(value_start - self->line_buf);
  for (; pos < len; ++pos) {
    const char c = self->line_buf[pos];
    if (str_end == 0 && c == 0) {
      break;
    }
    if (str_end == 0 && c == '#' && pos > value_offset && is_whitespace(self->line_buf[pos - 1])) {
      break;
    }
    if ((str_end != 0) && (c == str_end)) {
      value_end = &self->line_buf[pos];
      break;
    }
    if (!is_whitespace(c)) {
      value_end = &self->line_buf[pos + 1];
    }
  }
  if (str_end != 0) {
    if (*value_end != str_end) {
      LOG_WARN("line %d: malformed string value: \"%s\"", self->line_no, self->line_buf);
      goto empty_line;
    }
  }

  // Check for line continuation (unquoted values ending with '\').
  if (str_end == 0 && value_end > value_start && *(value_end - 1) == '\\') {
    size_t current_len = (size_t)(value_end - value_start - 1);
    size_t needed = current_len + 1;
    if (needed > self->value_buf_size) {
      self->value_buf_size = needed + 256;
      char* new_buf = realloc(self->value_buf, self->value_buf_size);
      if (new_buf == NULL) {
        free(self->value_buf);
        self->value_buf_size = 0;
        self->value_buf = NULL;
        goto no_cont;
      }
      self->value_buf = new_buf;
    }
    memcpy(self->value_buf, value_start, current_len);
    size_t buf_pos = current_len;
    self->value_buf[buf_pos] = 0;

    while (true) {
      ssize_t cont_line_len = ini_read_line(self);
      if (cont_line_len < 0) {
        break;
      }
      self->line_no += 1;

      size_t clen = (size_t)cont_line_len;
      while (clen > 0 && (self->line_buf[clen - 1] == '\n' || self->line_buf[clen - 1] == '\r')) {
        --clen;
      }

      size_t cont_start = 0;
      while (cont_start < clen && is_whitespace(self->line_buf[cont_start])) {
        ++cont_start;
      }

      size_t cont_end = clen;
      while (cont_end > cont_start && is_whitespace(self->line_buf[cont_end - 1])) {
        --cont_end;
      }

      bool cont_again = (cont_end > cont_start && self->line_buf[cont_end - 1] == '\\');
      size_t part_len = cont_again ? (cont_end - 1 - cont_start) : (cont_end - cont_start);

      if (buf_pos + part_len + 1 > self->value_buf_size) {
        self->value_buf_size = buf_pos + part_len + 256;
        char* new_buf = realloc(self->value_buf, self->value_buf_size);
        if (new_buf == NULL) {
          free(self->value_buf);
          self->value_buf_size = 0;
          self->value_buf = NULL;
          // ini_read_line() may have reallocated line_buf, so value_start/value_end are stale here.
          LOG_ERR("line %d: out of memory", self->line_no);
          goto empty_line;
        }
        self->value_buf = new_buf;
      }

      memcpy(&self->value_buf[buf_pos], &self->line_buf[cont_start], part_len);
      buf_pos += part_len;
      self->value_buf[buf_pos] = 0;

      if (!cont_again) {
        break;
      }
    }

    self->value = self->value_buf;
    self->value_len = buf_pos;
    return true;
  }

no_cont:
  self->value = value_start;
  *value_end = 0;
  self->value_len = (size_t)(value_end - value_start);

  return true;

empty_line:
  self->key[0] = 0;
  self->key_len = 0;
  self->value = &self->key[0];
  self->value_len = 0;
  return true;
}

bool ini_has_key_value(const ini_t* self) {
  if (self == NULL) {
    return false;
  }
  return self->key_len > 0;
}

bool ini_is_key(const ini_t* self, const char* key) {
  if (self == NULL) {
    return false;
  }
  const size_t key_len = strlen(key);
  if (key_len != self->key_len) {
    return false;
  }
  return memcmp(key, self->key, key_len) == 0;
}

const char* ini_get_key(const ini_t* self) {
  if (self == NULL) {
    return NULL;
  }
  return self->key;
}

const char* ini_as_str(const ini_t* self) {
  if (self == NULL) {
    return NULL;
  }
  return self->value;
}

int ini_as_int(const ini_t* self) {
  if (self == NULL) {
    return 0;
  }
  return (int)atol(self->value);
}

double ini_as_double(const ini_t* self) {
  if (self == NULL) {
    return 0.0;
  }
  locale_t old_locale = uselocale((locale_t)0);
  uselocale(self->c_locale);
  double value = atof(self->value);
  uselocale(old_locale);
  return value;
}

bool ini_as_bool(const ini_t* self) {
  if (self == NULL) {
    return 0;
  }
  if (str_equal_ignore_case(self->value, "true") || str_equal_ignore_case(self->value, "yes") ||
      str_equal_ignore_case(self->value, "on") || str_equal_ignore_case(self->value, "1")) {
    return true;
  }
  return false;
}
