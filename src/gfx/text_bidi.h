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

#ifndef MINIBAR_GFX_TEXT_BIDI_H_
#define MINIBAR_GFX_TEXT_BIDI_H_

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/// @brief Text direction for rendering.
enum text_direction_t {
  TEXT_DIR_LTR,      ///< Left-to-right (e.g. Latin, CJK).
  TEXT_DIR_RTL,      ///< Right-to-left (e.g. Arabic, Hebrew).
  TEXT_DIR_NEUTRAL,  ///< Neutral direction (e.g. whitespace).
};

/// @brief Decode a single Unicode codepoint from a UTF-8 string.
/// @param[in,out] str Pointer to the string (updated to point at the start of the next codepoint).
/// @returns the Unicode codepoint as a 32-bit integer.
uint32_t utf8_decode(const char** str);

/// @brief Determine the primary text direction of a string (LTR or RTL).
///
/// The primary text direction is mainly used for determining if a string should be rendered
/// left-adjusted or right-adujsted.
///
/// @param str The string to check.
/// @returns the primary text direction.
enum text_direction_t primary_text_dir(const char* str);

/// @brief Reorder codepoints in a string according to bidi rules.
///
/// Transforms a sequence of logical-order codepoints into an order suitable for rendering in
/// LTR order.
///
/// @param input UTF-32 codepoints in logical order (the input string).
/// @param len Number of codepoints in @p input.
/// @param out Output buffer (must be >= @p len). May alias @p input.
/// @returns true on success, at which point @p out contains @p len codepoints.
bool bidi_reorder(const uint32_t* input, size_t len, uint32_t* out);

#endif  // MINIBAR_GFX_TEXT_BIDI_H_
