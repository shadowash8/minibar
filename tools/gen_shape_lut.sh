#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
TOOL="${SCRIPT_DIR}/build/gen_shape_lut"
OUTPUT="${1:-$SCRIPT_DIR/../src/text/include/text/text_shaper_luts.h}"
DATADIR="${SCRIPT_DIR}/data"

mkdir -p "${DATADIR}"
UNICODE_DATA="${DATADIR}/UnicodeData.txt"
ARABIC_SHAPING="${DATADIR}/ArabicShaping.txt"

UNICODE_UCD_URL="https://www.unicode.org/Public/UCD/latest/ucd"

if [ ! -f "${UNICODE_DATA}" ]; then
  echo "Downloading UnicodeData.txt ..." >&2
  curl -fsSL "${UNICODE_UCD_URL}/UnicodeData.txt" -o "${UNICODE_DATA}"
fi

if [ ! -f "${ARABIC_SHAPING}" ]; then
  echo "Downloading ArabicShaping.txt ..." >&2
  curl -fsSL "${UNICODE_UCD_URL}/ArabicShaping.txt" -o "${ARABIC_SHAPING}"
fi

echo "Generating ${OUTPUT} ..." >&2
"${TOOL}" "${OUTPUT}" --unicode-data "${UNICODE_DATA}" --arabic-shaping "${ARABIC_SHAPING}"

clang-format -i "${OUTPUT}"

echo "Done! Generated $(grep -c 'text_shaper_char_info' "$OUTPUT") chars, $(grep -c '{0x[0-9A-Fa-f]\+.*{' "$OUTPUT" || true) entries." >&2
