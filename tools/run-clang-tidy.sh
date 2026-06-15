#!/bin/bash
set -euo pipefail
BUILD_DIR="${1:-build}"
if [ ! -f "${BUILD_DIR}/compile_commands.json" ]; then
    echo "Error: compile_commands.json not found in ${BUILD_DIR}" >&2
    echo "Run: meson setup ${BUILD_DIR}" >&2
    exit 1
fi
find src/ -name '*.c' -print0 | sort -z | xargs -0 clang-tidy -p "${BUILD_DIR}"
