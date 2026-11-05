# gen_shape_lut

Generates `src/text/include/text/text_shaper_luts.h` — the Unicode text shaping lookup tables for
minibar's text shaper. Input is parsed from UnicodeData.txt and ArabicShaping.txt.

## Build

The tool is a separate Meson project. From the repository root:

```sh
meson setup --buildtype=release tools/build tools
ninja -C tools/build
```

`gen_shape_lut.sh` expects the binary at `tools/build/gen_shape_lut`.

No external dependencies beyond a C11 compiler and the C standard library.

## Usage

### One‑shot (recommended)

```sh
tools/gen_shape_lut.sh [output.h]
```

Downloads Unicode data files (cached in `tools/data/`), runs the tool, and clang‑formats the output.
Defaults to overwriting `src/text/include/text/text_shaper_luts.h`.

### Manual

```sh
tools/build/gen_shape_lut <output.h> --unicode-data <path> --arabic-shaping <path> [options]
```

Options:

| Flag | Description |
|---|---|
| `--unicode-data <path>` | Path to UnicodeData.txt (required) |
| `--arabic-shaping <path>` | Path to ArabicShaping.txt (required) |
| `--range <start>-<end>` | Limit to a codepoint range (repeatable) |
