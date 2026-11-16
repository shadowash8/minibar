# minibar

A lightweight and minimalist status bar and program launcher application for Wayland compositors
implementing the layer-shell protocol (most wlroots-based compositors, including Sway, labwc, etc).

minibar is perfect for resource constrained systems, yet powerful enough for serious daily use.

## Features

* A stylish user interface.
* Fast type-to-find program launcher.
* Network connectivity status and control.
* Bluetooth status and control.
* Audio volume status and control.
* Session control (log out, reboot, etc).
* Customizable program menu.
* Clock and calendar view.
* Built-in notification server.
* Built-in Polkit authorization agent.
* Opinionated yet configurable theme (e.g. top/bottom placement, colors, font, size).
* Localized to 20 languages (including RTL locales).
* Fast.
* Minimal footprint:
  - Requires very little RAM, disk and CPU resources.
  - The full binary is only about 300 KB, with minimal dependencies.

## Usage

See [installation](doc/installation.md) for information about building and installing minibar.

Start minibar by running `minibar`, e.g. from your compositor's autostart.

To launch new programs, click the left "m" menu, which offers a selection of programs to run.
Clicking on the "Launch..." menu item, or simply typing any letter on the keyboard, will open the
quick-launch dialog that searches among all installed programs as you type.

Network and session actions such as connecting to a WiFi network or logging out can be reached via
the rightmost widgets. Scrolling the mouse wheel over the audio widget changes the volume.

## Configuration

See [config.md](doc/config.md) for the configuration reference.

## Integration

Passing `--toggle <ui-item>` sends a command to the running instance, asking it to toggle a UI
item: if the item is open it is closed, otherwise it is opened ready for keyboard navigation.
`<ui-item>` is one of:

- `launch-menu`: the launch menu.
- `clock-menu`: the calendar popup of the clock.
- `notify-menu`: the notifications list (only while there are notifications).
- `network-menu`: the network menu.
- `bluetooth-menu`: the bluetooth menu (only while there is a bluetooth adapter).
- `audio-menu`: the audio volume menu (only while an audio backend is available).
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
you can configure which lock tool to use in the [configuration](doc/config.md).

When built with D-Bus support, minibar acts as the [polkit](https://github.com/polkit-org/polkit)
authentication agent for the login session, so that programs started via `pkexec` (e.g.
`gparted`) can ask for a password without a separate agent such as `polkit-gnome` or `lxpolkit`.
If another agent is already registered for the session, minibar leaves it in charge. The agent
can be disabled in the [configuration](doc/config.md).

## License

minibar is released under the [MIT license](LICENSE).

minibar was originally forked from [wbg](https://codeberg.org/dnkl/wbg)
by Daniel Eklöf.
