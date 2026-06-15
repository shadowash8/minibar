# minibar configuration

minibar is configured through INI files, merged from a system-wide and a per-user
configuration. The system-wide configuration is loaded from the first existing file in
`$XDG_CONFIG_DIRS` (looking for `minibar/minibar.ini` in each colon-separated directory),
falling back to `/etc/minibar/minibar.ini` if `$XDG_CONFIG_DIRS` is not set. The user
configuration is located at `$XDG_CONFIG_HOME/minibar/minibar.ini`, falling back to
`~/.config/minibar/minibar.ini` if `$XDG_CONFIG_HOME` is not set. Keys defined in the user
configuration override the system configuration.

## INI file format

The file uses a simple INI syntax:

- **Sections** are declared with `[section_name]`.
- **Key/value pairs** use `key = value`. Whitespace around the key and value is ignored.
- **String values** may optionally be enclosed in `"double"` or `'single'` quotes. Quoted strings
  preserve interior whitespace exactly.
- **Comments** start with `#` and extend to the end of the line.

## Color format

Color values are hexadecimal strings encoding an RGBA color. The `0x`/`0X` prefix is accepted but
optional. The following lengths are supported:

| Length | Meaning | Example |
|--------|---------|---------|
| 3 hex digits | RGB (shorthand — each digit is doubled, alpha = `ff`) | `1a2` → `#1122aaff` |
| 4 hex digits | RGBA shorthand (each digit is doubled) | `1a2f` → `#1122aaff` |
| 6 hex digits | RRGGBB (alpha = `ff`) | `eaeaea` → `#eaeaeaff` |
| 8 hex digits | RRGGBBAA | `eaeaeaff` |

## Boolean format

Boolean values accept `true`, `yes`, `on`, or `1` (case-insensitive) as **true**. Any other value
is treated as **false**.

## Parameters

### `[theme]`

| Key | Type | Default | Description |
|-----|------|---------|-------------|
| `font` | string | `Noto Sans` | Font family name or path to a font file used for all text in the bar. |
| `height` | integer | `32` | Bar height in pixels. |
| `color_bg1` | color | `111111ff` | Top color of the vertical background gradient. |
| `color_bg2` | color | `151515ff` | Bottom color of the vertical background gradient. |
| `color_fg` | color | `eaeaeaff` | Foreground color used for all text. |

### `[clock]`

| Key | Type | Default | Description |
|-----|------|---------|-------------|
| `date_fmt` | string | `%Y-%m-%d %H:%M:%S` | [`strftime(3)`](https://man7.org/linux/man-pages/man3/strftime.3.html) format string controlling how the date and time are displayed. |

### `[battery]`

| Key | Type | Default | Description |
|-----|------|---------|-------------|
| `color_charging` | color | `44ff44ff` | Widget color when the battery is charging. |
| `color_low` | color | `ff8866ff` | Widget color when the battery charge is low. |
| `show_percent` | boolean | `true` | Show the battery charge percentage. |

### `[network]`

| Key | Type | Default | Description |
|-----|------|---------|-------------|
| `color_none` | color | `80a0b0ff` | Widget color when no network interface is present. |
| `color_no_internet` | color | `bb9980ff` | Widget color when connected but internet is unreachable. |
| `show_ssid` | boolean | `true` | Show the Wi-Fi SSID next to the network icon. |
| `tool` | string | *(auto)* | Command to launch when clicking the widget (e.g. `gnome-control-center network`). Supports arguments. If empty, a fallback list is tried: nm-connection-editor, gnome-control-center, kdeconnect-settings, connman-gtk, etc. |

## Example

```ini
[theme]
font          = Noto Sans
height        = 28
color_bg1     = 1a1a2e
color_bg2     = 16213e
color_fg      = e0e0e0

[clock]
date_fmt      = %a %Y-%m-%d  %H:%M

[battery]
color_charging = 50fa7b
color_low      = ff5555
show_percent   = true

[network]
color_none         = 6272a4
color_no_internet  = ffb86c
show_ssid          = true
```
