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

#include "text_bidi.h"

#include <string.h>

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

//-------------------------------------------------------------------------------------------------
// Public API.
//-------------------------------------------------------------------------------------------------

uint32_t utf8_decode(const char** s) {
  if (s == NULL || *s == NULL) {
    return 0U;
  }

  // For bad UTF-8 sequences, return Replacement Character "�".
  static const uint32_t REPLACEMENT_CHAR = 0xFFFDU;

  uint8_t c0 = (uint8_t)(*s)[0];

  if (c0 < 0x80U) {
    *s += 1;
    return c0;
  }

  if (c0 < 0xC0U) {
    *s += 1;
    return REPLACEMENT_CHAR;
  }

  if (c0 < 0xE0U) {
    if (((uint8_t)(*s)[1] & 0xC0U) != 0x80U) {
      *s += 1;
      return REPLACEMENT_CHAR;
    }
    uint32_t cp = ((uint32_t)(c0 & 0x1FU) << 6) | (uint32_t)((unsigned char)(*s)[1] & 0x3FU);
    *s += 2;
    return cp;
  }

  if (c0 < 0xF0U) {
    if (((uint8_t)(*s)[1] & 0xC0U) != 0x80U || ((uint8_t)(*s)[2] & 0xC0U) != 0x80U) {
      *s += 1;
      return REPLACEMENT_CHAR;
    }
    uint32_t cp = ((uint32_t)(c0 & 0x0FU) << 12) |
                  ((uint32_t)((unsigned char)(*s)[1] & 0x3FU) << 6) |
                  (uint32_t)((unsigned char)(*s)[2] & 0x3FU);
    *s += 3;
    return cp;
  }

  if (c0 < 0xF8U) {
    if (((uint8_t)(*s)[1] & 0xC0U) != 0x80U || ((uint8_t)(*s)[2] & 0xC0U) != 0x80U ||
        ((uint8_t)(*s)[3] & 0xC0U) != 0x80U) {
      *s += 1;
      return REPLACEMENT_CHAR;
    }
    uint32_t cp = ((uint32_t)(c0 & 0x07U) << 18) |
                  ((uint32_t)((unsigned char)(*s)[1] & 0x3FU) << 12) |
                  ((uint32_t)((unsigned char)(*s)[2] & 0x3FU) << 6) |
                  (uint32_t)((unsigned char)(*s)[3] & 0x3FU);
    *s += 4;
    return cp;
  }

  *s += 1;
  return REPLACEMENT_CHAR;
}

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

  // Walk over all the LTR/RTL/Neutral runs, and emit an output in LTR rendering order.
  // Adjacent neutral and strong characters of the same resolved direction are merged into a
  // single run so that RTL text and its trailing/leading punctuation is reversed as one block.
  size_t in_pos = 0U;
  bool have_prev = false;
  enum text_direction_t prev_dir = TEXT_DIR_LTR;
  while (in_pos < len) {
    size_t run_start = in_pos;
    enum text_direction_t dir;

    // Resolve the direction for the start of this run.
    if (classify_codepoint(input[in_pos]) == TEXT_DIR_NEUTRAL) {
      // Leading neutral(s) — resolve by context.
      if (have_prev) {
        dir = prev_dir;
      } else {
        size_t la = in_pos;
        while (la < len && classify_codepoint(input[la]) == TEXT_DIR_NEUTRAL) {
          ++la;
        }
        dir = (la < len) ? classify_codepoint(input[la]) : TEXT_DIR_LTR;
      }
    } else {
      dir = classify_codepoint(input[in_pos]);
    }

    // Consume all characters belonging to this resolved-direction run:
    // strong chars matching |dir|, plus any neutrals (they take the run's direction).
    ++in_pos;
    while (in_pos < len) {
      enum text_direction_t cdir = classify_codepoint(input[in_pos]);
      if (cdir == TEXT_DIR_NEUTRAL || cdir == dir) {
        ++in_pos;
      } else {
        break;
      }
    }

    // Copy the run in the detected order.
    if (dir == TEXT_DIR_LTR) {
      // Forward copy (LTR).
      for (size_t k = run_start; k < in_pos; ++k) {
        out[k] = input[k];
      }
    } else {
      // Reverse copy (RTL).
      // Note: This convoluted solution also works with in place operation.
      size_t run_len = in_pos - run_start;
      size_t half_run_len = run_len / 2U;
      size_t left = run_start;
      size_t right = run_start + run_len - 1;
      for (size_t k = 0; k < half_run_len; ++k) {
        uint32_t c1 = input[left + k];
        uint32_t c2 = input[right - k];
        out[left + k] = c2;
        out[right - k] = c1;
      }
      if ((run_len & 1U) != 0U) {
        out[run_start + half_run_len] = input[run_start + half_run_len];
      }
    }

    prev_dir = dir;
    have_prev = true;
  }

  return true;
}
