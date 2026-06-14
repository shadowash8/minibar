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

#include "../src/gfx/text_bidi.h"

#include <minitest.h>

// Hebrew codepoints used for RTL test data.
#define ALEF 0x05D0
#define BET 0x05D1
#define GIMEL 0x05D2
#define DALET 0x05D3

TEST_MAIN("text bidi") {
  TEST_CASE("RTL detection") {
    // LTR languages.
    CHECK_EQ_INT(primary_text_dir("Hello"), TEXT_DIR_LTR);
    CHECK_EQ_INT(primary_text_dir("Hola"), TEXT_DIR_LTR);
    CHECK_EQ_INT(primary_text_dir("こんにちは"), TEXT_DIR_LTR);

    // RTL languages.
    CHECK_EQ_INT(primary_text_dir("مرحبا"), TEXT_DIR_RTL);
    CHECK_EQ_INT(primary_text_dir("שלום"), TEXT_DIR_RTL);

    // Whitespace before RTL text must not confuse detection.
    CHECK_EQ_INT(primary_text_dir("  مرحبا"), TEXT_DIR_RTL);
    CHECK_EQ_INT(primary_text_dir("\tשלום"), TEXT_DIR_RTL);

    // NULL and empty input must return TEXT_DIR_LTR.
    CHECK_EQ_INT(primary_text_dir(NULL), TEXT_DIR_LTR);
    CHECK_EQ_INT(primary_text_dir(""), TEXT_DIR_LTR);
    CHECK_EQ_INT(primary_text_dir("  "), TEXT_DIR_LTR);
  }

  TEST_CASE("bidi_reorder") {
    // Pure LTR: runs forward, no reversal.
    {
      const uint32_t input[] = {'A', 'B', 'C'};
      const uint32_t expected[] = {'A', 'B', 'C'};
      uint32_t output[3] = {0};
      CHECK_EQ_BOOL(bidi_reorder(input, 3, output), true);
      CHECK_EQ_BUF(output, expected);
    }

    // Pure RTL: RTL segment reversed.
    {
      const uint32_t input[] = {ALEF, BET, GIMEL};
      const uint32_t expected[] = {GIMEL, BET, ALEF};
      uint32_t output[3] = {0};
      CHECK_EQ_BOOL(bidi_reorder(input, 3, output), true);
      CHECK_EQ_BUF(output, expected);
    }

    // Mixed LTR then RTL: RTL segment reversed.
    {
      const uint32_t input[] = {'A', 'B', ALEF, BET};
      const uint32_t expected[] = {'A', 'B', BET, ALEF};
      uint32_t output[4] = {0};
      CHECK_EQ_BOOL(bidi_reorder(input, 4, output), true);
      CHECK_EQ_BUF(output, expected);
    }

    // Mixed RTL then LTR: RTL segment reversed, LTR kept.
    {
      const uint32_t input[] = {ALEF, BET, 'A', 'B'};
      const uint32_t expected[] = {BET, ALEF, 'A', 'B'};
      uint32_t output[4] = {0};
      CHECK_EQ_BOOL(bidi_reorder(input, 4, output), true);
      CHECK_EQ_BUF(output, expected);
    }

    // Neutrals at start resolved by following RTL strong (no previous run).
    {
      const uint32_t input[] = {' ', ' ', ALEF, BET};
      const uint32_t expected[] = {' ', ' ', BET, ALEF};
      uint32_t output[4] = {0};
      CHECK_EQ_BOOL(bidi_reorder(input, 4, output), true);
      CHECK_EQ_BUF(output, expected);
    }

    // Neutral-only input in LTR base direction: resolved to base dir.
    {
      const uint32_t input[] = {' ', ' ', '\t'};
      const uint32_t expected[] = {' ', ' ', '\t'};
      uint32_t output[3] = {0};
      CHECK_EQ_BOOL(bidi_reorder(input, 3, output), true);
      CHECK_EQ_BUF(output, expected);
    }

    // Alternating LTR/RTL/LTR: RTL segment reversed in place.
    {
      const uint32_t input[] = {'A', ALEF, BET, 'B'};
      const uint32_t expected[] = {'A', BET, ALEF, 'B'};
      uint32_t output[4] = {0};
      CHECK_EQ_BOOL(bidi_reorder(input, 4, output), true);
      CHECK_EQ_BUF(output, expected);
    }

    // In place operation works for mixed LTR/RTL content: odd RTL length.
    {
      uint32_t input[] = {'A', ALEF, BET, GIMEL, 'B'};
      const uint32_t expected[] = {'A', GIMEL, BET, ALEF, 'B'};
      CHECK_EQ_BOOL(bidi_reorder(input, 5, input), true);
      CHECK_EQ_BUF(input, expected);
    }

    // In place operation works for mixed LTR/RTL content: even RTL length.
    {
      uint32_t input[] = {'A', ALEF, BET, GIMEL, DALET, 'B'};
      const uint32_t expected[] = {'A', DALET, GIMEL, BET, ALEF, 'B'};
      CHECK_EQ_BOOL(bidi_reorder(input, 6, input), true);
      CHECK_EQ_BUF(input, expected);
    }

    // NULL input and NULL output all return false.
    {
      uint32_t dummy[1] = {0};
      CHECK_EQ_BOOL(bidi_reorder(NULL, 0, dummy), false);
      CHECK_EQ_BOOL(bidi_reorder(NULL, 3, dummy), false);
      {
        const uint32_t input[] = {'A', 'B', 'C'};
        CHECK_EQ_BOOL(bidi_reorder(input, 3, NULL), false);
      }
    }
  }
}
