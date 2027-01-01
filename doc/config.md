# minibar configuration

minibar is configured through INI files, merged from a system-wide and a per-user
configuration. The system-wide configuration is loaded from the first existing file in
`$XDG_CONFIG_DIRS` (looking for `minibar/minibar.ini` in each colon-separated directory),
falling back to `/etc/minibar/minibar.ini` if `$XDG_CONFIG_DIRS` is not set. The user
configuration is located at `$XDG_CONFIG_HOME/minibar/minibar.ini`, falling back to
`~/.config/minibar/minibar.ini` if `$XDG_CONFIG_HOME` is not set (or if no configuration file
exists there). Keys defined in the user configuration override the system configuration.

The user configuration file is monitored for changes, and the configuration is automatically
reloaded when the file is modified, replaced or removed.

A configuration reload can also be requested with `minibar --reconfigure`, or by sending `SIGHUP`
to the running instance (e.g. `pkill -HUP minibar`).

## INI file format

The file uses a simple INI syntax:

- **Sections** are declared with `[section_name]`.
- **Key/value pairs** use `key = value`. Whitespace around the key and value is ignored.
- **String values** may optionally be enclosed in `"double"` or `'single'` quotes. Quoted strings
  preserve interior whitespace exactly.
- **Comments** start with `#` and extend to the end of the line.
- **Line continuation**: An unquoted value may span multiple lines by ending a line with `\`. The
  backslash and the newline are removed, and any leading whitespace on the next line is also
  stripped. Quoted string values do **not** support line continuation — a `\` inside quotes is
  treated as a literal character.

Unrecognized keys are ignored (a warning is logged).

Values are checked when the configuration is loaded. A value that can not be understood (e.g. a
number with a unit, or a misspelled color) is ignored, and the key keeps its default value. A
number outside of the range of the key is replaced by the closest value within the range. In both
cases a warning with the file name, the line number and the key is logged.

### Integer format

Integer values are decimal numbers without a unit, e.g. `32`. The valid range is given in
parentheses in the type column of each key, e.g. `integer (8..512)`.

### String format

String values are limited to 1024 bytes (16384 bytes for `launch.menu`).

### Color format

Color values are hexadecimal strings encoding an RGBA color. A `0x`/`0X` prefix is accepted but
optional. The alpha component is the opacity, from `00` (fully transparent) to `ff` (opaque),
and the red, green and blue components are not premultiplied by it: `ffffff80` is white at 50%
opacity. The following lengths are supported:

| Length | Meaning | Example |
|--------|---------|---------|
| 3 hex digits | RGB (shorthand — each digit is doubled, alpha = `ff`) | `1a2` → `1122aaff` |
| 4 hex digits | RGBA (shorthand — each digit is doubled) | `1a2c` → `1122aacc` |
| 6 hex digits | RRGGBB (alpha = `ff`) | `eaeaea` → `eaeaeaff` |
| 8 hex digits | RRGGBBAA | `eaeaeaf8` |

### Boolean format

Boolean values accept `true`, `yes`, `on`, or `1` as **true**, and `false`, `no`, `off` or `0` as
**false** (case-insensitive).

## Parameters

Key names follow a few rules:

- A section is named after the part of minibar that it configures. `[main]` holds the settings
  that are shared by the bar and the popups, and `[popup]` holds the look of everything that pops
  up (menus, dialogs, the launcher, notification banners and the on-screen display).
- Switches are named `enabled` (or `<feature>_enabled`) when they turn something on or off, and
  `show_<thing>` when they select what is shown.
- Colors are named `color_<role>`.
- Keys ending with `size` or `radius`, and `height`, are in pixels. Keys ending with `scale` are
  in percent. Durations are in seconds.

Most sizes follow from the bar height (`bar.height`), optionally adjusted with a `scale` key, so
that the proportions are kept when the bar height is changed. The exceptions are the shadow sizes
and the corner radius, which are given in pixels and do not change with the bar height.

Some keys were renamed after version 0.19. The old names are no longer recognized:

| Old name | New name |
|----------|----------|
| `bar.font` | `main.font` |
| `bar.color_shadow` | `main.color_shadow` |
| `bar.color_bg1`, `bar.color_bg2` | `bar.color_bg_top`, `bar.color_bg_bottom` |
| `popup.color_bg1`, `popup.color_bg2` | `popup.color_bg_top`, `popup.color_bg_bottom` |
| `clock.date_fmt` | `clock.format` |
| `notifications.popups` | `notifications.show_banners` |
| `notifications.timeout` | `notifications.banner_timeout` |
| `audio.cue` | `audio.cue_enabled` |
| `polkit.agent` | `polkit.enabled` |
| `launcher.icon_size` | `launcher.icon_scale` |

### `[main]`

| Key | Type | Default | Description |
|-----|------|---------|-------------|
| `include` | string | *(none)* | Load a theme or another INI file at this point (see [Themes and includes](#themes-and-includes)). May be given several times. |
| `icon_theme` | string | `hicolor` | Icon themes to use for application icons, in priority order, separated by `\|` (e.g. `Yaru \| gnome`). See [Icon themes](#icon-themes). |
| `font` | string | `Noto Sans` | Font specification used for all text in the bar and in the popups (see [Font specification](#font-specification)). |
| `color_shadow` | color | `00000060` | Color of the bar and popup shadows. |

#### Icon themes

Application icons are searched for in the following order:

1. The themes given by `icon_theme`, each followed by the themes that it inherits from.
2. The `hicolor` theme (where applications install their icons).
3. Icons that are not part of a theme (e.g. in `/usr/share/pixmaps`).
4. All other installed icon themes.

PNG and SVG icons are supported (SVG only if minibar was built with SVG support, which is the
default). Within a theme, a PNG icon that is at least as large as the requested size is preferred,
followed by an SVG icon, followed by a smaller PNG icon.

If a theme only has a PNG icon in a size that would have to be magnified by more than a third, the
search continues, and the small icon is only used if there is no better icon anywhere else. Themes
that are not installed are ignored.

SVG icons are rendered with a small built-in renderer that does not support all of SVG (e.g.
filters, masks, clip paths and text are ignored), so some icons may differ slightly from how they
look in other applications.

### `[bar]`

| Key | Type | Default | Description |
|-----|------|---------|-------------|
| `height` | integer (8..512) | `32` | Bar height in pixels. |
| `position` | string | `top` | Screen edge to place the bar at: `top` or `bottom`. Menus and the launcher open next to the bar. |
| `shadow_size` | integer (0..128) | `6` | Size of the shadow that the bar casts on the desktop, in pixels. The shadow is drawn below all windows (but above the wallpaper), so it is only visible where no window covers it. `0` disables the shadow. |
| `color_bg_top` | color | `181818ff` | Top color of the vertical background gradient. |
| `color_bg_bottom` | color | `101010ff` | Bottom color of the vertical background gradient. |
| `color_fg` | color | `eeeeeeff` | Foreground color used for all text in the bar. |
| `color_focus` | color | `443328ff` | Highlight color drawn behind a clickable widget when hovered by the mouse. |

### `[popup]`

These settings are used for popup menus, dialogs (including the authentication dialog), the
launcher, notification banners and the on-screen display.

| Key | Type | Default | Description |
|-----|------|---------|-------------|
| `scale` | integer (25..400) | `100` | Scale factor for popups, in percent. At `100` the popup text height is half of the bar height. |
| `color_bg_top` | color | `22201cf8` | Top color of the vertical background gradient. |
| `color_bg_bottom` | color | `282220f8` | Bottom color of the vertical background gradient. |
| `color_fg` | color | `eeeeeeff` | Text color. Disabled items and separators use a blend of this color and `color_bg_bottom`. |
| `color_focus` | color | `554433ff` | Highlight color of the hovered menu item or focused dialog button, and the frame color of text fields and dialog buttons. |
| `color_cover` | color | `00000080` | Color of the semi-transparent layer that covers all outputs while a dialog (e.g. the authentication dialog or a session confirmation dialog) or the launcher is open, blocking mouse input to other windows. Use `00000000` to disable the dimming. Clicking the cover closes the launcher or a confirmation dialog, but not the authentication dialog. Menus use a fully transparent cover (that does not cover the bar), so that clicking outside of a menu closes it. |
| `corner_radius` | integer (0..128) | `10` | Corner radius in pixels. `0` disables rounded corners. |
| `shadow_size` | integer (0..128) | `11` | Size of the box shadow around popups, in pixels. `0` disables shadows. |
| `detached` | boolean | `false` | Float popup menus detached from the bar with padding between the menu and the bar and display edges, and round all four corners. |

### `[launch]`

| Key | Type | Default | Description |
|-----|------|---------|-------------|
| `icon` | string | *(built-in)* | Custom icon for the launch widget: an icon theme name (e.g. `archlinux-logo`) or a path to a PNG or SVG file (absolute or starting with `~/`; SVG requires SVG support). Falls back to the built-in icon if empty or not found. |
| `menu` | string | *(curated set)* | Comma-separated list of launch menu entries (see below). |

### `[workspace]`

| Key | Type | Default | Description |
|-----|------|---------|-------------|
| `enabled` | boolean | `false` | Show the workspace indicator to the right of the launch widget. |
| `scale` | integer (10..100) | `70` | Scale factor for the workspace indicator, in percent. |

The workspace indicator requires a compositor that supports `ext-workspace-v1` (see [Compositor integration](integration.md#workspace-indicator-support)).

### `[clock]`

| Key | Type | Default | Description |
|-----|------|---------|-------------|
| `format` | string | `%x %H:%M` | [`strftime(3)`](https://man7.org/linux/man-pages/man3/strftime.3.html) format string controlling how the date and time are displayed. |
| `tool` | string | *(auto)* | Command launched by the "Calendar..." item of the calendar popup that opens when the clock is clicked (e.g. `foot -e calcurse`). Supports arguments. If empty, a fallback list is tried (gnome-calendar, merkuro-calendar, etc). |

### `[tray]`

The tray shows StatusNotifierItem applications (e.g. chat clients and media players) to the left of
the notification bell. It implements `org.kde.StatusNotifierWatcher` when no other watcher is
running, and otherwise registers as a host and shows the items of the existing watcher. Requires
D-Bus support.

| Key | Type | Default | Description |
|-----|------|---------|-------------|
| `enabled` | boolean | `true` | Show the tray. Read at startup only. |

Left-clicking an item activates it, middle-clicking it triggers the secondary action and
right-clicking it opens its context menu (a DBusMenu, if the item provides one, or the item's own
context menu otherwise). Scrolling sends a scroll event to the item.

### `[notifications]`

| Key | Type | Default | Description |
|-----|------|---------|-------------|
| `enabled` | boolean | `true` | Act as the desktop notification daemon. Read at startup only. |
| `color_critical` | color | `ff8866ff` | Bell color while there is an unread critical notification, and accent color of critical notification banners. |
| `show_banners` | boolean | `true` | Show new notifications as banners (small popups) next to the bar. |
| `banner_timeout` | integer (0..3600) | `5` | How long a banner is shown, in seconds, unless the sending application asks for another duration. `0` keeps banners until they are clicked. |

The notification daemon implements `org.freedesktop.Notifications`. A bell with the number of
unread notifications is shown to the right of the clock. Ignored (logged) if another notification
daemon is already running. Requires D-Bus support.

### `[brightness]`

The brightness widget is shown when the system has a backlight with a readable brightness
attribute (e.g. a laptop).

| Key | Type | Default | Description |
|-----|------|---------|-------------|
| `step` | integer (1..100) | `5` | Brightness change (in percent) of each mouse wheel step when scrolling over the widget, and of each step of the brightness slider in the widget menu (wheel, left/right keys). |
| `show_percent` | boolean | `false` | Show the brightness percentage next to the sun icon. |

### `[audio]`

| Key | Type | Default | Description |
|-----|------|---------|-------------|
| `step` | integer (1..100) | `5` | Volume change (in percent) of each mouse wheel step when scrolling over the widget, and of each step of the volume sliders in the widget menu (wheel, left/right keys). |
| `max_volume` | integer (1..150) | `100` | Highest volume (in percent) that the widget sets, for the output and the input. |
| `show_percent` | boolean | `false` | Show the volume percentage next to the speaker icon. |
| `cue_enabled` | boolean | `true` | Play a short audible cue when the output volume is changed from the widget. |
| `tool` | string | *(auto)* | Command launched by the widget's "Sound Settings..." menu (e.g. `pavucontrol`). Supports arguments. If empty, a fallback list is tried (pavucontrol, pwvucontrol, etc). |

### `[bluetooth]`

| Key | Type | Default | Description |
|-----|------|---------|-------------|
| `tool` | string | *(auto)* | Command launched by the widget's "Bluetooth Settings..." menu (e.g. `blueman-manager`). Supports arguments. If empty, a fallback list is tried (blueman-manager, blueberry, etc). |

The bluetooth widget is only shown when there is a bluetooth adapter. It requires D-Bus support
and BlueZ.

### `[network]`

| Key | Type | Default | Description |
|-----|------|---------|-------------|
| `color_no_internet` | color | `bb9980ff` | Widget color when connected but internet is unreachable. |
| `show_ssid` | boolean | `false` | Show the Wi-Fi SSID next to the network icon. |
| `tool` | string | *(auto)* | Command launched by the widget's "Network Settings..." menu (e.g. `nm-connection-editor`). Supports arguments. If empty, a fallback list is tried (nm-connection-editor, connman-gtk, etc). |

### `[battery]`

| Key | Type | Default | Description |
|-----|------|---------|-------------|
| `color_charging` | color | `44ff44ff` | Widget color when the battery is charging. |
| `color_low` | color | `ff8866ff` | Widget color when the battery charge is low. |
| `show_percent` | boolean | `false` | Show the battery charge percentage. |

The battery widget is only shown when there is a battery.

### `[session]`

| Key | Type | Default | Description |
|-----|------|---------|-------------|
| `lock_tool` | string | *(auto)* | Command launched by the widget's "Lock Screen" menu (e.g. `swaylock --color 404040`). Supports arguments. If empty, a fallback list is tried (swaylock, waylock, etc). |

Without D-Bus support, the "Suspend", "Restart" and "Power Off" menu items use `systemctl` (systemd)
or `loginctl` (elogind), and are hidden if neither is installed.

### `[launcher]`

| Key | Type | Default | Description |
|-----|------|---------|-------------|
| `visible_rows` | integer (1..100) | `8` | Number of search result rows to display. |
| `max_results` | integer (1..999) | `16` | Maximum number of search results. |
| `icon_scale` | integer (10..1000) | `300` | Scale factor for the icons, in percent. At `100` an icon is as high as a line of text. |
| `recent_apps` | integer (0..32) | `8` | Number of icons for the most frequently and recently launched applications (`0` hides the row). |

Below the search results, the launcher shows the name of the selected search result or recent
application, followed by the command that it runs and how it is packaged (if it is a Flatpak or
Snap application), for example `Terminal (ptyxis)` or `Firefox (firefox, Snap)`. This helps telling
applications with the same name apart.

The program launch history keeping track of recently lauched apps is kept in `$XDG_STATE_HOME/minibar/launch_history` (default `~/.local/state/minibar/launch_history`)

### `[polkit]`

| Key | Type | Default | Description |
|-----|------|---------|-------------|
| `enabled` | boolean | `true` | Act as the [polkit](https://github.com/polkit-org/polkit) authentication agent for the login session, so that e.g. `pkexec` can ask for a password. Ignored (a warning is logged) if another agent is already registered for the session. Requires D-Bus support. Read at startup only. |

### `[osd]`

| Key | Type | Default | Description |
|-----|------|---------|-------------|
| `enabled` | boolean | `true` | Show the on-screen display (OSD) when the volume, the mute state or the brightness changes (see [media keys](integration.md#media-keys)). |


### Font specification

The `font` value is a prioritized list of font items separated by `|`. Each item is a source
followed by optional, `:`-separated attributes:

```text
font   = item ( "|" item )*
item   = source ( ":" attribute )*
source = family-name | font-file-path | generic-alias
attr   = bold | italic | oblique | <weight-name> | <integer> "%"
```

Whitespace around `|` and `:` is trimmed, so family names may contain spaces. Attributes are
case-insensitive and may be given in any order.

| Attribute | Meaning |
|-----------|---------|
| `italic`, `oblique` | Request an italic/oblique face. |
| `<weight-name>` | Request a weight: `thin` (100), `extralight`/`ultralight` (200), `light` (300), `regular`/`normal` (400), `medium` (500), `semibold`/`demibold` (600), `bold` (700), `extrabold`/`ultrabold` (800) or `black`/`heavy` (900). |
| `<integer>%` | Scale the nominal font size (e.g. `120%`). Default `100%`. |

The style and scale are opt-in per item. If the selected family has no face with the requested
style, minibar synthesizes bold and/or italic with FreeType.

The following generic font family aliases are supported, and are automatically mapped to a
suitable font as found on the system:

* `sans`, `sans-serif` - e.g. Noto Sans, DejaVu Sans.
* `serif` - e.g. Noto Serif, DejaVu Serif.
* `monospace`, `mono` - e.g. Noto Sans Mono, Liberation Mono.

A source that contains a `/` is treated as a font file path. A literal font whose family is named
`sans`, `serif`, etc. can be selected by file path.

The first item that can be loaded is used. If a family is missing, the next item is tried, and
if the whole list fails, minibar falls back to the `sans` list so the bar always gets a font.

Examples:

```ini
[main]
font = DejaVu Sans:bold:italic:120% | Clear Sans | Nimbus Sans | sans
font = Fira Code:110% | monospace
font = Noto Serif:italic | serif
font = /usr/share/fonts/TTF/MyFont.ttf:bold:115% | sans
```

### `launch.menu` syntax

The `menu` value is a comma-separated list of entries. Each entry is either the filename of a
`.desktop` file (e.g. `firefox.desktop`) or a shell command. Entries are tried in order — the
launch menu will contain one item per comma-separated entry.

Within a single entry, pipe (`|`) characters separate alternative `.desktop` files or shell
commands. minibar tests each alternative in order and uses the first one that is installed on
the system. This allows specifying a preferred application with graceful fallbacks.

For shell command entries, you may append `:Name` to set a custom display name in the menu.
If omitted, the command itself is used as the label.

Specifying `-` as an entry inserts a visual separator.

If none of the alternatives for an entry are available, that entry is omitted from the menu.

The menu always starts with "Launch..." (the application search) and "Find Files..." (the
home-folder fuzzy file search) items and ends with an "About..." item, which shows the minibar
version and information about the computer.

The default value is a curated set covering common desktop categories: web browser, terminal,
text editor, file manager, calculator, office applications and graphics applications.

## Themes and includes

The `include` key in the `[main]` section loads another INI file, with the same format as the
configuration file. This is typically used for selecting a theme (a file containing colors and
fonts), which makes it easy to switch between e.g. a light and a dark theme by changing a single
line.

The included file is loaded at the point where `include` appears. Keys before it may be overridden
by the included file, and keys after it override the included settings, so put `[main]` with
`include` at the top of the file. For instance:

```ini
[main]
include = light       # The "light" theme.
include = colors.ini  # A file next to this configuration file.

[bar]
height = 40           # Overrides the theme.
```

`include` may be given several times, and included files may include other files (up to 8 levels).
Each file has its own section scope, so the sections of an included file do not affect the file
that includes it.

The `include` value is interpreted as follows:

- If it contains a `/` or ends with `.ini`, it is the path of a file. A relative path is relative
  to the directory of the file that contains the `include` key.
- Otherwise, it is the name of a theme, which is loaded from the first existing `<name>.ini` file
  in the following directories:
  1. `$MINIBAR_THEMEDIR`, if set (e.g. `MINIBAR_THEMEDIR=themes build/src/app/minibar` uses the
     themes from the source tree without installing them)
  2. `$XDG_CONFIG_HOME/minibar/themes` (falling back to `~/.config/minibar/themes`)
  3. `$XDG_DATA_HOME/minibar/themes` (falling back to `~/.local/share/minibar/themes`)
  4. `minibar/themes` in each of the `$XDG_DATA_DIRS` (falling back to
     `/usr/local/share:/usr/share`)
  5. The install directory (`<prefix>/share/minibar/themes`)

minibar comes with the following themes:

| Name | Description |
|------|-------------|
| `dark` | Dark theme (same as the default settings). |
| `light` | Light theme. |

## Example

```ini
[main]
include       = dark

font          = Noto Sans

[bar]
height          = 28
color_bg_top    = 1a1a2e
color_bg_bottom = 16213e
color_fg        = e0e0e0
color_focus     = 2a2a4e

[popup]
scale           = 120
color_bg_top    = f0f0f0f0
color_bg_bottom = fafafafa
color_fg        = 3d3d3d
color_focus     = d8d8d8
color_cover     = 00000060
corner_radius   = 8

[launch]
menu = firefox.desktop | chromium.desktop, \
       kitty.desktop | Alacritty.desktop, \
       pcmanfm.desktop, \
       -, \
       foot htop:Process Monitor

[clock]
format        = %a %Y-%m-%d  %H:%M

[notifications]
enabled            = true
color_critical     = ff5555
banner_timeout     = 8

[battery]
color_charging = 50fa7b
color_low      = ff5555
show_percent   = true

[network]
color_no_internet  = ffb86c
show_ssid          = true

[polkit]
enabled            = true
```
