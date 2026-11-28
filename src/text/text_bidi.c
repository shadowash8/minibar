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

#include <text/text_bidi.h>

#include <stdint.h>
#include <string.h>

#include <base/string_utils.h>

//-------------------------------------------------------------------------------------------------
// Helpers.
//-------------------------------------------------------------------------------------------------

static enum text_direction_t classify_codepoint(uint32_t cp) {
  if (cp <= 0x0020U) {  // Whitespace / controls
    return TEXT_DIR_NEUTRAL;
  }

  // Punctuation — neutral direction (takes the direction of surrounding text).
  if ((cp >= 0x0021U && cp <= 0x002FU) ||  // ! " # $ % & ' ( ) * + , - . /
      (cp >= 0x003AU && cp <= 0x0040U) ||  // : ; < = > ? @
      (cp >= 0x005BU && cp <= 0x0060U) ||  // [ \ ] ^ _ `
      (cp >= 0x007BU && cp <= 0x007EU) ||  // { | } ~
      cp == 0x00A0U ||                     // Non-breaking space
      cp == 0x2026U) {                     // Horizontal ellipsis …
    return TEXT_DIR_NEUTRAL;
  }

  if (cp == 0x200CU || cp == 0x200DU) {  // ZWNJ, ZWJ — format chars, treat as neutral
    return TEXT_DIR_NEUTRAL;
  }

  if ((cp >= 0x0590U && cp <= 0x05FFU) ||  // Hebrew
      (cp >= 0x0600U && cp <= 0x06FFU) ||  // Arabic
      (cp >= 0x0700U && cp <= 0x074FU) ||  // Syriac
      (cp >= 0x0750U && cp <= 0x077FU) ||  // Arabic Supplement
      (cp >= 0x0780U && cp <= 0x07BFU) ||  // Thaana
      (cp >= 0x07C0U && cp <= 0x07FFU) ||  // NKo, etc (partial)
      (cp >= 0x08A0U && cp <= 0x08FFU) ||  // Arabic Extended-A
      (cp >= 0xFB50U && cp <= 0xFDFFU) ||  // Arabic Presentation Forms-A
      (cp >= 0xFE70U && cp <= 0xFEFFU)) {  // Arabic Presentation Forms-B
    return TEXT_DIR_RTL;
  }

  return TEXT_DIR_LTR;
}

static void reverse_range(uint32_t* buf, size_t start, size_t end) {
  while (start + 1U < end) {
    --end;
    const uint32_t tmp = buf[start];
    buf[start] = buf[end];
    buf[end] = tmp;
    ++start;
  }
}

//-------------------------------------------------------------------------------------------------
// Public API.
//-------------------------------------------------------------------------------------------------

enum text_direction_t primary_text_dir(const char* str) {
  if (str == NULL) {
    return TEXT_DIR_LTR;
  }

  // Skip leading neutral direction codepoints (e.g. whitespace) until we find the first strong
  // direction.
  while (*str != 0) {
    const uint32_t cp = utf8_decode(&str);
    const enum text_direction_t dir = classify_codepoint(cp);
    if (dir != TEXT_DIR_NEUTRAL) {
      return dir;
    }
  }

  // Default to LTR.
  return TEXT_DIR_LTR;
}

bool bidi_reorder(const uint32_t* input, size_t len, uint32_t* out) {
  if (input == NULL || out == NULL) {
    return false;
  }
  if (len == 0U) {
    return true;
  }

  // The base direction is given by the first strong character (default LTR). It determines how
  // neutrals that are not surrounded by strong characters of the same direction are resolved.
  enum text_direction_t base = TEXT_DIR_LTR;
  for (size_t i = 0; i < len; ++i) {
    const enum text_direction_t dir = classify_codepoint(input[i]);
    if (dir != TEXT_DIR_NEUTRAL) {
      base = dir;
      break;
    }
  }

  // Resolve the direction of every codepoint. Neutral runs take the direction of the surrounding
  // strong runs when those agree, and the base direction otherwise. This keeps punctuation that
  // follows an RTL word in an LTR string (e.g. the closing parenthesis in "4 GiB (1.7 GiB used)")
  // in place instead of reversing it together with the RTL run.
  unsigned char dirs[len];
  size_t i = 0U;
  while (i < len) {
    const enum text_direction_t dir = classify_codepoint(input[i]);
    if (dir != TEXT_DIR_NEUTRAL) {
      dirs[i++] = (unsigned char)dir;
      continue;
    }

    // Find the neutral run [i, j).
    size_t j = i;
    while (j < len && classify_codepoint(input[j]) == TEXT_DIR_NEUTRAL) {
      ++j;
    }
    const enum text_direction_t prev = (i > 0U) ? (enum text_direction_t)dirs[i - 1U] : base;
    const enum text_direction_t next = (j < len) ? classify_codepoint(input[j]) : base;
    const enum text_direction_t resolved = (prev == next) ? prev : base;
    for (size_t k = i; k < j; ++k) {
      dirs[k] = (unsigned char)resolved;
    }
    i = j;
  }

  // Emit the visual order. Copy the line first so that in-place operation is safe, then reverse
  // runs according to the paragraph direction: in an LTR paragraph only the RTL runs are reversed,
  // while in an RTL paragraph the LTR runs are reversed first and the whole line is reversed last
  // (the Unicode bidi reordering rules for two embedding levels).
  if (out != input) {
    memcpy(out, input, len * sizeof(uint32_t));
  }

  i = 0U;
  while (i < len) {
    const enum text_direction_t run_dir = (base == TEXT_DIR_RTL) ? TEXT_DIR_LTR : TEXT_DIR_RTL;
    if ((enum text_direction_t)dirs[i] != run_dir) {
      ++i;
      continue;
    }

    size_t j = i + 1U;
    while (j < len && (enum text_direction_t)dirs[j] == run_dir) {
      ++j;
    }
    reverse_range(out, i, j);
    i = j;
  }

  if (base == TEXT_DIR_RTL) {
    reverse_range(out, 0U, len);
  }

  return true;
}
