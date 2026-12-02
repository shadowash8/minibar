# minibar — agents guide

## Build

```sh
meson setup -Dbuildtype=minsize -Ddebug=false build
ninja -C build
sudo ninja -C build install
```

- **Build system**: Meson (≥0.58) + Ninja. C11, `werror=true`.
- **Binary size**: release builds use `-Dbuildtype=minsize`, so all code is optimized for size (`-Os`), unwind tables are omitted and `meson install` strips the binary. minsize implies `debug=true`, so pass `-Ddebug=false` after the build type (meson applies options in order, so a later `--buildtype` resets `debug`), or leave it out to get debug info. `meson.build` defines `NDEBUG` for minsize, since `b_ndebug=if-release` only covers the release and plain build types. Files with hot code paths opt in to `-O3` by moving them to a separate `minibar_<module>_speed` static library with `override_options: speed_override_options`, whose objects are folded into the module library with `objects: ....extract_all_objects(recursive: false)` (see `src/gfx/meson.build`). Currently only `gfx.c`, `image_resample.c` and `text_renderer.c` do so. Only opt in when a benchmark shows a measurable gain. Don't add `-O` flags with `add_project_arguments()` or `c_args`. Optimized non-debug builds also use link time optimization (`-flto=auto`); the per-file optimization levels still apply under LTO. When the toolchain supports it (glibc ≥ 2.36), all builds link with `-Wl,-z,pack-relative-relocs`, which stores the PIE relative relocations (one per pointer in initialized data) in the compact RELR format. Target `c_args` and `override_options` affect only the target's own `.o` files, not its dependents or inline functions in headers. New modules should use `c_args: extra_warnings`. `--buildtype=release` builds everything with `-O3`.
- **Generated code at build time**: `wayland-scanner` generates client headers + private-code from `external/alpha-modifier-v1.xml`, `external/wlr-layer-shell-unstable-v1.xml`, `external/wlr-output-management-unstable-v1.xml`, and `viewporter.xml` + `xdg-shell.xml` from `wayland-protocols`. A `version.h` is regenerated on every build (`build_always_stale: true`) by `generate-version.sh`.
- **Optional dependencies** (`meson_options.txt`, feature options `auto`/`enabled`/`disabled`): `-Ddbus=...` — if `dbus-1` is used, `HAS_DBUS` is defined, the `polkit` module is linked in, the `notify` module includes the notification server and the `system` module includes the BlueZ bluetooth backend (`bluetooth_bluez.c`; without D-Bus `bluetooth_none.c` is used and the bluetooth widget is never shown). `-Dpipewire=...` — if `libpipewire-0.3` is used, the audio widget talks to PipeWire directly (`audio_mixer_pipewire.c`); PipeWire takes precedence over PulseAudio. `-Dpulseaudio=...` — if `libpulse` is used, the audio widget talks to the sound server directly (`audio_mixer_pulseaudio.c`). If neither is used it falls back to command-line tools (`audio_mixer_cmd.c`). To test a fallback on a machine that has PipeWire and/or libpulse: `meson setup -Dpipewire=disabled build-pulse` (or `meson configure build -Dpipewire=disabled` for an existing build dir), and add `-Dpulseaudio=disabled` to test the command-line backend.
- **Optional features** (`meson_options.txt`, boolean options): `-Dsvg=true|false` (default `true`) — SVG icon support. When enabled, `HAS_SVG` is defined, the vendored nanosvg library is built and linked into `gfx`, and icon lookup includes SVG icons. It costs about 38 KB of binary size. Keep SVG code behind `#ifdef HAS_SVG`, and test both configurations: `meson setup -Dbuildtype=minsize -Ddebug=false -Dsvg=false build-nosvg`.
- **Reconfigure** after new source files: just `ninja -C build` — Meson's `build.ninja` handles it. Add new `.c`/`.h` to `meson.build` first.

## Code style

Format all changes with `clang-format` (config in `.clang-format` in the repo root).

All public API functions in header files (under `src/**`) should have proper Doxygen documentation. No doxygen in .c files.

Per-file debug logging is controlled by `#define LOG_ENABLE_DBG 0` (set to `1` to enable) at the top of the `.c` file, before including `base/log.h` — never in a header.

## Commits

Commits should be brief, usually only a single subject line, for example: "bar: Increase spacing between widgets".

Never include "co-authored" lines in the comment body.

Don't do commits for simple changes that would typically go into a single commit; leave them as unstaged edits. That is, unless the user asks for it.

## clang-tidy

The project uses clang-tidy via `.clang-tidy` config with `WarningsAsErrors: '*'`.

- Run on **changed files** (after changes):
  ```sh
  git diff --name-only --diff-filter=ACM HEAD -- src/ | grep '\.c$' | xargs clang-tidy -p build
  ```
- Run on **all** source files: `tools/run-clang-tidy.sh` (or `find src/ -name '*.c' | xargs clang-tidy -p build`).

## Architecture

- **Entrypoint**: `src/app/main.c` — single-executable Wayland client using `wlr-layer-shell-unstable-v1`. It owns application lifecycle, IPC, input/seat handling and the main loop (see Event handling).
- **Application module** (`src/app/`): `output.c` owns `output_t`, the output manager, layer surfaces, the on-demand rendering of the bars (`output_manager_tick()`, called on every iteration of the main loop), output hotplug/scale handling and per-output bars. `app/` is application-specific and is not a reusable library.
- **Modules** (`src/`, one `meson.build` per module):
  - `base`: log, strings, hashing, INI, time, throttling, i18n, and the event handling primitives: deferred work, event sources, timed wake-ups and background jobs.
  - `sound`: programmatic sound generation, sound makers.
  - `system`: syscall helpers, IPC, Wayland peer lookup, and the system services:
    - Audio mixer backend (`audio_mixer.h`) for the default output and input (sink and source) — event-driven: all users share one instance, the backends register event sources with `fd_watch` so that the main loop wakes up when the sound server has something to report, and `audio_mixer_update()` only picks up the cached state and handles timed work (requesting its next wake-up with `wake_at()`).
      - The libpulse backend lets the main loop watch the file descriptors of its mainloop (which is iterated when they are readable and on every `audio_mixer_update()`, which sends the issued requests and runs the libpulse timers; a request asks for an immediate wake-up with `wake_at(0)`), and subscribes to sink/source/server events.
      - The PipeWire backend runs a PipeWire thread loop that wakes up the main loop through an eventfd.
      - The command-line backend (wpctl or pactl) runs its tools in a worker thread driven by the tool's event stream, `pactl subscribe` or `pw-mon`, with no periodic polling.
    - Bluetooth backend for the first adapter and its paired and nearby devices (discovery runs while `bluetooth_request_discovery()` is called, e.g. while the widget menu is open) — a private system bus connection, registered with `fd_watch`, tracks BlueZ through D-Bus signals, `bluetooth_update()` only handles timed work (requesting its next wake-up with `wake_at()`), all requests are asynchronous and all controllers share one instance.
    - Network monitor (`network.h`) for the wired and WiFi status, the internet connectivity, the WiFi network list and network control, with a NetworkManager backend over D-Bus (`network_nm.c`, signal-driven: the status is queried when NetworkManager signals a relevant change, and every 30 s as a safety net; the queries are asynchronous, independent queries are pipelined and connection-profile SSIDs are cached until NetworkManager signals a change) and a kernel fallback for the status (`network_rtnetlink.c`), shared by all users as one instance.
    - Battery monitor (`battery.h`) for the first battery — the kernel's power supply uevents arrive on a netlink socket registered with `fd_watch` (the module-private `uevent.h`, one socket that is shared by the services that listen to uevents), and the sysfs attributes are kept open and re-read only on an event and every 30 s as a fallback (reading them is expensive on ACPI systems), shared by all users as one instance.
    - Brightness monitor (`brightness.h`) for the first backlight device — the kernel's backlight uevents arrive on the same netlink socket as those of the battery monitor, the sysfs attributes are kept open and re-read only on an event (with no polling, unless uevents are unavailable), and the brightness is set through the logind service, with a direct sysfs write only when logind can not be reached, shared by all users as one instance.
    - Workspace monitor (`workspace.h`) for the compositor's `ext-workspace-v1` global — workspace groups, their workspaces and state flags, plus activation requests, shared by all bars and driven by the Wayland connection itself (the application dispatches the registry events to it), so it needs no extra file descriptors or polling.
    - The logind service (`logind.h`) for suspending, rebooting, powering off, terminating the session and setting the backlight brightness — the power actions are fire-and-forget and the session is resolved asynchronously, all controllers share one instance. Without D-Bus the power actions run `systemctl` or `loginctl` and the session termination runs `loginctl`, and the brightness is not set through logind.
    - The D-Bus services (bluetooth, performance profile, NetworkManager, logind and the polkit agent) share the connection handling of the public `system/dbus_source.h`: a private bus connection that is registered with `fd_watch`, reconnection, and asynchronous calls whose timeouts are handled with `wake_at()`.
    - Wall clock helpers (`wall_clock.h`) for showing the time without polling: the time until the next second or minute, and a watch that wakes up the main loop when the wall clock jumps, e.g. after a resume.
  - `config`.
  - `desktop`: desktop entries/database, launch history.
  - `gfx`: image, mask, drawing, icon makers, image loading.
  - `text`: bidirectional text, shaping, FreeType rendering.
  - `icons`: theme lookup and cache.
  - `input`: key events, keyboard translation, key repeat.
  - `notify`: desktop notification store, and the `org.freedesktop.Notifications` D-Bus server when D-Bus is available.
  - `wayland`: SHM buffers.
  - `ui`: widget base, menu items, control commands (`ui/control.h`, e.g. `volume:+5` from the media keys), text edit/field, notification cards (shared by the popups and the notification list), dialog/launcher factory headers.
  - `widgets`: audio, battery, bluetooth, brightness, clock, launch, network, notify, session, workspace.
  - `menu`, `dialog`, `launcher`.
  - `osd`: the on-screen display for volume and brightness changes (shown when a widget sets its `osd_request`, see `ui/widget.h`; a surface with an empty input region in the overlay layer, only while shown).
  - `banner`: notification popups (one layer surface per popup, drawn on demand, with the popup timeouts handled with `wake_at()`).
  - `polkit`: D-Bus polkit authentication agent, optional.
  - `bar` and `app`.

  Public headers live in `src/<module>/include/<module>/`. Module-private headers (not part of the module's API, e.g. `src/text/font_loader.h`) live next to the `.c` files in `src/<module>/`.
- **Dependency direction**: `base` is the lowest layer. `sound` is a standalone low-level utility (math only); `system`, `config`, `gfx`, `input` and `notify` build on `base`; `desktop` and `polkit` build on `system`; `wayland`, `text` and `icons` build on `gfx`; `ui` builds on `gfx` and `text`; `widgets`, `menu`, `dialog`, `launcher`, `banner` and `osd` build on `ui`; `bar` combines the UI modules; `app` builds on `bar` (and `polkit`). Modules must not depend on `app` or on UI layers above them.
- **Widgets** (`src/widgets/`): self-contained UI components rendered by `bar.c`. `bar.c` holds a `widget_t*` for each active widget and calls these through the vtable without knowing the concrete type. To add a new widget, implement the callbacks, embed `widget_t` as the first struct member, and register an instance in `bar.c` (`widgets[]`, `NUM_WIDGETS`) with a cluster (`WIDGET_CLUSTER_LEFT/CENTER/RIGHT`). Each widget is a heap-allocated struct whose first member is `widget_t` (defined in `ui/widget.h`), giving C-style polymorphism via function pointers:
  - `destroy()` — free resources.
  - `update(now_ms)` — optional; pick up state changes and do timed work. Called on every iteration of the main loop (i.e. whenever something has happened, and when a requested wake-up is due), so it must be cheap: it reads cached state from a service, and never blocks or polls. The bar is drawn on demand and an idle bar sleeps, so a widget that needs to run again at a certain time (clock tick, blink, timeout) must ask for it with `wake_at()` (`base/wake.h`) on every call for as long as it is needed (see the clock and battery widgets). State that changes without a wake-up or an event is never shown.
  - `visual_hash()` — hash of everything `draw()` depends on (visible text, icon selection, visibility, and the inputs of `x1`/`x2`, `has_menu` and `mouse_x`/`mouse_y`), built with the `hash_combine_*` helpers in `base/hash_utils.h`. The bar combines all widget hashes (plus its size, theme generation and hovered widget) and only redraws when the combined hash changes, so a state change that is not reflected in the hash is never shown.
  - `draw()` — paint the widget into an image at `x_pos` and set `x1`/`x2`; returns `true` if visible. Left-cluster widgets are laid out left to right, center/right clusters right to left from `x_pos`.
  - `get_menu_items()`, `reconfigure()`, `on_selected()`, `on_click()`, `on_text()` and `on_scroll()` are optional callbacks. `get_menu_items()` is called once per frame while the menu is open (the menu re-lays out/redraws only when the items changed), so it must be cheap: build the items from cached state and throttle expensive refreshes internally (see the launch and network widgets).
  - `has_menu` (set by `draw()`) means that clicking the widget opens its menu, and that the bar highlights it while it is hovered. A widget with a menu must therefore return items from `get_menu_items()`; a widget without a menu (e.g. the battery widget) gets no bar highlight, but can still be hoverable through its own hover visuals and act on clicks through `on_click()`. While a menu is open, hovering another widget with a menu opens that widget's menu instead.
  - `on_click(x, y)` is called for a left-button click on the widget, with coordinates relative to `x1` and the top of the bar. Return `true` if the click was consumed; otherwise the widget's menu opens if it has one. This lets a widget act on clicks without a menu (see the workspace widget, where clicking a rectangle activates that workspace).
  - `on_selected(selected)` is called when the pointer starts or stops hovering the widget. Use it to prepare for an interaction (e.g. the audio widget prewarms its playback stream).
  - `mouse_x`/`mouse_y` are set by the bar on pointer events: the pointer position relative to `x1` and the top of the bar, or `-1` when the pointer is not over the widget. A widget can use them to draw its own hover state (and must then include them in `visual_hash()`), see the workspace widget.
  - Menu items (`ui/menu_items.h`) are text items, separators (caption `"-"`) or sliders (`menu_items_append_slider()`). A slider shows the value the widget reports in `get_menu_items()` and invokes its action with the new absolute value when dragged, scrolled or stepped with the left/right keys; the menu stays open (see the audio widget's volume slider).
  - A widget's `menu_content_t` may provide `visual_hash(mouse_x, mouse_y)` so the menu can skip redraws; without it the menu redraws on every pointer movement over the content. Content with focusable elements (e.g. the notification list) provides `focus()` and `activate()`: the up and down keys then move between its elements and the menu items, and enter/delete activate the focused element.
- **Headers**: include from the project using angle brackets (e.g. `#include <gfx/image.h>`). Do not use paths relative to the current file. The exception is module-private headers, which are included with quotes and a bare file name (e.g. `#include "font_loader.h"`), only from `.c` files of the same module and never from public headers. Prefer forward declarations in headers when a type is only used through a pointer; keep implementation-only dependencies in `.c` files. Include what you use. Include unit header first, blank line, C/system/third party headers second, blank line, project headers third, blank line, module-private headers last.
- **Vendored libraries**: `tllist` (typed linked list, `third_party/tllist/`), `minitest` (unit test framework, `third_party/minitest/`), `stb_image` (PNG-only image decoder, `third_party/stb/`), `nanosvg` (SVG parser and rasterizer, `third_party/nanosvg/`, only built with `-Dsvg=true`).
- **Tests** (`test/`, minitest; includes benchmarks): run with `meson test -C build` or `ninja -C build test`. Tests link the module dependencies they need, not an aggregate library.
- **Dependencies**: should be kept to a minimum.
- **Philosophy**: resource efficient (minimal CPU and memory overhead) and self contained.

### Event handling

The main thread only ever blocks in one place: the `poll()` in the main loop (`src/app/main.c`). Anything that can change what is shown must reach the main loop as **a readable file descriptor** or **a deadline**. Use the following primitives (all in `base`) instead of adding file descriptors to `main.c`, private threads or periodic polling:

| Need | Use | Notes |
|---|---|---|
| React to something that can be waited for with a file descriptor (socket, pipe, D-Bus connection, timerfd, eventfd, inotify) | `fd_watch_add()` (`base/fd_watch.h`) | The callback runs from the main loop and must consume the data. |
| Run again at a known time (clock tick, retry, timeout, animation step) | `wake_at()` (`base/wake.h`) | Applies to the next sleep only: request it again every time the code runs, for as long as it is needed. |
| Work that is CPU-bound or blocks without a file descriptor (decoding, file system scans, name resolution) | `job_submit()` (`base/job.h`) | The work runs on the single worker thread and the completion on the main thread. The job owns its data, so no locks are needed. The completion is always called, so it must check that the submitter still exists before it uses the result. |
| Postpone work until the current batch of events has been handled | `deferred_post()` (`base/deferred.h`) | |

- **Only process-wide (singleton) services register event sources**, never widget instances, so the number of watches is known at compile time (`FD_WATCH_MAX`; exceeding it aborts). Widgets share a service through a reference counted single instance (see `bluetooth_bluez.c`).
- **No blocking calls on the main thread** in new code (e.g. blocking D-Bus round trips): use asynchronous requests on a watched connection, or a job.
- **`throttle_t` is for rate limiting** work that is triggered by events (e.g. a burst of signals), not for generating periodic work. Periodic work asks for its next time with `wake_at()`.
- **Frame callbacks pace drawing only**: a surface shall request a frame callback only when it commits a new buffer, and state changes never draw directly (they change state, which the visual hash picks up).
- Wayland and the signal file descriptor are polled by the main loop itself, since they control the loop.

Not everything follows this yet: the popups (menu, launcher, dialog, cover; but not the notification banners and the OSD) request a frame callback for every frame while they are shown, `get_menu_items()` is polled while a menu is open, and the command-line and PipeWire audio backends have private threads. New code shall follow the rules, and existing code is moved over step by step.

### Glossary

| Term | Meaning |
|---|---|
| color | A color value with premultiplied alpha (`color_t`, `base/color.h`): the number `0xRRGGBBAA`, the same on all machines. All colors in the code are of this kind. Colors in the configuration file are not premultiplied, and are converted once, when the configuration is loaded. Take a color apart with `color_r()` etc., never through its bytes. |
| pixel | Four bytes in memory, in the order B, G, R, A, premultiplied (`image_t`, the Wayland ARGB8888 buffer format). A pixel is a byte sequence and a color is a number: only `gfx` converts between them (`color_to_pixel()` in `gfx_internal.h`). |
| image | Full-color raster of pixels (`image_t`, `gfx/image.h`). |
| mask | 8-bit grayscale coverage mask, tinted at draw time (`mask_t`, `gfx/mask.h`). |
| icon | User-facing pictogram; themed `image_t` or procedural `mask_t` (`icon_theme`, `icon_cache`, `icon_makers`). |
| symbol | Menu decoration selected by `menu_symbol_t` (`ui/menu_items.h`). |
| key event | Translated keyboard event (`key_event_t`, `input/events.h`). |
| mouse button | Pointer button id (`enum mouse_button_t`, `input/events.h`). |

## i18n - translations

All translatable strings (e.g. menu item strings) shall use the `_()` macro (`base/i18n.h`), and all strings shall be
translated to all the languages found in the po/ folder (listed in `po/LINGUAS`). Source files containing translatable
strings must be listed in `po/POTFILES`.

The project uses standard `gettext()` conventions.

## Font rendering

Font rendering lives in `src/text/`: `text_renderer.c` (FreeType and a custom glyph cache),
`font_loader.c` (font specification parsing and font discovery), `text_shaper.c` (custom LUT-based
text shaping) and `text_bidi.c` (bidirectional text).

A separate tool, gen_shape_lut (`tools/`, its own Meson project), generates the text shaping LUTs
from official Unicode data into `src/text/include/text/text_shaper_luts.h`, which is committed to
the Git repo. Build the tool with `meson setup tools/build tools && ninja -C tools/build`.

To regenerate the LUT header, run `tools/gen_shape_lut.sh` (downloads UnicodeData.txt and
ArabicShaping.txt from unicode.org, runs the tool, and formats the output with clang-format).

## Configuration

minibar has a central configuration (`src/config/config.c`), with defaults that can be overridden by a user ini file (see `doc/config.md`). Installed themes (INI files loaded with `include`) are in `themes/`. The C implementation and config.md shall be kept in sync.

- **One table**: every key is one row of the `KEYS` table in `config.c` (name, type, default and valid range). Values are validated against it when they are loaded (out-of-range numbers are clamped, invalid values keep the default), so users of `config_t` need not check the values again. Give every new integer key a range, and document it in config.md.
- **Naming**: a section is named after the widget or module that it configures (`[launch]` is the launch widget, `[launcher]` the launcher); settings shared by the bar and the popups go in `[main]`, and the look of all popups in `[popup]`. Booleans are `enabled`/`<feature>_enabled` (on/off) or `show_<thing>` (what to show). Colors are `color_<role>`. `*_size`, `*_radius` and `height` are pixels, `*scale` is percent and durations are seconds. No abbreviations other than `bg` and `fg`. The `config_t` field of `section.key` is `section_key`.

## Porject issues

Issues are found at https://codeberg.org/mbitsnbites/minibar/issues (read only), and are typically referred to by their numeric issue IDs.

Commits that fix and issue should have "Closes #N" (N = issue ID) as the last paragraph in the commit message body.
