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

#include <text/text_shaper.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include <text/text_shaper_luts.h>

#define LOG_MODULE "image"
#define LOG_ENABLE_DBG 0
#include <base/log.h>

#define ZWJ 0x200Du
#define ZWNJ 0x200Cu

//-------------------------------------------------------------------------------------------------
// Table-lookup helpers.
//-------------------------------------------------------------------------------------------------

static inline const struct text_shaper_char_info* find_char(uint32_t cp) {
  int lo = 0;
  int hi = (int)TEXT_SHAPER_CHARS_COUNT - 1;
  while (lo <= hi) {
    int mid = lo + ((hi - lo) / 2);
    uint32_t mc = text_shaper_chars[mid].codepoint;
    if (mc < cp) {
      lo = mid + 1;
    } else if (mc > cp) {
      hi = mid - 1;
    } else {
      return &text_shaper_chars[mid];
    }
  }
  return NULL;
}

static inline const struct text_shaper_mark* find_mark(uint32_t cp) {
  int lo = 0;
  int hi = (int)TEXT_SHAPER_MARKS_COUNT - 1;
  while (lo <= hi) {
    int mid = lo + ((hi - lo) / 2);
    uint32_t mc = text_shaper_marks[mid].codepoint;
    if (mc < cp) {
      lo = mid + 1;
    } else if (mc > cp) {
      hi = mid - 1;
    } else {
      return &text_shaper_marks[mid];
    }
  }
  return NULL;
}

//-------------------------------------------------------------------------------------------------
// Public API.
//-------------------------------------------------------------------------------------------------

bool text_shaper_can_shape(uint32_t cp) {
  if (cp == ZWJ || cp == ZWNJ) {
    return true;
  }
  return find_char(cp) != NULL || find_mark(cp) != NULL;
}

size_t text_shaper_shape(const uint32_t* input, size_t len, uint32_t* out) {
  if (len == 0) {
    return 0;
  }

  // ---- Pass 1: annotate the input buffer -----------------------------------
  struct slot {
    uint32_t cp;
    const struct text_shaper_char_info* info;
    bool is_mark;
    bool is_control;  // ZWJ or ZWNJ
    bool merged;      // consumed by a ligature
  };

  struct slot slot[len];
  for (size_t i = 0; i < len; i++) {
    uint32_t cp = input[i];
    slot[i].cp = cp;
    slot[i].is_control = (cp == ZWJ || cp == ZWNJ);
    slot[i].is_mark = false;
    slot[i].merged = false;

    if (slot[i].is_control) {
      slot[i].info = NULL;
      continue;
    }

    slot[i].is_mark = (find_mark(cp) != NULL);
    if (slot[i].is_mark) {
      slot[i].info = NULL;
    } else {
      slot[i].info = find_char(cp);
    }
  }

  // ---- Pass 2: Lam-Alef ligature merging ------------------------------------
  for (size_t i = 0; i + 1 < len; i++) {
    if (slot[i].merged || slot[i].cp != 0x0644u) {
      continue;
    }

    // Scan forward past merged/marks/controls to find the Alef
    size_t j = i + 1;
    while (j < len && (slot[j].merged || slot[j].is_mark || slot[j].is_control)) {
      j++;
    }
    if (j >= len) {
      continue;
    }

    uint32_t alef = slot[j].cp;
    uint32_t lig_iso = 0;
    uint32_t lig_fin = 0;
    if (alef == 0x0622u) {
      lig_iso = 0xFEF5u;
      lig_fin = 0xFEF6u;
    } else if (alef == 0x0623u) {
      lig_iso = 0xFEF7u;
      lig_fin = 0xFEF8u;
    } else if (alef == 0x0625u) {
      lig_iso = 0xFEF9u;
      lig_fin = 0xFEFAu;
    } else if (alef == 0x0627u) {
      lig_iso = 0xFEFBu;
      lig_fin = 0xFEFCu;
    } else {
      continue;  // not an Alef variant
    }

    // Determine right context for the ligature: was the previous visible char D?
    bool has_right = false;
    for (size_t k = i; k > 0; k--) {
      if (slot[k - 1].is_mark) {
        continue;
      }
      if (slot[k - 1].is_control || slot[k - 1].merged) {
        break;
      }
      const struct text_shaper_char_info* p = slot[k - 1].info;
      if (p && p->joining == TEXT_SHAPER_JOINING_D) {
        has_right = true;
      }
      break;
    }

    slot[i].cp = has_right ? lig_fin : lig_iso;
    slot[i].info = find_char(slot[i].cp);
    slot[j].merged = true;
  }

  // ---- Pass 3: shape each slot to the right presentation form --------------
  size_t out_len = 0;
  for (size_t i = 0; i < len; i++) {
    if (slot[i].merged) {
      continue;
    }

    uint32_t cp = slot[i].cp;

    // ZWJ / ZWNJ pass through
    if (slot[i].is_control) {
      out[out_len++] = cp;
      continue;
    }

    // Marks pass through unchanged
    if (slot[i].is_mark) {
      out[out_len++] = cp;
      continue;
    }

    const struct text_shaper_char_info* info = slot[i].info;
    if (!info) {
      out[out_len++] = cp;
      continue;
    }

    // Transparent / non-joining characters
    if (info->joining == TEXT_SHAPER_JOINING_U || info->joining == TEXT_SHAPER_JOINING_T) {
      out[out_len++] = cp;
      continue;
    }

    // ---- Determine context --------------------------------------------------
    bool has_right = false;
    bool has_left = false;

    // Scan left for the nearest visible character or ZWJ/ZWNJ override
    for (size_t k = i; k > 0; k--) {
      if (slot[k - 1].is_mark) {
        continue;
      }
      if (slot[k - 1].is_control) {
        if (slot[k - 1].cp == ZWJ) {
          has_right = true;
        } else if (slot[k - 1].cp == ZWNJ) {
          has_right = false;
        }
        break;
      }
      if (!slot[k - 1].merged) {
        const struct text_shaper_char_info* p = slot[k - 1].info;
        if (p && p->joining == TEXT_SHAPER_JOINING_D) {
          has_right = true;
        }
        break;
      }
    }

    // Scan right for the nearest visible character or ZWJ/ZWNJ override
    for (size_t k = i + 1; k < len; k++) {
      if (slot[k].is_mark) {
        continue;
      }
      if (slot[k].is_control) {
        if (slot[k].cp == ZWJ) {
          has_left = true;
        } else if (slot[k].cp == ZWNJ) {
          has_left = false;
        }
        break;
      }
      if (!slot[k].merged) {
        const struct text_shaper_char_info* n = slot[k].info;
        if (n && (n->joining == TEXT_SHAPER_JOINING_R || n->joining == TEXT_SHAPER_JOINING_D)) {
          has_left = true;
        }
        break;
      }
    }

    // ---- Select presentation form -------------------------------------------
    uint32_t out_cp = cp;
    if (info->joining == TEXT_SHAPER_JOINING_D) {
      if (has_right && has_left) {
        if (info->medial) {
          out_cp = info->medial;
        } else if (info->final) {
          out_cp = info->final;
        } else {
          out_cp = info->isolated;
        }
      } else if (has_right) {
        out_cp = info->final ? info->final : info->isolated;
      } else if (has_left) {
        out_cp = info->initial ? info->initial : info->isolated;
      } else {
        out_cp = info->isolated ? info->isolated : cp;
      }
    } else if (info->joining == TEXT_SHAPER_JOINING_R) {
      if (has_right) {
        out_cp = info->final ? info->final : info->isolated;
      } else {
        out_cp = info->isolated ? info->isolated : cp;
      }
    }

    out[out_len++] = out_cp ? out_cp : cp;
  }

  return out_len;
}
