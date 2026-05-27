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

#include "ini.h"

#include <locale.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define LOG_MODULE "ini"
#define LOG_ENABLE_DBG 1
#include "log.h"

#define MAX_KEY_SIZE 255  //  Excluding zero termination.

struct ini_s {
  FILE* f;
  int line_no;
  locale_t c_locale;
  char* line_buf;
  size_t line_buf_size;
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

ini_t* ini_open(const char* filename) {
  ini_t* ini = (ini_t*)malloc(sizeof(ini_t));
  if (ini == NULL) {
    return NULL;
  }
  *ini = (ini_t){
      .line_no = 0,
  };

  ini->f = fopen(filename, "rb");
  if (ini->f == NULL) {
    free(ini);
    return NULL;
  }

  ini->c_locale = newlocale(LC_NUMERIC_MASK, "C", (locale_t)0);
  if (ini->c_locale == NULL) {
    fclose(ini->f);
    free(ini);
    return NULL;
  }

  return ini;
}

void ini_close(ini_t* ini) {
  if (ini == NULL) {
    return;
  }
  free(ini->line_buf);
  freelocale(ini->c_locale);
  fclose(ini->f);
  free(ini);
}

static bool is_whitespace(const char c) {
  int ci = (int)(unsigned char)c;
  return (ci > 0) && (ci <= 32);
}

bool ini_next(ini_t* ini) {
  // Read the line from the file.
  ssize_t len = getline(&ini->line_buf, &ini->line_buf_size, ini->f);
  if (len < 0) {
    return false;
  }
  ini->line_no += 1;

  // Trim and parse the line.
  size_t pos = 0;

  // First, get the key.
  for (; pos < len && is_whitespace(ini->line_buf[pos]); ++pos) {
  }
  const char* key_start = &ini->line_buf[pos];
  if (*key_start == '#') {
    // Comment.
    goto empty_line;
  }

  for (; pos < len && (!is_whitespace(ini->line_buf[pos])) && (ini->line_buf[pos] != '='); ++pos) {
  }
  const char* key_end = &ini->line_buf[pos];

  // Was this a section?
  if (*key_start == '[' && key_end > key_start && key_end[-1] == ']') {
    size_t section_len = min_size_t(key_end - key_start - 2, MAX_KEY_SIZE);
    memcpy(ini->section, key_start + 1, section_len);
    ini->section[section_len] = 0;
    ini->section_len = section_len;
    goto empty_line;
  }

  // Skip whitespace.
  for (; pos < len && is_whitespace(ini->line_buf[pos]); ++pos) {
  }

  // Ensure that we have an equals sign, and skip it.
  if (ini->line_buf[pos] != '=') {
    if (pos < len && ini->line_buf[pos] != '#') {
      LOG_WARN("line %d: malformed line: \"%s\"", ini->line_no, ini->line_buf);
    }
    goto empty_line;
  }
  ++pos;

  // Construct the "section.key" string.
  size_t partial_key_len = key_end - key_start;
  if (partial_key_len > 0) {
    size_t full_key_len = ini->section_len + 1 + partial_key_len;
    full_key_len = min_size_t(full_key_len, MAX_KEY_SIZE);
    memcpy(ini->key, ini->section, ini->section_len);
    if (ini->section_len < MAX_KEY_SIZE) {
      ini->key[ini->section_len] = '.';
      size_t bytes_left = full_key_len - ini->section_len - 1;
      memcpy(&ini->key[ini->section_len + 1], key_start, bytes_left);
    }
    ini->key[full_key_len] = 0;
    ini->key_len = full_key_len;
  } else {
    ini->key[0] = 0;
    ini->key_len = 0;
  }

  // Second, get the value.
  for (; pos < len && is_whitespace(ini->line_buf[pos]); ++pos) {
  }
  char* value_start = &ini->line_buf[pos];
  char str_end = 0;
  if (*value_start == '"' || *value_start == '\'') {
    str_end = *value_start;
    ++pos;
    ++value_start;
  }
  char* value_end = value_start;
  for (; pos < len; ++pos) {
    const char c = ini->line_buf[pos];
    if ((str_end == 0) && ((c == '#') || (c == 0))) {
      break;
    } else if ((str_end != 0) && (c == str_end)) {
      value_end = &ini->line_buf[pos];
      break;
    } else if (!is_whitespace(c)) {
      value_end = &ini->line_buf[pos + 1];
    }
  }
  if (str_end != 0) {
    if (*value_end != str_end) {
      LOG_WARN("line %d: malformed string value: \"%s\"", ini->line_no, ini->line_buf);
      goto empty_line;
    }
  }
  ini->value = value_start;
  *value_end = 0;
  ini->value_len = value_end - value_start;

  return true;

empty_line:
  ini->key[0] = 0;
  ini->key_len = 0;
  ini->value = &ini->key[0];
  ini->value_len = 0;
  return true;
}

bool ini_has_key_value(const ini_t* ini) {
  if (ini == NULL) {
    return false;
  }
  return ini->key_len > 0;
}

bool ini_is_key(const ini_t* ini, const char* key) {
  if (ini == NULL) {
    return false;
  }
  const size_t key_len = strlen(key);
  if (key_len != ini->key_len) {
    return false;
  }
  return memcmp(key, ini->key, key_len) == 0;
}

const char* ini_get_key(const ini_t* ini) {
  if (ini == NULL) {
    return NULL;
  }
  return ini->key;
}

const char* ini_as_str(const ini_t* ini) {
  if (ini == NULL) {
    return NULL;
  }
  return ini->value;
}

int ini_as_int(const ini_t* ini) {
  if (ini == NULL) {
    return 0;
  }
  return (int)atol(ini->value);
}

double ini_as_double(const ini_t* ini) {
  if (ini == NULL) {
    return 0.0;
  }
  locale_t old_locale = uselocale((locale_t)0);
  uselocale(ini->c_locale);
  double value = (double)atof(ini->value);
  uselocale(old_locale);
  return value;
}
