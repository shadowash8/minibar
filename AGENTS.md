# minibar — agents guide

## Build

```sh
meson setup --buildtype=release build
ninja -C build
sudo ninja -C build install
```

- **Build system**: Meson (≥0.58) + Ninja. C11, `werror=true`.
- **Generated code at build time**: `wayland-scanner` generates client headers + private-code from `external/wlr-layer-shell-unstable-v1.xml` and `xdg-shell.xml`. A `version.h` is regenerated on every build (`build_always_stale: true`) by `generate-version.sh`.
- **Reconfigure** after new source files: just `ninja -C build` — Meson's `build.ninja` handles it. Add new `.c`/`.h` to `meson.build` first.

## Code style

Format with `clang-format` (`.clang-format`: Chromium style, 2-space indent, 100 columns, `BinPackArguments: false`).

Per-file debug logging is controlled by defining `LOG_ENABLE_DBG` before including `log.h` — set to `1` at the top of the `.c` file, not in the header.

## Architecture

- **Entrypoint**: `src/main.c` — single-executable Wayland client using `wlr-layer-shell-unstable-v1`.
- **Modules**: `shm` (memfd-backed SHM buffers), `image` (pixel buffer wrapper), `log` (stderr + syslog), `tllist` (vendored typed linked list in `src/third_party/tllist/`).
- **No tests, no CI**. `meson.build` defines no test targets.
