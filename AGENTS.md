# minibar — agents guide

## Build

```sh
meson setup --buildtype=release build
ninja -C build
sudo ninja -C build install
```

- **Build system**: Meson (≥0.58) + Ninja. C11, `werror=true`.
- **Generated code at build time**: `wayland-scanner` generates client headers + private-code from `external/wlr-layer-shell-unstable-v1.xml`, `external/wlr-output-management-unstable-v1.xml`, and `xdg-shell.xml`. A `version.h` is regenerated on every build (`build_always_stale: true`) by `generate-version.sh`.
- **Reconfigure** after new source files: just `ninja -C build` — Meson's `build.ninja` handles it. Add new `.c`/`.h` to `meson.build` first.

## Code style

Format all changes with `clang-format` (config in `.clang-format` in the repo root).

All public API functions in header files (under `src/**`) should have proper Doxygen documentation. No doxygen in .c files.

Per-file debug logging is controlled by defining `LOG_ENABLE_DBG` before including `log.h` — set to `1` at the top of the `.c` file, not in the header.

## clang-tidy

The project uses clang-tidy via `.clang-tidy` config with `WarningsAsErrors: '*'`.

- Run on **changed files** (after changes):
  ```sh
  git diff --name-only --diff-filter=ACM HEAD -- src/ | grep '\.c$' | xargs clang-tidy -p build
  ```
- Run on **all** source files: `tools/run-clang-tidy.sh` (or `find src/ -name '*.c' | xargs clang-tidy -p build`).

## Architecture

- **Entrypoint**: `src/main.c` — single-executable Wayland client using `wlr-layer-shell-unstable-v1`.
- **Core modules** (`src/`): infrastructure used throughout the codebase — e.g. `config` (INI-based configuration), `text_renderer` (FreeType text rendering), `image` (pixel buffer), `shm` (memfd-backed SHM buffers), `log` (stderr + syslog), `bar` (bar lifecycle and render loop).
- **Widgets** (`src/widgets/`): self-contained UI components rendered by `bar.c`. `bar.c` holds a `widget_t*` for each active widget and calls these through the vtable without knowing the concrete type. To add a new widget, implement the three callbacks, embed `widget_t` as the first struct member, and register an instance in `bar.c`. Each widget is a heap-allocated struct whose first member is `widget_t` (defined in `src/widgets/widget.h`), giving C-style polymorphism via function pointers:
  - `destroy()` — free resources.
  - `update()` — poll state; returns `true` if a redraw is needed.
  - `draw()` — paint the widget right-to-left into an image.
- **Vendored libraries**: `tllist` (typed linked list, `third_party/tllist/`), `minitest` (unit test framework, `third_party/minitest/`), `stb_image` (PNG-only image decoder, `third_party/stb/`).
- **Tests**: run with `meson test` or `ninja -C build test`.
- **Dependencies**: should be kept to a minimum.
- **Philospohy**: Resource efficient (minimal CPU and memory overhead) and self contained.

## i18n - translations

All translatable strings (e.g. menu item strings) shall use the `_()` macro convention, and all strings shall be
translated to all the languages found in the po/ folder.

The project uses standard `gettext()` conventions.

## Font rendering

Font rendering is done in text_renderer.c, and is using FreeType, a custom glyph cache and a
custom LUT-based text shaping solution.

A separate tool, gen_shape_lut, generates the text shaping LUTs from official Unicode data. The
tool is built and run separately and it generates the LUT file that is committed to the Git repo.

To regenerate the LUT header, run `tools/gen_shape_lut.sh` (downloads UnicodeData.txt and
ArabicShaping.txt from unicode.org, runs the tool, and formats the output with clang-format).

## Configuration

minibar has a central configuration (config.c), with defaults that can be overridden by a user ini file (see config.md). The C implementation and config.md shall be kept in sync.
