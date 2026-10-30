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

#ifndef MINIBAR_GFX_TEXT_SHAPER_H_
#define MINIBAR_GFX_TEXT_SHAPER_H_

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/// @brief Shape text into Unicode presentation forms.
///
/// Transforms a sequence of logical-order Arabic/... codepoints into presentation form codepoints
/// (isolated/initial/medial/final) suitable for direct rendering with FreeType. Lam-Alef ligatures,
/// ZWJ/ZWNJ overrides, and diacritic passing are handled.
///
/// @param input UTF-32 codepoints in logical order (the input string).
/// @param len Number of codepoints in @p input.
/// @param out Output buffer (must be >= @p len). May alias @p input.
/// @return Number of presentation-form codepoints written to @p out.
size_t text_shaper_shape(const uint32_t* input, size_t len, uint32_t* out);

/// @brief Check whether a codepoint would be shaped by text_shaper_shape().
/// @param cp Unicode codepoint.
/// @return true if @p cp is in an Arabic shaping-relevant range.
bool text_shaper_can_shape(uint32_t cp);

#endif  // MINIBAR_GFX_TEXT_SHAPER_H_
