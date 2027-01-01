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

#include <desktop/desktop_entry.h>

#include <locale.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include <base/ini.h>

#define APPLICATION_TYPE "Application"

//-------------------------------------------------------------------------------------------------
// Private helpers.
//-------------------------------------------------------------------------------------------------

enum key_l10n_level_t {
  KEY_L10N_UNSET = -1,
  KEY_L10N_NONE = 0,
  KEY_L10N_SHORT = 1,
  KEY_L10N_FULL = 2,
};

typedef struct {
  char full[64];
  char short_locale[8];
} locale_info_t;

// Copies the current locale from LC_MESSAGES, split into a full (lang_COUNTRY) and a short (lang)
// form. Encoding and modifier suffixes are ignored. No locale is set for "C" and "POSIX".
static void get_locale_info(locale_info_t* locale) {
  locale->full[0] = 0;
  locale->short_locale[0] = 0;

  const char* current = setlocale(LC_MESSAGES, NULL);
  if (current == NULL || current[0] == 0 || strcmp(current, "C") == 0 ||
      strcmp(current, "POSIX") == 0) {
    return;
  }

  const size_t full_len = strcspn(current, ".@");
  if (full_len == 0 || full_len >= sizeof(locale->full)) {
    return;
  }
  memcpy(locale->full, current, full_len);
  locale->full[full_len] = 0;

  const char* underscore = strchr(locale->full, '_');
  if (underscore != NULL) {
    const size_t short_len = (size_t)(underscore - locale->full);
    if (short_len > 0 && short_len < sizeof(locale->short_locale)) {
      memcpy(locale->short_locale, locale->full, short_len);
      locale->short_locale[short_len] = 0;
    }
  }
}

// Copies the value of a localized key into |*field| if it has higher priority than the value
// already stored (the first occurrence wins at equal priority). Returns true if the key matched.
// |*stored| is cleared if the value matched but could not be copied (out of memory).
static bool take_localized_value(char** field,
                                 enum key_l10n_level_t* level,
                                 enum key_l10n_level_t candidate_level,
                                 const ini_t* ini,
                                 const char* key,
                                 bool* stored) {
  if (*level >= candidate_level || !ini_is_key(ini, key)) {
    return false;
  }

  // The pointer from ini_as_str() dies with the next ini_next(): copy now.
  const char* value = ini_as_str(ini);
  char* copy = (value != NULL) ? strdup(value) : NULL;
  if (value != NULL && copy == NULL) {
    *stored = false;
  }

  free(*field);
  *field = copy;
  *level = candidate_level;
  return true;
}

// Copies a string field, taking localized variants into account. Localized values override the
// unlocalized value regardless of the order in which the keys appear in the file.
static bool take_localized_string(char** field,
                                  enum key_l10n_level_t* level,
                                  const ini_t* ini,
                                  const char* base_key,
                                  const locale_info_t* locale,
                                  bool* stored) {
  if (take_localized_value(field, level, KEY_L10N_NONE, ini, base_key, stored)) {
    return true;
  }

  char key[128];
  if (locale->short_locale[0] != 0) {
    snprintf(key, sizeof(key), "%s[%s]", base_key, locale->short_locale);
    if (take_localized_value(field, level, KEY_L10N_SHORT, ini, key, stored)) {
      return true;
    }
  }
  if (locale->full[0] != 0) {
    snprintf(key, sizeof(key), "%s[%s]", base_key, locale->full);
    if (take_localized_value(field, level, KEY_L10N_FULL, ini, key, stored)) {
      return true;
    }
  }

  return false;
}

// Copies the value of |key| into |*field| if the key matches and the field is
// still empty (the first occurrence wins). Returns true if the key matched.
// |*stored| is cleared if the value matched but could not be copied (out of memory).
static bool take_string(char** field, const ini_t* ini, const char* key, bool* stored) {
  if (*field != NULL || !ini_is_key(ini, key)) {
    return false;
  }
  // The pointer from ini_as_str() dies with the next ini_next(): copy now.
  const char* value = ini_as_str(ini);
  if (value != NULL) {
    *field = strdup(value);
    if (*field == NULL) {
      *stored = false;
    }
  }
  return true;
}

// Parses a boolean value of |key| into |*field|. The first occurrence wins (just like
// take_string()), which is what |*seen| tracks. Returns true if the key matched.
static bool take_bool(bool* field, bool* seen, const ini_t* ini, const char* key) {
  if (*seen || !ini_is_key(ini, key)) {
    return false;
  }
  *field = ini_as_bool(ini);
  *seen = true;
  return true;
}

// Parses Type=Application of |key| into |*is_application|. The first occurrence wins (just like
// take_string()), which is what |*seen| tracks. Returns true if the key matched.
static bool take_application_type(bool* is_application,
                                  bool* seen,
                                  const ini_t* ini,
                                  const char* key) {
  if (*seen || !ini_is_key(ini, key)) {
    return false;
  }
  const char* value = ini_as_str(ini);
  *is_application = value != NULL && strcmp(value, APPLICATION_TYPE) == 0;
  *seen = true;
  return true;
}

// Sets |*source| if the current key is |key|. Returns true if the key matched.
static bool take_source(enum desktop_entry_source_t* source,
                        enum desktop_entry_source_t value,
                        const ini_t* ini,
                        const char* key) {
  if (!ini_is_key(ini, key)) {
    return false;
  }
  *source = value;
  return true;
}

// Returns the end of the Exec token that starts at |s|. Whitespace inside double quotes does not
// end the token.
static const char* exec_token_end(const char* s) {
  bool quoted = false;
  for (; *s != 0 && (quoted || (*s != ' ' && *s != '\t')); ++s) {
    if (*s == '"') {
      quoted = !quoted;
    }
  }
  return s;
}

// Copies the file name part of the token [start, end) to |buffer|, without quotes. Returns true if
// the result is non-empty.
static bool copy_token_basename(const char* start, const char* end, char* buffer, size_t size) {
  const char* base = start;
  for (const char* c = start; c < end; ++c) {
    if (*c == '/') {
      base = c + 1;
    }
  }
  size_t len = 0;
  for (const char* c = base; c < end && len + 1 < size; ++c) {
    if (*c != '"') {
      buffer[len++] = *c;
    }
  }
  buffer[len] = 0;
  return len > 0;
}

//-------------------------------------------------------------------------------------------------
// Public API.
//-------------------------------------------------------------------------------------------------

#define DESKTOP_ENTRY_GROUP "Desktop Entry"
#define ENTRY_KEY(key) DESKTOP_ENTRY_GROUP "." key

desktop_entry_t* load_desktop_file(const char* path) {
  if (path == NULL) {
    return NULL;
  }
  // Only regular files can be desktop entries. This also rejects directories and FIFOs, which
  // fopen() would happily open but could never be read (or would block on).
  struct stat st;
  if (stat(path, &st) != 0 || !S_ISREG(st.st_mode)) {
    return NULL;
  }

  ini_t* ini = ini_open(path);
  if (ini == NULL) {
    return NULL;
  }

  desktop_entry_t* entry = calloc(1, sizeof(*entry));
  if (entry == NULL) {
    ini_close(ini);
    return NULL;
  }

  locale_info_t locale;
  get_locale_info(&locale);

  enum key_l10n_level_t name_l10n_level = KEY_L10N_UNSET;
  enum key_l10n_level_t generic_name_l10n_level = KEY_L10N_UNSET;
  enum key_l10n_level_t comment_l10n_level = KEY_L10N_UNSET;
  enum key_l10n_level_t keywords_l10n_level = KEY_L10N_UNSET;

  bool stored = true;
  bool saw_type = false;
  bool saw_hidden = false;
  bool saw_nodisplay = false;
  while (ini_next(ini)) {
    if (!ini_has_key_value(ini)) {
      continue;
    }
    if (take_application_type(&entry->is_application, &saw_type, ini, ENTRY_KEY("Type")) ||
        take_localized_string(
            &entry->name, &name_l10n_level, ini, ENTRY_KEY("Name"), &locale, &stored) ||
        take_localized_string(&entry->generic_name,
                              &generic_name_l10n_level,
                              ini,
                              ENTRY_KEY("GenericName"),
                              &locale,
                              &stored) ||
        take_localized_string(
            &entry->comment, &comment_l10n_level, ini, ENTRY_KEY("Comment"), &locale, &stored) ||
        take_string(&entry->exec, ini, ENTRY_KEY("Exec"), &stored) ||
        take_string(&entry->icon, ini, ENTRY_KEY("Icon"), &stored) ||
        take_string(&entry->try_exec, ini, ENTRY_KEY("TryExec"), &stored) ||
        take_string(&entry->path, ini, ENTRY_KEY("Path"), &stored) ||
        take_localized_string(
            &entry->keywords, &keywords_l10n_level, ini, ENTRY_KEY("Keywords"), &locale, &stored) ||
        take_string(&entry->only_show_in, ini, ENTRY_KEY("OnlyShowIn"), &stored) ||
        take_string(&entry->not_show_in, ini, ENTRY_KEY("NotShowIn"), &stored) ||
        take_bool(&entry->hidden, &saw_hidden, ini, ENTRY_KEY("Hidden")) ||
        take_bool(&entry->nodisplay, &saw_nodisplay, ini, ENTRY_KEY("NoDisplay")) ||
        take_source(&entry->source, DESKTOP_ENTRY_SOURCE_FLATPAK, ini, ENTRY_KEY("X-Flatpak")) ||
        take_source(
            &entry->source, DESKTOP_ENTRY_SOURCE_SNAP, ini, ENTRY_KEY("X-SnapInstanceName"))) {
      if (!stored) {
        break;  // Out of memory while copying a value.
      }
      continue;
    }
  }

  ini_close(ini);
  if (!stored) {
    desktop_entry_destroy(entry);
    return NULL;
  }
  return entry;
}

void desktop_entry_destroy(desktop_entry_t* self) {
  if (self == NULL) {
    return;
  }
  free(self->id);
  free(self->name);
  free(self->generic_name);
  free(self->comment);
  free(self->exec);
  free(self->icon);
  free(self->try_exec);
  free(self->path);
  free(self->keywords);
  free(self->only_show_in);
  free(self->not_show_in);
  free(self);
}

char* desktop_entry_strip_field_codes(const char* exec) {
  if (exec == NULL) {
    return NULL;
  }

  char* result = strdup(exec);
  if (result == NULL) {
    return NULL;
  }

  char* src = result;
  char* dst = result;

  // Strip field codes from a desktop file Exec string (e.g. %U, %f, %%).
  while (*src != 0) {
    if (*src == '%' && *(src + 1) != 0) {
      char code = *(src + 1);
      if (code == '%') {
        *dst++ = '%';
        src += 2;
      } else if ((code >= 'a' && code <= 'z') || (code >= 'A' && code <= 'Z')) {
        src += 2;
      } else {
        *dst++ = *src++;
      }
    } else {
      *dst++ = *src++;
    }
  }
  *dst = 0;

  // Trim trailing whitespace.
  while (dst > result && (dst[-1] == ' ' || dst[-1] == '\t')) {
    dst--;
  }
  *dst = 0;

  return result;
}

bool desktop_entry_command_name(const desktop_entry_t* self, char* buffer, size_t size) {
  if (buffer == NULL || size == 0) {
    return false;
  }
  buffer[0] = 0;
  if (self == NULL || self->exec == NULL) {
    return false;
  }

  static const char flatpak_command_arg[] = "--command=";
  const size_t flatpak_command_arg_len = sizeof(flatpak_command_arg) - 1;

  bool after_env = false;
  bool is_flatpak = false;
  const char* s = self->exec;
  for (;;) {
    s += strspn(s, " \t");
    if (*s == 0) {
      break;
    }
    const char* end = exec_token_end(s);
    const size_t len = (size_t)(end - s);

    if (is_flatpak) {
      // The program that runs inside the Flatpak sandbox.
      if (len > flatpak_command_arg_len &&
          strncmp(s, flatpak_command_arg, flatpak_command_arg_len) == 0) {
        return copy_token_basename(s + flatpak_command_arg_len, end, buffer, size);
      }
    } else if (after_env && (*s == '-' || memchr(s, '=', len) != NULL)) {
      // Skip the options and variable assignments of "env".
    } else if (!copy_token_basename(s, end, buffer, size)) {
      break;
    } else if (strcmp(buffer, "env") == 0) {
      after_env = true;
    } else if (strcmp(buffer, "flatpak") == 0) {
      is_flatpak = true;
    } else {
      return true;
    }
    s = end;
  }

  buffer[0] = 0;
  return false;
}

const char* desktop_entry_display_name(const desktop_entry_t* self, char* buffer, size_t size) {
  if (self != NULL) {
    if (self->name != NULL && self->name[0] != '\0') {
      return self->name;
    }
    if (desktop_entry_command_name(self, buffer, size)) {
      return buffer;
    }
  }
  return "?";
}

char* desktop_entry_build_exec(const desktop_entry_t* self) {
  if (self == NULL || self->exec == NULL) {
    return NULL;
  }
  return desktop_entry_strip_field_codes(self->exec);
}

bool desktop_entry_is_application(const desktop_entry_t* self) {
  if (self == NULL) {
    return false;
  }
  return self->is_application && (!self->hidden) && (!self->nodisplay) && (self->exec != NULL) &&
         (self->exec[0] != '\0');
}
