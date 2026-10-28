# minibar

A lightweight and minimalist status bar application for Wayland compositors implementing the
layer-shell protocol (most wlroots-based compositors, including Sway, labwc, etc).

## Requirements

### Runtime

* wayland-client
* wayland-cursor
* xkbcommon
* freetype2
* dbus (optional, for more accurate NetworkManager support)

### Compile time

* Development packages for all the libraries listed under _runtime_.
* wayland-protocols
* gettext (optional, for i18n support)

## Building

```sh
meson setup --buildtype=release build
ninja -C build
sudo ninja -C build install
```

## Configuration

See [config.md](config.md) for the configuration reference.

## Usage

minibar enforces a single instance per graphical session. Instances communicate over a Unix domain
socket placed in `$XDG_RUNTIME_DIR` and scoped by `$WAYLAND_DISPLAY`, so starting a second instance
simply exits.

Passing `--focus-launch` sends a command to the running instance, asking it to open the launch menu
ready for keyboard navigation. If no instance is running, the command does nothing and minibar exits
successfully. This is intended to be bound to a global compositor key binding, for example in
labwc's `rc.xml`:

```xml
    <keybind key="Super_L" onRelease="yes">
      <action name="Execute" command="minibar --focus-launch" />
    </keybind>
```

## License

minibar is released under the [MIT license](LICENSE).

minibar was originally forked from [wbg](https://codeberg.org/dnkl/wbg)
by Daniel Eklöf.
