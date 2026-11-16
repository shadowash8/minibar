# minibar - installation

## Requirements

### Runtime

* A Wayland compositor that supports the `wlr-layer-shell-unstable-v1` and `viewporter` protocols
* wayland-client
* wayland-cursor
* xkbcommon
* freetype2
* dbus (optional, for full NetworkManager and session support, the bluetooth widget (BlueZ), and the polkit agent)
* pipewire (optional, for optimal audio and volume control; takes precedence over PulseAudio)
* pulseaudio (optional, for optimal audio and volume control when PipeWire is not available)

### Compile time

* Development packages for all the libraries listed under _runtime_.
* wayland-protocols
* gettext (optional, for i18n support)

## Building

```sh
meson setup -Dbuildtype=minsize -Ddebug=false build
ninja -C build
sudo ninja -C build install
```

Leave out `-Ddebug=false` to build a binary with debug info (`ninja install` strips the
installed binary anyway).

SVG icon support is built in by default. Add `-Dsvg=false` to leave it out, which makes the binary
about 38 KB smaller (only PNG icons are then shown).
