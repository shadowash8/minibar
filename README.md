# minibar

A lightweight and minimalist status bar and program launcher application for Wayland compositors
implementing the layer-shell protocol (most wlroots-based compositors, including Sway, labwc, etc).

[![Screenshot of minibar with the launch menu open](doc/screenshot-1.webp)](doc/screenshots.md)

*[More screenshots](doc/screenshots.md)*

minibar is perfect for resource constrained systems, yet powerful enough for serious daily use.

## Features

* Fast type-to-find program launcher and a customizable program menu.
* Several widgets:
  - Session control (log out, reboot, etc).
  - Audio volume status and control.
  - Brightness status and control.
  - Network connectivity status and control.
  - Bluetooth status and control.
  - Battery status and performance profile selection (e.g. power saving).
  - Workspace indicator and switching.
  - Clock and calendar view.
* Media key commands for the volume and the screen brightness, with an on-screen display (see
  [integration](doc/integration.md#media-keys)).
* Built-in notification server, with notification popups and "do not disturb".
* Built-in Polkit authentication agent.
* A useful "About" dialog with system information.
* Stylish, opinionated, simple, yet configurable theme (e.g. top/bottom placement, colors, font, size).
* Localized to 20 languages (including RTL locales).
* Fast and responsive user interface.
* Minimal RAM, CPU and disk footprint:
  - RAM usage is about 10-20 MB.
  - Idle CPU usage is typically less than 0.01% even on low end systems.
  - The full binary is only about 300 KB, with minimal dependencies.

## Installation

See [installation](doc/installation.md) for information about building and installing minibar.

## Integration

See [integration](doc/integration.md) for information about integrating minibar with Wayland
compositors and tools.

## Usage

Start minibar by running `minibar`, e.g. from your compositor's autostart.

Most widgets are self explanatory. Clicking on a widget (e.g. the network widget), will usually
open a menu with various options (e.g. selecting a network to connect to).

Widgets and options only appear on systems that suppor them, so for instance the battery widget
is only available on systems with a battery (typically laptops).

Hint: Scrolling the mouse wheel over the audio and brightness widgets changes the volume and the
screen brightness, and scrolling it over the workspace indicator changes the active workspace.
Clicking a rectangle in the workspace indicator activates that workspace.

### Launching programs

To launch new programs, click the left "m" menu, which offers a selection of programs to run.
Clicking on the "Launch..." menu item, or simply typing any letter on the keyboard, will open the
quick-launch dialog that searches among all installed programs as you type.

## Configuration

See [config](doc/config.md) for the configuration reference.

## License

minibar is released under the [MIT license](LICENSE).

minibar was originally forked from [wbg](https://codeberg.org/dnkl/wbg)
by Daniel Eklöf.
