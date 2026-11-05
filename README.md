# minibar

A lightweight and minimalist status bar and program launcher application for Wayland compositors
implementing the layer-shell protocol (most wlroots-based compositors, including Sway, labwc, etc).

Key design goals are: Minimal memory and disk footprint, minimal CPU load, low latency user
interaction and few third party dependencies. At the same time, a compelling and useful UI is a
priority.

## Requirements

### Runtime

* A Wayland compositor that supports the `wlr-layer-shell-unstable-v1` and `viewporter` protocols
* wayland-client
* wayland-cursor
* xkbcommon
* freetype2
* dbus (optional, for full NetworkManager and session support, and the polkit agent)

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

## Usage

Start minibar by running `minibar`.

To launch new programs, click the upper left "m" menu, which offers a selection of programs to run.
Clicking on the "Launch..." menu item, or simply typing any letter on the keyboard, will open the
quick-launch dialog that searches among all installed programs as you type.

Network and session actions such as connecting to a WiFi network or logging out can be reached via
the rightmost widgets.

## Configuration

See [config.md](config.md) for the configuration reference.

## Integration

Passing `--toggle <ui-item>` sends a command to the running instance, asking it to toggle a UI
item: if the item is open it is closed, otherwise it is opened ready for keyboard navigation.
`<ui-item>` is one of:

- `launch-menu`: the launch menu.
- `network-menu`: the network menu.
- `power-menu`: the power/session menu.
- `launcher`: the quick-launch dialog.

If no instance is running, the command does nothing and minibar exits successfully. This is
intended to be bound to a global compositor key binding, for example in labwc's `rc.xml`:

```xml
    <keybind key="Super_L" onRelease="yes">
      <action name="Execute" command="minibar --toggle launcher" />
    </keybind>
```

The configuration is reloaded automatically when the user configuration file changes. A reload can
also be requested with `minibar --reconfigure`, or by sending `SIGHUP` to the running instance
(e.g. `pkill -HUP minibar`).

To enable the "Lock Screen" option in the power widget menu, install a wayland screen look tool
such as `swaylock` or `waylock`. If minibar does not automatically find your tool of preference,
you can configure which lock tool to use in the [configuration](config.md).

When built with D-Bus support, minibar acts as the [polkit](https://github.com/polkit-org/polkit)
authentication agent for the login session, so that programs started via `pkexec` (e.g.
`gparted`) can ask for a password without a separate agent such as `polkit-gnome` or `lxpolkit`.
If another agent is already registered for the session, minibar leaves it in charge. The agent
can be disabled in the [configuration](config.md).

## License

minibar is released under the [MIT license](LICENSE).

minibar was originally forked from [wbg](https://codeberg.org/dnkl/wbg)
by Daniel Eklöf.
