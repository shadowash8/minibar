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

#include <input/keyboard.h>

#include <linux/input.h>
#include <locale.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>
#include <xkbcommon/xkbcommon-compose.h>
#include <xkbcommon/xkbcommon-keysyms.h>
#include <xkbcommon/xkbcommon.h>

#include <input/events.h>

#define LOG_MODULE "keyboard"
#define LOG_ENABLE_DBG 0
#include <base/log.h>

struct keyboard_s {
  struct xkb_context* context;
  struct xkb_keymap* keymap;
  struct xkb_state* state;
  struct xkb_compose_table* compose_table;
  struct xkb_compose_state* compose_state;
};

//-------------------------------------------------------------------------------------------------
// Helpers.
//-------------------------------------------------------------------------------------------------

static enum key_t key_from_keysym(xkb_keysym_t sym) {
  switch (sym) {
    case XKB_KEY_Up:
      return KEY_CODE_UP;
    case XKB_KEY_Down:
      return KEY_CODE_DOWN;
    case XKB_KEY_Return:
    case XKB_KEY_KP_Enter:
      return KEY_CODE_ENTER;
    case XKB_KEY_Escape:
      return KEY_CODE_ESCAPE;
    case XKB_KEY_Left:
      return KEY_CODE_LEFT;
    case XKB_KEY_Right:
      return KEY_CODE_RIGHT;
    case XKB_KEY_BackSpace:
      return KEY_CODE_BACKSPACE;
    case XKB_KEY_Delete:
      return KEY_CODE_DELETE;
    case XKB_KEY_Home:
      return KEY_CODE_HOME;
    case XKB_KEY_End:
      return KEY_CODE_END;
    default:
      return KEY_CODE_NONE;
  }
}

static enum key_t key_from_evdev(uint32_t keycode) {
  switch (keycode) {
    case KEY_UP:
      return KEY_CODE_UP;
    case KEY_DOWN:
      return KEY_CODE_DOWN;
    case KEY_ENTER:
    case KEY_KPENTER:
      return KEY_CODE_ENTER;
    case KEY_ESC:
      return KEY_CODE_ESCAPE;
    case KEY_LEFT:
      return KEY_CODE_LEFT;
    case KEY_RIGHT:
      return KEY_CODE_RIGHT;
    case KEY_BACKSPACE:
      return KEY_CODE_BACKSPACE;
    case KEY_DELETE:
      return KEY_CODE_DELETE;
    case KEY_HOME:
      return KEY_CODE_HOME;
    case KEY_END:
      return KEY_CODE_END;
    default:
      return KEY_CODE_NONE;
  }
}

static bool text_has_control_character(const char* text) {
  for (const char* c = text; *c != 0; ++c) {
    const unsigned char uc = (unsigned char)*c;
    if (uc < 0x20U || uc == 0x7fU) {
      return true;
    }
  }
  return false;
}

static void copy_composed_text(keyboard_t* self, key_event_t* out) {
  // Use a buffer that is large enough for realistic compose results. The event text is smaller, so
  // truncate at a UTF-8 codepoint boundary if necessary.
  char text[64];
  const int required = xkb_compose_state_get_utf8(self->compose_state, text, sizeof(text));
  if (required <= 0) {
    return;
  }

  size_t len = (size_t)required;
  if (len >= sizeof(text)) {
    len = sizeof(text) - 1;
  }
  text[len] = 0;

  if (len >= sizeof(out->text)) {
    len = sizeof(out->text) - 1;
    while (len > 0 && ((unsigned char)text[len] & 0xc0U) == 0x80U) {
      --len;
    }
    text[len] = 0;
  }

  if (!text_has_control_character(text)) {
    memcpy(out->text, text, len + 1);
  }
}

static void fill_modifiers(keyboard_t* self, key_event_t* out) {
  if (self->state == NULL) {
    return;
  }
  out->ctrl =
      xkb_state_mod_name_is_active(self->state, XKB_MOD_NAME_CTRL, XKB_STATE_MODS_EFFECTIVE) > 0;
  out->alt =
      xkb_state_mod_name_is_active(self->state, XKB_MOD_NAME_ALT, XKB_STATE_MODS_EFFECTIVE) > 0;
  out->shift =
      xkb_state_mod_name_is_active(self->state, XKB_MOD_NAME_SHIFT, XKB_STATE_MODS_EFFECTIVE) > 0;
  out->super =
      xkb_state_mod_name_is_active(self->state, XKB_MOD_NAME_LOGO, XKB_STATE_MODS_EFFECTIVE) > 0;
}

//-------------------------------------------------------------------------------------------------
// Public API.
//-------------------------------------------------------------------------------------------------

keyboard_t* keyboard_create(void) {
  keyboard_t* self = (keyboard_t*)calloc(1, sizeof(*self));
  if (self == NULL) {
    return NULL;
  }

  self->context = xkb_context_new(XKB_CONTEXT_NO_FLAGS);
  if (self->context == NULL) {
    free(self);
    return NULL;
  }

  const char* locale = setlocale(LC_CTYPE, NULL);
  if (locale == NULL || locale[0] == 0) {
    locale = "C";
  }

  self->compose_table =
      xkb_compose_table_new_from_locale(self->context, locale, XKB_COMPOSE_COMPILE_NO_FLAGS);
  if (self->compose_table == NULL) {
    LOG_DBG("no compose table available for locale %s", locale);
    return self;
  }

  self->compose_state = xkb_compose_state_new(self->compose_table, XKB_COMPOSE_STATE_NO_FLAGS);
  if (self->compose_state == NULL) {
    LOG_WARN("failed to create compose state");
    xkb_compose_table_unref(self->compose_table);
    self->compose_table = NULL;
  }

  return self;
}

void keyboard_destroy(keyboard_t* self) {
  if (self == NULL) {
    return;
  }

  xkb_compose_state_unref(self->compose_state);
  xkb_compose_table_unref(self->compose_table);
  xkb_state_unref(self->state);
  xkb_keymap_unref(self->keymap);
  xkb_context_unref(self->context);
  free(self);
}

void keyboard_install_keymap(keyboard_t* self, int fd, uint32_t size) {
  if (self == NULL || fd < 0) {
    if (fd >= 0) {
      close(fd);
    }
    return;
  }

  if (size == 0) {
    close(fd);
    return;
  }

  void* map = mmap(NULL, size, PROT_READ, MAP_PRIVATE, fd, 0);
  close(fd);
  if (map == MAP_FAILED) {
    LOG_ERRNO("failed to mmap keymap");
    return;
  }

  // The keymap is a NUL-terminated string. Some compositors include the terminator in the
  // advertised size, and libxkbcommon < 1.6 rejects it if included in the buffer length.
  size_t keymap_size = size;
  if (((const char*)map)[keymap_size - 1] == '\0') {
    --keymap_size;
  }

  struct xkb_keymap* keymap =
      keymap_size > 0 ? xkb_keymap_new_from_buffer(self->context, map, keymap_size,
                                                   XKB_KEYMAP_FORMAT_TEXT_V1,
                                                   XKB_KEYMAP_COMPILE_NO_FLAGS)
                      : NULL;
  munmap(map, size);

  if (keymap == NULL) {
    LOG_WARN("failed to parse keymap");
    return;
  }

  struct xkb_state* state = xkb_state_new(keymap);
  if (state == NULL) {
    LOG_WARN("failed to create xkb state");
    xkb_keymap_unref(keymap);
    return;
  }

  xkb_state_unref(self->state);
  xkb_keymap_unref(self->keymap);
  self->keymap = keymap;
  self->state = state;

  // A pending compose sequence is no longer meaningful with the new keymap.
  keyboard_reset_compose(self);
}

void keyboard_update_modifiers(keyboard_t* self,
                               uint32_t depressed,
                               uint32_t latched,
                               uint32_t locked,
                               uint32_t group) {
  if (self == NULL || self->state == NULL) {
    return;
  }

  xkb_state_update_mask(self->state, depressed, latched, locked, 0, 0, group);
}

enum key_result_t keyboard_translate_key(keyboard_t* self, uint32_t keycode, key_event_t* out) {
  if (out == NULL) {
    return KEY_RESULT_NONE;
  }

  *out = (key_event_t){
      .key = KEY_CODE_NONE,
      .text = "",
  };

  if (self == NULL) {
    return KEY_RESULT_NONE;
  }

  if (self->state == NULL) {
    out->key = key_from_evdev(keycode);
    return out->key != KEY_CODE_NONE ? KEY_RESULT_EVENT : KEY_RESULT_NONE;
  }

  const xkb_keycode_t xkb_keycode = (xkb_keycode_t)(keycode + 8U);
  const xkb_keysym_t sym = xkb_state_key_get_one_sym(self->state, xkb_keycode);
  out->key = key_from_keysym(sym);
  fill_modifiers(self, out);

  // Special keys cancel a pending compose sequence and are then handled normally. This keeps
  // navigation, editing and Escape behavior unchanged while composing.
  if (out->key != KEY_CODE_NONE) {
    keyboard_reset_compose(self);
    return KEY_RESULT_EVENT;
  }

  // Do not let shortcuts participate in compose sequences.
  if (out->ctrl || out->alt || out->super) {
    keyboard_reset_compose(self);
  } else if (self->compose_state != NULL && sym != XKB_KEY_NoSymbol) {
    const enum xkb_compose_feed_result feed = xkb_compose_state_feed(self->compose_state, sym);
    if (feed == XKB_COMPOSE_FEED_ACCEPTED) {
      switch (xkb_compose_state_get_status(self->compose_state)) {
        case XKB_COMPOSE_COMPOSING:
          return KEY_RESULT_CONSUMED;
        case XKB_COMPOSE_COMPOSED:
          copy_composed_text(self, out);
          return out->text[0] != 0 ? KEY_RESULT_EVENT : KEY_RESULT_CONSUMED;
        case XKB_COMPOSE_CANCELLED:
          // Discard the sequence and the keysym that cancelled it (libX11 behavior).
          return KEY_RESULT_CONSUMED;
        case XKB_COMPOSE_NOTHING:
        default:
          break;
      }
    }
  }

  char text[sizeof(out->text)];
  const int text_len = xkb_state_key_get_utf8(self->state, xkb_keycode, text, sizeof(text));
  if (text_len > 0 && !text_has_control_character(text)) {
    text[sizeof(text) - 1] = 0;
    memcpy(out->text, text, sizeof(out->text));
  }

  return out->key != KEY_CODE_NONE || out->text[0] != 0 ? KEY_RESULT_EVENT : KEY_RESULT_NONE;
}

void keyboard_reset_compose(keyboard_t* self) {
  if (self != NULL && self->compose_state != NULL) {
    xkb_compose_state_reset(self->compose_state);
  }
}

bool keyboard_key_repeats(keyboard_t* self, uint32_t keycode) {
  if (self == NULL || self->keymap == NULL) {
    return true;
  }
  return xkb_keymap_key_repeats(self->keymap, (xkb_keycode_t)(keycode + 8U)) != 0;
}
