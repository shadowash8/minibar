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

#include "input.h"

#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <linux/input.h>
#include <sys/mman.h>
#include <xkbcommon/xkbcommon.h>

#define LOG_MODULE "input"
#define LOG_ENABLE_DBG 0
#include "log.h"

struct input_s {
  struct xkb_context* context;
  struct xkb_keymap* keymap;
  struct xkb_state* state;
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

static void fill_modifiers(input_t* self, key_event_t* out) {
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

input_t* input_create(void) {
  input_t* self = (input_t*)calloc(1, sizeof(*self));
  if (self == NULL) {
    return NULL;
  }

  self->context = xkb_context_new(XKB_CONTEXT_NO_FLAGS);
  if (self->context == NULL) {
    free(self);
    return NULL;
  }

  return self;
}

void input_destroy(input_t* self) {
  if (self == NULL) {
    return;
  }

  xkb_state_unref(self->state);
  xkb_keymap_unref(self->keymap);
  xkb_context_unref(self->context);
  free(self);
}

void input_handle_keymap(input_t* self, int fd, uint32_t size) {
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

  struct xkb_keymap* keymap = xkb_keymap_new_from_buffer(
      self->context, map, size, XKB_KEYMAP_FORMAT_TEXT_V1, XKB_KEYMAP_COMPILE_NO_FLAGS);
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
}

void input_handle_modifiers(input_t* self,
                            uint32_t depressed,
                            uint32_t latched,
                            uint32_t locked,
                            uint32_t group) {
  if (self == NULL || self->state == NULL) {
    return;
  }

  xkb_state_update_mask(self->state, depressed, latched, locked, 0, 0, group);
}

bool input_translate_key(input_t* self, uint32_t keycode, key_event_t* out) {
  if (out == NULL) {
    return false;
  }

  *out = (key_event_t){
      .key = KEY_CODE_NONE,
      .text = "",
  };

  if (self == NULL) {
    return false;
  }

  if (self->state == NULL) {
    out->key = key_from_evdev(keycode);
    return out->key != KEY_CODE_NONE;
  }

  const xkb_keycode_t xkb_keycode = (xkb_keycode_t)(keycode + 8U);
  out->key = key_from_keysym(xkb_state_key_get_one_sym(self->state, xkb_keycode));

  char text[sizeof(out->text)];
  const int text_len = xkb_state_key_get_utf8(self->state, xkb_keycode, text, sizeof(text));
  if (text_len > 0 && !text_has_control_character(text)) {
    text[sizeof(text) - 1] = 0;
    memcpy(out->text, text, sizeof(out->text));
  }

  fill_modifiers(self, out);

  return out->key != KEY_CODE_NONE || out->text[0] != 0;
}

bool input_key_repeats(input_t* self, uint32_t keycode) {
  if (self == NULL || self->keymap == NULL) {
    return true;
  }
  return xkb_keymap_key_repeats(self->keymap, (xkb_keycode_t)(keycode + 8U)) != 0;
}
