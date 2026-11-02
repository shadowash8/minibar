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

//-------------------------------------------------------------------------------------------------
// gen_shape_lut — Unicode data-driven text shaping LUT generator.
//
// Derives joining types, presentation forms, ligatures, and diacritic categories
// from UnicodeData.txt and ArabicShaping.txt.
//
// Run:  gen_shape_lut <output.h> --unicode-data <path> --arabic-shaping <path> [options]
//
// Options:
//   --unicode-data <path>     Path to UnicodeData.txt (required)
//   --arabic-shaping <path>   Path to ArabicShaping.txt (required)
//   --range <start>-<end>     Limit to codepoints in this range (repeatable)
//-------------------------------------------------------------------------------------------------

#define _POSIX_C_SOURCE 200809L
#define _DEFAULT_SOURCE

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

//-------------------------------------------------------------------------------------------------
// Unicode property enums (match LUT header).
//-------------------------------------------------------------------------------------------------

enum { JT_U = 0, JT_R = 1, JT_D = 2, JT_T = 3 };
enum { MC_NONE = 0, MC_ABOVE = 1, MC_BELOW = 2 };

//-------------------------------------------------------------------------------------------------
// Joining-type map (from ArabicShaping.txt).
//-------------------------------------------------------------------------------------------------

typedef struct {
  uint32_t cp;
  uint8_t joining;
} jt_entry_t;

static jt_entry_t* jt_map = NULL;
static size_t njt = 0, jt_cap = 0;

static int jt_cmp(const void* a, const void* b) {
  uint32_t ka = ((const jt_entry_t*)a)->cp;
  uint32_t kb = ((const jt_entry_t*)b)->cp;
  return (ka < kb) ? -1 : (ka > kb) ? 1 : 0;
}

static uint8_t lookup_joining(uint32_t cp) {
  jt_entry_t key = {cp, 0};
  jt_entry_t* found = bsearch(&key, jt_map, njt, sizeof(*jt_map), jt_cmp);
  return found ? found->joining : JT_U;
}

//-------------------------------------------------------------------------------------------------
// Presentation-form data (from UnicodeData.txt decomposition mappings).
//-------------------------------------------------------------------------------------------------

typedef struct {
  uint32_t isolated;
  uint32_t initial;
  uint32_t medial;
  uint32_t final;
} pres_entry_t;

static uint32_t* pres_bases = NULL;
static pres_entry_t* pres_forms = NULL;
static size_t npres = 0;

//-------------------------------------------------------------------------------------------------
// Lam-Alef ligature data (2-cp presentation forms where first base is LAM 0x0644).
//-------------------------------------------------------------------------------------------------

typedef struct {
  uint32_t cp;
  uint32_t left;
  uint32_t right;
  bool is_isolated;
} la_form_t;

static la_form_t* la_forms = NULL;
static size_t nla = 0, la_cap = 0;

//-------------------------------------------------------------------------------------------------
// Output data (chars, ligatures, marks), built from the above.
//-------------------------------------------------------------------------------------------------

typedef struct {
  uint32_t cp;
  uint32_t isolated;
  uint32_t initial;
  uint32_t medial;
  uint32_t final;
  uint8_t joining;
} char_entry_t;

static char_entry_t* chars = NULL;
static size_t nchars = 0, chars_cap = 0;

typedef struct {
  uint32_t left;
  uint32_t right;
  uint32_t isolated;
  uint32_t final;
} lig_entry_t;

static lig_entry_t* ligs = NULL;
static size_t nligs = 0, ligs_cap = 0;

typedef struct {
  uint32_t cp;
  uint8_t category;
} mark_entry_t;

static mark_entry_t* marks = NULL;
static size_t nmarks = 0, marks_cap = 0;

//-------------------------------------------------------------------------------------------------
// Range filter.
//-------------------------------------------------------------------------------------------------

typedef struct {
  uint32_t lo, hi;
} range_t;
static range_t* ranges = NULL;
static size_t nranges = 0, ranges_cap = 0;

//-------------------------------------------------------------------------------------------------
// Helpers.
//-------------------------------------------------------------------------------------------------

static bool parse_cp(const char* s, uint32_t* cp) {
  char* end = NULL;
  *cp = (uint32_t)strtoul(s, &end, 16);
  return end != s && *end <= ' ';
}

static void* xrealloc(void* ptr, size_t sz) {
  void* p = realloc(ptr, sz);
  if (!p && sz) {
    fprintf(stderr, "Error: out of memory\n");
    exit(1);
  }
  return p;
}

#define APPEND(arr, cnt, cap, val)                     \
  do {                                                 \
    if ((cnt) >= (cap)) {                              \
      (cap) = (cap) ? (cap) * 2 : 256;                 \
      (arr) = xrealloc((arr), (cap) * sizeof(*(arr))); \
    }                                                  \
    (arr)[(cnt)++] = (val);                            \
  } while (0)

//-------------------------------------------------------------------------------------------------
// ArabicShaping.txt parser.
//-------------------------------------------------------------------------------------------------

static void parse_arabic_shaping(const char* path) {
  FILE* f = fopen(path, "r");
  if (!f) {
    fprintf(stderr, "Error: cannot open %s\n", path);
    exit(1);
  }

  char line[256];
  while (fgets(line, sizeof(line), f)) {
    // Lines: "XXXX; NAME; TYPE; ..."
    if (line[0] == '#' || line[0] == '\n' || line[0] == '\r') {
      continue;
    }
    char* semi1 = strchr(line, ';');
    if (!semi1) {
      continue;
    }
    *semi1 = 0;
    uint32_t cp;
    if (!parse_cp(line, &cp)) {
      continue;
    }

    char* semi2 = strchr(semi1 + 1, ';');
    if (!semi2) {
      continue;
    }
    char* semi3 = strchr(semi2 + 1, ';');
    if (!semi3) {
      continue;
    }
    semi2++;  // skip first semicolon
    *semi3 = 0;

    // trim whitespace from type
    char* type = semi2;
    while (*type == ' ') {
      type++;
    }
    char* end = type + strlen(type);
    while (end > type && (end[-1] == ' ' || end[-1] == '\t')) {
      end--;
    }
    *end = 0;

    uint8_t jt;
    if (strcmp(type, "R") == 0) {
      jt = JT_R;
    } else if (strcmp(type, "D") == 0) {
      jt = JT_D;
    } else if (strcmp(type, "U") == 0) {
      jt = JT_U;
    } else if (strcmp(type, "T") == 0) {
      jt = JT_T;
    } else if (strcmp(type, "L") == 0) {
      jt = JT_U;  // Left-joining → treat as U
    } else {
      continue;  // C (cursive) or other → skip, not standard Arabic
    }

    APPEND(jt_map, njt, jt_cap, ((jt_entry_t){cp, jt}));
  }

  fclose(f);

  // Sort for bsearch.
  if (njt > 0) {
    qsort(jt_map, njt, sizeof(*jt_map), jt_cmp);
  }
}

//-------------------------------------------------------------------------------------------------
// UnicodeData.txt parser.
//-------------------------------------------------------------------------------------------------

static bool is_arabic_block(uint32_t cp) {
  return (cp >= 0x0600 && cp <= 0x06FF) || (cp >= 0x0750 && cp <= 0x077F) ||
         (cp >= 0x08A0 && cp <= 0x08FF) || (cp >= 0xFB50 && cp <= 0xFDFF) ||
         (cp >= 0xFE70 && cp <= 0xFEFF);
}

static bool in_any_range(uint32_t cp) {
  if (nranges == 0) {
    return is_arabic_block(cp);
  }
  for (size_t i = 0; i < nranges; i++) {
    if (cp >= ranges[i].lo && cp <= ranges[i].hi) {
      return true;
    }
  }
  return false;
}

static bool is_alef_variant(uint32_t cp) {
  return cp == 0x0622 || cp == 0x0623 || cp == 0x0625 || cp == 0x0627;
}

static bool in_mark_range(uint32_t cp) {
  if (nranges > 0) {
    for (size_t i = 0; i < nranges; i++) {
      if (cp >= ranges[i].lo && cp <= ranges[i].hi) {
        return true;
      }
    }
    return false;
  }
  return (cp >= 0x0600 && cp <= 0x06FF) || (cp >= 0x0750 && cp <= 0x077F) ||
         (cp >= 0x08A0 && cp <= 0x08FF);
}

static void handle_decomposition(uint32_t form_cp,
                                 const char* dec_type,
                                 const uint32_t* bases,
                                 int nbases) {
  if (nbases == 1) {
    uint32_t base = bases[0];
    // Only include if the base char is in an Arabic block or a user range.
    if (!in_any_range(base)) {
      return;
    }

    size_t i;
    for (i = 0; i < npres; i++) {
      if (pres_bases[i] == base) {
        break;
      }
    }
    if (i == npres) {
      pres_bases = xrealloc(pres_bases, (npres + 1) * sizeof(*pres_bases));
      pres_forms = xrealloc(pres_forms, (npres + 1) * sizeof(*pres_forms));
      pres_bases[npres] = base;
      pres_forms[npres] = (pres_entry_t){0, 0, 0, 0};
      npres++;
    }
    if (strcmp(dec_type, "isolated") == 0) {
      pres_forms[i].isolated = form_cp;
    } else if (strcmp(dec_type, "final") == 0) {
      pres_forms[i].final = form_cp;
    } else if (strcmp(dec_type, "initial") == 0) {
      pres_forms[i].initial = form_cp;
    } else if (strcmp(dec_type, "medial") == 0) {
      pres_forms[i].medial = form_cp;
    }
  } else if (nbases >= 2 && bases[0] == 0x0644u && is_alef_variant(bases[1])) {
    APPEND(la_forms,
           nla,
           la_cap,
           ((la_form_t){form_cp, bases[0], bases[1], strcmp(dec_type, "isolated") == 0}));
  }
}

static void parse_unicode_data(const char* path) {
  FILE* f = fopen(path, "r");
  if (!f) {
    fprintf(stderr, "Error: cannot open %s\n", path);
    exit(1);
  }

  char line[4096];
  while (fgets(line, sizeof(line), f)) {
    size_t len = strlen(line);
    while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r')) {
      line[--len] = 0;
    }
    if (len == 0) {
      continue;
    }

    char* fields[15];
    int nfields = 0;
    char* tok = line;
    while (nfields < 15) {
      char* semi = strchr(tok, ';');
      if (semi) {
        *semi = 0;
        fields[nfields++] = tok;
        tok = semi + 1;
      } else {
        fields[nfields++] = tok;
        break;
      }
    }
    if (nfields < 6) {
      continue;
    }

    uint32_t cp;
    if (!parse_cp(fields[0], &cp)) {
      continue;
    }

    // Build marks from General Category (field 2) and Combining Class (field 3).
    if (nfields >= 4 && in_mark_range(cp)) {
      const char* gc = fields[2];
      if (strcmp(gc, "Mn") == 0 || strcmp(gc, "Me") == 0 || strcmp(gc, "Cf") == 0) {
        int ccc_val = atoi(fields[3]);
        uint8_t cat = (ccc_val == 220) ? MC_BELOW : MC_ABOVE;
        APPEND(marks, nmarks, marks_cap, ((mark_entry_t){cp, cat}));
      }
    }

    char* decomp = fields[5];
    if (decomp[0] != '<') {
      continue;
    }

    char* close = strchr(decomp, '>');
    if (!close) {
      continue;
    }
    *close = 0;
    const char* dec_type = decomp + 1;
    const char* mapping = close + 1;
    while (*mapping == ' ') {
      mapping++;
    }
    if (*mapping == 0) {
      continue;
    }

    uint32_t bases[8];
    int nbases = 0;
    const char* p = mapping;
    while (*p) {
      while (*p == ' ') {
        p++;
      }
      if (*p == 0) {
        break;
      }
      uint32_t bcp;
      if (parse_cp(p, &bcp) && nbases < 8) {
        bases[nbases++] = bcp;
      }
      while (*p && *p != ' ') {
        p++;
      }
    }

    if (nbases > 0) {
      handle_decomposition(cp, dec_type, bases, nbases);
    }
  }

  fclose(f);
}

//-------------------------------------------------------------------------------------------------
// CHARS builder.
//-------------------------------------------------------------------------------------------------

typedef struct {
  uint32_t base;
  pres_entry_t form;
} pres_pair_t;

static int pres_pair_cmp(const void* a, const void* b) {
  uint32_t ka = ((const pres_pair_t*)a)->base;
  uint32_t kb = ((const pres_pair_t*)b)->base;
  return (ka < kb) ? -1 : (ka > kb) ? 1 : 0;
}

static void add_char(uint32_t cp,
                     uint32_t iso,
                     uint32_t ini,
                     uint32_t med,
                     uint32_t fin,
                     uint8_t joining) {
  APPEND(chars, nchars, chars_cap, ((char_entry_t){cp, iso, ini, med, fin, joining}));
}

static void build_chars(void) {
  // Sort pres_forms by base.
  if (npres > 0) {
    pres_pair_t* pairs = xrealloc(NULL, npres * sizeof(pres_pair_t));
    for (size_t i = 0; i < npres; i++) {
      pairs[i].base = pres_bases[i];
      pairs[i].form = pres_forms[i];
    }
    qsort(pairs, npres, sizeof(pres_pair_t), pres_pair_cmp);
    for (size_t i = 0; i < npres; i++) {
      pres_bases[i] = pairs[i].base;
      pres_forms[i] = pairs[i].form;
    }
    free(pairs);
  }

  // Add standard chars from pres_forms.
  for (size_t i = 0; i < npres; i++) {
    uint32_t base = pres_bases[i];
    pres_entry_t* pf = &pres_forms[i];

    // Determine joining type: use ArabicShaping.txt if available, else derive.
    uint8_t jt = lookup_joining(base);
    if (jt == JT_U) {
      // Derive from existing presentation forms.
      if (pf->initial || pf->medial) {
        jt = JT_D;
      } else if (pf->final) {
        jt = JT_R;
      } else {
        jt = JT_U;
      }
    }

    add_char(base, pf->isolated, pf->initial, pf->medial, pf->final, jt);
  }

  // Add Tatweel (0x0640) — all 4 forms are itself.
  {
    size_t i;
    for (i = 0; i < npres; i++) {
      if (pres_bases[i] == 0x0640u) {
        break;
      }
    }
    if (i == npres) {
      uint8_t jt = lookup_joining(0x0640);
      if (jt == JT_U) {
        jt = JT_D;
      }
      add_char(0x0640, 0x0640, 0x0640, 0x0640, 0x0640, jt);
    }
  }

  // Add characters with JT_R or JT_D from ArabicShaping.txt that have NO
  // presentation forms but are in range.  These use self-referential forms
  // so the shaper can identify their joining type for context.
  static const range_t DEF_RANGES[] = {
      {0x0600, 0x06FF},
      {0x0750, 0x077F},
      {0x08A0, 0x08FF},
      {0xFB50, 0xFDFF},
      {0xFE70, 0xFEFF},
  };
  size_t scan_n = nranges > 0 ? nranges : sizeof(DEF_RANGES) / sizeof(DEF_RANGES[0]);
  const range_t* scan_r = nranges > 0 ? ranges : DEF_RANGES;

  for (size_t ri = 0; ri < scan_n; ri++) {
    for (uint32_t cp = scan_r[ri].lo; cp <= scan_r[ri].hi; cp++) {
      // Skip if already added.
      size_t j;
      for (j = 0; j < nchars; j++) {
        if (chars[j].cp == cp) {
          break;
        }
      }
      if (j < nchars) {
        continue;
      }

      uint8_t jt = lookup_joining(cp);
      if (jt == JT_D) {
        add_char(cp, cp, cp, cp, cp, JT_D);
      } else if (jt == JT_R) {
        add_char(cp, cp, 0, 0, cp, JT_R);
      }
    }
  }

  // Add Lam-Alef ligature forms to CHARS (JT_R, with isolated/final pair).
  for (size_t i = 0; i < nla; i++) {
    if (!la_forms[i].is_isolated) {
      continue;
    }
    for (size_t j = i + 1; j < nla; j++) {
      if (la_forms[j].left == la_forms[i].left && la_forms[j].right == la_forms[i].right) {
        if (!la_forms[j].is_isolated) {
          uint32_t iso_cp = la_forms[i].cp;
          uint32_t fin_cp = la_forms[j].cp;
          add_char(iso_cp, iso_cp, 0, 0, fin_cp, JT_R);
          add_char(fin_cp, iso_cp, 0, 0, fin_cp, JT_R);
          break;
        }
      }
    }
  }
}

//-------------------------------------------------------------------------------------------------
// LIGATURES builder.
//-------------------------------------------------------------------------------------------------

static void build_ligatures(void) {
  for (size_t i = 0; i < nla; i++) {
    if (!la_forms[i].is_isolated) {
      continue;
    }
    for (size_t j = i + 1; j < nla; j++) {
      if (la_forms[j].left == la_forms[i].left && la_forms[j].right == la_forms[i].right) {
        if (!la_forms[j].is_isolated) {
          APPEND(
              ligs,
              nligs,
              ligs_cap,
              ((lig_entry_t){la_forms[i].left, la_forms[i].right, la_forms[i].cp, la_forms[j].cp}));
          break;
        }
      }
    }
  }
}

//-------------------------------------------------------------------------------------------------
// Comparators for sorting output.
//-------------------------------------------------------------------------------------------------

static int char_cmp(const void* a, const void* b) {
  uint32_t ca = ((const char_entry_t*)a)->cp;
  uint32_t cb = ((const char_entry_t*)b)->cp;
  return (ca < cb) ? -1 : (ca > cb) ? 1 : 0;
}

static int lig_cmp(const void* a, const void* b) {
  const lig_entry_t* la = (const lig_entry_t*)a;
  const lig_entry_t* lb = (const lig_entry_t*)b;
  if (la->left < lb->left) {
    return -1;
  }
  if (la->left > lb->left) {
    return 1;
  }
  if (la->right < lb->right) {
    return -1;
  }
  if (la->right > lb->right) {
    return 1;
  }
  return 0;
}

static int mark_cmp(const void* a, const void* b) {
  uint32_t ca = ((const mark_entry_t*)a)->cp;
  uint32_t cb = ((const mark_entry_t*)b)->cp;
  return (ca < cb) ? -1 : (ca > cb) ? 1 : 0;
}

//-------------------------------------------------------------------------------------------------
// Header generation.
//-------------------------------------------------------------------------------------------------

static void write_header(FILE* f) {
  // clang-format off
  fprintf(f,
          "//-------------------------------------------------------------------------------------------------\n"
          "// Copyright (c) 2026 Marcus Geelnard\n"
          "//\n"
          "// Permission is hereby granted, free of charge, to any person obtaining a copy of this software and\n"
          "// associated documentation files (the \"Software\"), to deal in the Software without restriction,\n"
          "// including without limitation the rights to use, copy, modify, merge, publish, distribute,\n"
          "// sublicense, and/or sell copies of the Software, and to permit persons to whom the Software is\n"
          "// furnished to do so, subject to the following conditions:\n"
          "//\n"
          "// The above copyright notice and this permission notice shall be included in all copies or\n"
          "// substantial portions of the Software.\n"
          "//\n"
          "// THE SOFTWARE IS PROVIDED \"AS IS\", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT\n"
          "// NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND\n"
          "// NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM,\n"
          "// DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,\n"
          "// OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.\n"
          "//-------------------------------------------------------------------------------------------------\n"
          "\n");
  // clang-format on
  fprintf(f,
          "//-----------------------------------------------------------------------------\n"
          "// Auto-generated by gen_shape_lut \342\200\224 do not edit.\n"
          "// Unicode text shaping tables.\n"
          "//-----------------------------------------------------------------------------\n"
          "\n"
          "#ifndef MINIBAR_GFX_TEXT_SHAPER_LUTS_H_\n"
          "#define MINIBAR_GFX_TEXT_SHAPER_LUTS_H_\n"
          "\n"
          "#include <stddef.h>\n"
          "#include <stdint.h>\n"
          "\n"
          "enum text_shaper_joining_type {\n"
          "  TEXT_SHAPER_JOINING_U = 0,\n"
          "  TEXT_SHAPER_JOINING_R = 1,\n"
          "  TEXT_SHAPER_JOINING_D = 2,\n"
          "  TEXT_SHAPER_JOINING_T = 3,\n"
          "};\n"
          "\n"
          "enum text_shaper_mark_category {\n"
          "  TEXT_SHAPER_MARK_NONE = 0,\n"
          "  TEXT_SHAPER_MARK_ABOVE = 1,\n"
          "  TEXT_SHAPER_MARK_BELOW = 2,\n"
          "};\n"
          "\n"
          "struct text_shaper_char_info {\n"
          "  uint32_t codepoint;\n"
          "  uint32_t isolated;\n"
          "  uint32_t initial;\n"
          "  uint32_t medial;\n"
          "  uint32_t final;\n"
          "  uint8_t joining;\n"
          "};\n"
          "\n"
          "struct text_shaper_ligature {\n"
          "  uint32_t left;\n"
          "  uint32_t right;\n"
          "  uint32_t isolated;\n"
          "  uint32_t final;\n"
          "};\n"
          "\n"
          "struct text_shaper_mark {\n"
          "  uint32_t codepoint;\n"
          "  uint8_t category;\n"
          "};\n"
          "\n");

  qsort(chars, nchars, sizeof(*chars), char_cmp);
  fprintf(f, "static const struct text_shaper_char_info text_shaper_chars[%zu] = {\n", nchars);
  for (size_t i = 0; i < nchars; i++) {
    fprintf(f,
            "  {0x%04X, 0x%04X, 0x%04X, 0x%04X, 0x%04X, %u},\n",
            chars[i].cp,
            chars[i].isolated,
            chars[i].initial,
            chars[i].medial,
            chars[i].final,
            (unsigned)chars[i].joining);
  }
  fprintf(f, "};\n");
  fprintf(f, "#define TEXT_SHAPER_CHARS_COUNT %zu\n\n", nchars);

  qsort(ligs, nligs, sizeof(*ligs), lig_cmp);
  fprintf(f, "static const struct text_shaper_ligature text_shaper_ligatures[%zu] = {\n", nligs);
  for (size_t i = 0; i < nligs; i++) {
    fprintf(f,
            "  {0x%04X, 0x%04X, 0x%04X, 0x%04X},\n",
            ligs[i].left,
            ligs[i].right,
            ligs[i].isolated,
            ligs[i].final);
  }
  fprintf(f, "};\n");
  fprintf(f, "#define TEXT_SHAPER_LIGATURES_COUNT %zu\n\n", nligs);

  qsort(marks, nmarks, sizeof(*marks), mark_cmp);
  fprintf(f, "static const struct text_shaper_mark text_shaper_marks[%zu] = {\n", nmarks);
  for (size_t i = 0; i < nmarks; i++) {
    fprintf(f, "  {0x%04X, %u},\n", marks[i].cp, (unsigned)marks[i].category);
  }
  fprintf(f, "};\n");
  fprintf(f, "#define TEXT_SHAPER_MARKS_COUNT %zu\n\n", nmarks);

  fprintf(f, "#endif  // MINIBAR_GFX_TEXT_SHAPER_LUTS_H_\n");
}

//-------------------------------------------------------------------------------------------------
// Main.
//-------------------------------------------------------------------------------------------------

int main(int argc, char** argv) {
  const char* out_path = NULL;
  const char* unicode_data = NULL;
  const char* arabic_shaping = NULL;

  int i = 1;
  while (i < argc) {
    if (strcmp(argv[i], "--unicode-data") == 0 && i + 1 < argc) {
      unicode_data = argv[i + 1];
      i += 2;
    } else if (strcmp(argv[i], "--arabic-shaping") == 0 && i + 1 < argc) {
      arabic_shaping = argv[i + 1];
      i += 2;
    } else if (strcmp(argv[i], "--range") == 0 && i + 1 < argc) {
      char* dash = strchr(argv[i + 1], '-');
      uint32_t lo, hi;
      if (!dash || !parse_cp(argv[i + 1], &lo) || !parse_cp(dash + 1, &hi)) {
        fprintf(stderr, "Error: invalid --range format, expected start-end (hex)\n");
        return 1;
      }
      APPEND(ranges, nranges, ranges_cap, ((range_t){lo, hi}));
      i += 2;
    } else if (argv[i][0] == '-') {
      fprintf(stderr, "Error: unknown option %s\n", argv[i]);
      return 1;
    } else if (out_path == NULL) {
      out_path = argv[i];
      i++;
    } else {
      fprintf(stderr, "Error: unexpected argument %s\n", argv[i]);
      return 1;
    }
  }

  if (out_path == NULL || unicode_data == NULL || arabic_shaping == NULL) {
    fprintf(stderr,
            "Usage: %s <output.h> --unicode-data <path> --arabic-shaping <path> [options]\n"
            "\n"
            "Options:\n"
            "  --unicode-data <path>     Path to UnicodeData.txt (required)\n"
            "  --arabic-shaping <path>   Path to ArabicShaping.txt (required)\n"
            "  --range <start>-<end>     Limit to codepoint range (repeatable)\n",
            argv[0]);
    return 1;
  }

  // Parse data files.
  fprintf(stderr, "Parsing %s...\n", arabic_shaping);
  parse_arabic_shaping(arabic_shaping);
  fprintf(stderr, "  %zu joining-type entries\n", njt);

  fprintf(stderr, "Parsing %s...\n", unicode_data);
  parse_unicode_data(unicode_data);
  fprintf(stderr, "  %zu presentation-form base chars\n", npres);
  fprintf(stderr, "  %zu Lam-Alef ligature forms\n", nla);

  // Build output tables.
  fprintf(stderr, "Building characters...\n");
  build_chars();
  fprintf(stderr, "  %zu char entries\n", nchars);

  build_ligatures();
  fprintf(stderr, "  %zu ligature entries\n", nligs);

  fprintf(stderr, "Building marks...\n");
  fprintf(stderr, "  %zu mark entries\n", nmarks);

  // Write header.
  FILE* f = fopen(out_path, "w");
  if (f == NULL) {
    fprintf(stderr, "Error: cannot write to %s\n", out_path);
    return 1;
  }
  write_header(f);
  fclose(f);
  fprintf(stderr, "Wrote %s\n", out_path);

  return 0;
}
