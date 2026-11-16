# proc-log.py

Logs the memory usage and the accumulated CPU time of a process as CSV, e.g. to measure the
resource usage of a running minibar. Needs Python 3 and Linux (`/proc`), nothing else.

```sh
tools/proc-log.py [-i SECONDS] [-o FILE] PID|NAME
```

| Argument | Description |
|---|---|
| `PID\|NAME` | Process ID, or process name (as with `killall`). If several processes have the name, the top-most parent is used (the oldest one if they are unrelated) |
| `-i`, `--interval` | Sample interval in seconds (default: 1.0) |
| `-o`, `--output` | Write the CSV to a file instead of stdout |

For example `tools/proc-log.py minibar > log.csv`. The columns are:

| Column | Description |
|---|---|
| `elapsed_s` | Seconds since the first sample |
| `rss_kb` | Resident set size (`VmRSS`), in kB |
| `peak_rss_kb` | Peak resident set size since the process started (`VmHWM`), in kB |
| `cpu_user_s`, `cpu_sys_s`, `cpu_total_s` | Accumulated CPU time since the process started, in seconds |

The tool runs until it is interrupted (CTRL+C, "q", SIGTERM or SIGHUP) or the process exits. It
then prints a summary to stderr, including the average CPU usage (the CPU time used during the log
period divided by the length of the log period).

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
