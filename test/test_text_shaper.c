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

#include <minitest.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

// Shorthand for U+0644 + U+0627 = Lam-Alef ligature presentation forms
#define LAM_ALEF_ISO 0xFEFBu
#define LAM_ALEF_FIN 0xFEFCu
#define LAM_ALEF_MADDA_ISO 0xFEF5u
#define LAM_ALEF_MADDA_FIN 0xFEF6u

// Common Arabic/Urdu chars
#define BEH 0x0628u        // ب (D)
#define ALEF 0x0627u       // ا (R)
#define LAM 0x0644u        // ل (D)
#define MEEM 0x0645u       // م (D)
#define SEEN 0x0633u       // س (D)
#define DAL 0x062Fu        // د (R)
#define REH 0x0631u        // ر (R)
#define TEH 0x062Au        // ت (D)
#define KAF 0x0643u        // ك (D)
#define FATHA 0x064Eu      // َ (mark above)
#define TATWEEL 0x0640u    // ـ
#define NOON 0x0646u       // ن (D)
#define WAW 0x0648u        // و (R)
#define PEH 0x067Eu        // پ (D)
#define FARSI_YEH 0x06CCu  // ی (D)
#define KEHEH 0x06A9u      // ک (D)
#define TTEH 0x0679u       // ٹ (D)

#define ZWJ 0x200Du
#define ZWNJ 0x200Cu

// Presentation forms
#define BEH_ISO 0xFE8Fu
#define BEH_INI 0xFE91u
#define BEH_MED 0xFE92u
#define BEH_FIN 0xFE90u
#define ALEF_ISO 0xFE8Du
#define ALEF_FIN 0xFE8Eu
#define SEEN_ISO 0xFEB1u
#define SEEN_INI 0xFEB3u
#define SEEN_MED 0xFEB4u
#define SEEN_FIN 0xFEB2u
#define MEEM_ISO 0xFEE1u
#define MEEM_INI 0xFEE3u
#define MEEM_MED 0xFEE4u
#define MEEM_FIN 0xFEE2u
#define TEH_ISO 0xFE95u
#define TEH_INI 0xFE97u
#define TEH_MED 0xFE98u
#define TEH_FIN 0xFE96u
#define DAL_ISO 0xFEA9u
#define DAL_FIN 0xFEAAu
#define REH_ISO 0xFEADu
#define REH_FIN 0xFEAEu
#define KAF_ISO 0xFED9u
#define KAF_INI 0xFEDBu
#define KAF_MED 0xFEDCu
#define KAF_FIN 0xFEDAu
#define LAM_ISO 0xFEDDu
#define LAM_INI 0xFEDFu
#define LAM_MED 0xFEE0u
#define LAM_FIN 0xFEDEu
#define NOON_ISO 0xFEE5u
#define NOON_INI 0xFEE7u
#define NOON_MED 0xFEE8u
#define NOON_FIN 0xFEE6u
#define WAW_ISO 0xFEEDu
#define WAW_FIN 0xFEEEu
#define PEH_ISO 0xFB56u
#define PEH_INI 0xFB58u
#define PEH_MED 0xFB59u
#define PEH_FIN 0xFB57u
#define FARSI_YEH_ISO 0xFBFCu
#define FARSI_YEH_INI 0xFBFEu
#define FARSI_YEH_MED 0xFBFFu
#define FARSI_YEH_FIN 0xFBFDu
#define KEHEH_ISO 0xFB8Eu
#define KEHEH_INI 0xFB90u
#define KEHEH_MED 0xFB91u
#define KEHEH_FIN 0xFB8Fu
#define TTEH_ISO 0xFB66u
#define TTEH_INI 0xFB68u
#define TTEH_MED 0xFB69u
#define TTEH_FIN 0xFB67u

// Helper: apply shaping and compare
static bool shape_and_check(const uint32_t* input,
                            size_t input_len,
                            const uint32_t* expected,
                            size_t expected_len) {
  uint32_t out[input_len + 8];  // larger buffer for edge cases
  size_t out_len = text_shaper_shape(input, input_len, out);

  if (out_len != expected_len) {
    return false;
  }
  for (size_t i = 0; i < out_len; i++) {
    if (out[i] != expected[i]) {
      return false;
    }
  }
  return true;
}

TEST_MAIN("text shaper") {
  TEST_CASE("can_shape") {
    // Arabic chars are shapeable
    CHECK(text_shaper_can_shape(BEH));
    CHECK(text_shaper_can_shape(ALEF));
    CHECK(text_shaper_can_shape(LAM));

    // Latin chars are not
    CHECK(!text_shaper_can_shape('A'));
    CHECK(!text_shaper_can_shape('z'));

    // Non-char values
    CHECK(!text_shaper_can_shape(0));
    CHECK(!text_shaper_can_shape(0x10FFFFu));

    // ZWJ/ZWNJ are controls that affect shaping
    CHECK(text_shaper_can_shape(ZWJ));
    CHECK(text_shaper_can_shape(ZWNJ));

    // Marks are shapeable (they pass through)
    CHECK(text_shaper_can_shape(FATHA));
  }

  TEST_CASE("pass_through_non_arabic") {
    // Latin text must pass through unchanged.
    uint32_t input[] = {'H', 'e', 'l', 'l', 'o'};
    uint32_t expected[] = {'H', 'e', 'l', 'l', 'o'};
    CHECK(shape_and_check(input, 5, expected, 5));
  }

  TEST_CASE("empty_input") {
    CHECK_EQ_INT((int)text_shaper_shape(NULL, 0, NULL), 0);
  }

  TEST_CASE("isolated_char") {
    // Single BEH → isolated form.
    uint32_t input[] = {BEH};
    uint32_t expected[] = {BEH_ISO};
    CHECK(shape_and_check(input, 1, expected, 1));
  }

  TEST_CASE("dual_joining_char_sequence") {
    // ك + ت + ب = KTB ("he wrote"): initial-medial-final
    uint32_t input[] = {KAF, TEH, BEH};
    uint32_t expected[] = {KAF_INI, TEH_MED, BEH_FIN};
    CHECK(shape_and_check(input, 3, expected, 3));
  }

  TEST_CASE("dual_then_right_joining") {
    // م + د = initial-final.
    uint32_t input[] = {MEEM, DAL};
    uint32_t expected[] = {MEEM_INI, DAL_FIN};
    CHECK(shape_and_check(input, 2, expected, 2));
  }

  TEST_CASE("right_joining_then_dual") {
    // د + م = isolated-isolated (R does not connect forward).
    uint32_t input[] = {DAL, MEEM};
    uint32_t expected[] = {DAL_ISO, MEEM_ISO};
    CHECK(shape_and_check(input, 2, expected, 2));
  }

  TEST_CASE("word_madrasa") {
    // م + د + ر + س + ة = مدرسة
    // MEEM_INI + DAL_FIN + REH_ISO + SEEN_INI + ??? (teh marbuta in final form)
    uint32_t input[] = {MEEM, DAL, REH, SEEN, 0x0629u};
    // MEEM(D): has_right=none, has_left=DAL(R)→yes → INI
    // DAL(R): has_right=MEEM(D)→yes → FIN
    // REH(R): has_right=DAL(R)→not_D → ISO
    // SEEN(D): has_right=REH(R)→not_D; has_left=TEH_MARBUTA(R)→yes → INI
    // TEH_MARBUTA(R): has_right=SEEN(D)→yes → FIN
    uint32_t expected[] = {MEEM_INI, DAL_FIN, REH_ISO, SEEN_INI, 0xFE94u};
    CHECK(shape_and_check(input, 5, expected, 5));
  }

  TEST_CASE("lam_alef_ligature") {
    // ل + ا → Lam-Alef ligature (isolated).
    uint32_t input[] = {LAM, ALEF};
    uint32_t expected[] = {LAM_ALEF_ISO};
    CHECK(shape_and_check(input, 2, expected, 1));

    // م + ل + ا → MEEM initial + Lam-Alef final.
    uint32_t input2[] = {MEEM, LAM, ALEF};
    uint32_t expected2[] = {MEEM_INI, LAM_ALEF_FIN};
    CHECK(shape_and_check(input2, 3, expected2, 2));
  }

  TEST_CASE("lam_alef_with_marks") {
    // ل + FATHA + ا → Lam-Alef ligature + FATHA.
    uint32_t input[] = {LAM, FATHA, ALEF};
    uint32_t expected[] = {LAM_ALEF_ISO, FATHA};
    CHECK(shape_and_check(input, 3, expected, 2));

    // م + FATHA + ل + FATHA + ا → MEEM_INIT + FATHA + Lam-Alef_FIN + FATHA.
    uint32_t input2[] = {MEEM, FATHA, LAM, FATHA, ALEF};
    uint32_t expected2[] = {MEEM_INI, FATHA, LAM_ALEF_FIN, FATHA};
    CHECK(shape_and_check(input2, 5, expected2, 4));
  }

  TEST_CASE("lam_alef_madda") {
    // ل + آ → Lam-Alef Madda ligature.
    uint32_t input[] = {LAM, 0x0622u};
    uint32_t expected[] = {LAM_ALEF_MADDA_ISO};
    CHECK(shape_and_check(input, 2, expected, 1));
  }

  TEST_CASE("zwj_forced_connection") {
    // BEH + ZWJ + BEH → BEH_INI + ZWJ + BEH_FIN (ZWJ overrides context).
    uint32_t input[] = {BEH, ZWJ, BEH};
    uint32_t expected[] = {BEH_INI, ZWJ, BEH_FIN};
    CHECK(shape_and_check(input, 3, expected, 3));
  }

  TEST_CASE("zwnj_prevents_connection") {
    // KAF + ZWNJ + TEH + BEH → KAF_ISO + ZWNJ + TEH_INI + BEH_FIN.
    // Without ZWNJ it would be KAF_INI + TEH_MED + BEH_FIN.
    uint32_t input[] = {KAF, ZWNJ, TEH, BEH};
    uint32_t expected[] = {KAF_ISO, ZWNJ, TEH_INI, BEH_FIN};
    CHECK(shape_and_check(input, 4, expected, 4));
  }

  TEST_CASE("tatweel") {
    // Tatweel (kashida) passes through (all its forms are itself).
    uint32_t input[] = {BEH, TATWEEL, ALEF};
    // BEH(D): has_right=none, has_left=TATWEEL(D) → D ∈ {R,D} → yes → INI
    // TATWEEL(D): has_right=BEH(D) → yes; has_left=ALEF(R) → yes → MED (but tatweel's all forms are
    // 0x0640) Actually TATWEEL's info has isolated=initial=medial=final=0x0640.
    //   D + both → MED → 0x0640
    // ALEF(R): has_right=TATWEEL(D) → yes → FIN
    uint32_t expected[] = {BEH_INI, TATWEEL, ALEF_FIN};
    CHECK(shape_and_check(input, 3, expected, 3));
  }

  TEST_CASE("marks_pass_through") {
    // Single mark passes through unchanged
    uint32_t input[] = {FATHA};
    uint32_t expected[] = {FATHA};
    CHECK(shape_and_check(input, 1, expected, 1));

    // BEH + FATHA → BEH_FIN + FATHA (BEH is isolated, so final doesn't apply)
    // Actually, single BEH → ISO. BEH + FATHA → BEH_ISO + FATHA
    uint32_t input2[] = {BEH, FATHA};
    uint32_t expected2[] = {BEH_ISO, FATHA};
    CHECK(shape_and_check(input2, 2, expected2, 2));
  }

  TEST_CASE("tteh_shaping") {
    // TTEH isolated
    CHECK(shape_and_check((uint32_t[]){TTEH}, 1, (uint32_t[]){TTEH_ISO}, 1));

    // TTEH initial: TTEH + BEH
    CHECK(shape_and_check((uint32_t[]){TTEH, BEH}, 2, (uint32_t[]){TTEH_INI, BEH_FIN}, 2));

    // TTEH medial: BEH + TTEH + BEH
    CHECK(shape_and_check(
        (uint32_t[]){BEH, TTEH, BEH}, 3, (uint32_t[]){BEH_INI, TTEH_MED, BEH_FIN}, 3));

    // TTEH final: BEH + TTEH
    CHECK(shape_and_check((uint32_t[]){BEH, TTEH}, 2, (uint32_t[]){BEH_INI, TTEH_FIN}, 2));
  }

  TEST_CASE("urdu_word_urdu") {
    // اردو (Urdu, the language name)
    // ALEF(R) + REH(R) + DAL(R) + WAW(R): all R → no connections → all isolated
    uint32_t input[] = {ALEF, REH, DAL, WAW};
    uint32_t expected[] = {ALEF_ISO, REH_ISO, DAL_ISO, WAW_ISO};
    CHECK(shape_and_check(input, 4, expected, 4));
  }

  TEST_CASE("urdu_word_taxi") {
    // ٹیکسی (taxi)
    // TTEH(D) + FARSI_YEH(D) + KEHEH(D) + SEEN(D) + FARSI_YEH(D)
    // TTEH_INI + FARSI_YEH_MED + KEHEH_MED + SEEN_MED + FARSI_YEH_FIN
    uint32_t input[] = {TTEH, FARSI_YEH, KEHEH, SEEN, FARSI_YEH};
    uint32_t expected[] = {TTEH_INI, FARSI_YEH_MED, KEHEH_MED, SEEN_MED, FARSI_YEH_FIN};
    CHECK(shape_and_check(input, 5, expected, 5));
  }

  TEST_CASE("urdu_word_pakistan") {
    // پاکستان (Pakistan)
    // PEH(D) + ALEF(R) + KEHEH(D) + SEEN(D) + TEH(D) + ALEF(R) + NOON(D)
    // PEH_INI + ALEF_FIN + KEHEH_INI + SEEN_MED + TEH_MED + ALEF_FIN + NOON_ISO
    uint32_t input[] = {PEH, ALEF, KEHEH, SEEN, TEH, ALEF, NOON};
    uint32_t expected[] = {PEH_INI, ALEF_FIN, KEHEH_INI, SEEN_MED, TEH_MED, ALEF_FIN, NOON_ISO};
    CHECK(shape_and_check(input, 7, expected, 7));
  }
}
