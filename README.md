# minibar

A lightweight and minimalist status bar application for Wayland compositors implementing the
layer-shell protocol (most wlroots-based compositors, including Sway, labwc, etc).

## Requirements

### Runtime

* wayland-client
* wayland-cursor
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

## License

minibar is released under the [MIT license](LICENSE).

minibar was originally forked from [wbg](https://codeberg.org/dnkl/wbg)
by Daniel Eklöf.
