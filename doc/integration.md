# Integration

## Compositor integration

minibar works with any Wayland compositor that supports the `wlr-layer-shell-unstable-v1` and
`viewporter` protocols. The integration is the same for all of them:

1. Start `minibar` when the compositor starts, instead of the bar or panel that the compositor
   starts by default (if any).
2. Optionally bind keys to `minibar --toggle <ui-item>` (see
   [Controlling minibar](#controlling-minibar)).

A polkit agent (e.g. `polkit-gnome` or `hyprpolkitagent`) or a notification daemon (e.g. `mako` or
`dunst`) does not have to be started, since minibar provides both.

Compositors that support layer rules can match the minibar surfaces by their layer-shell
namespaces: `minibar` (the bar), `minibar-menu`, `minibar-launcher`, `minibar-dialog`,
`minibar-notification` (notification popups), `minibar-osd` (the on-screen display) and
`minibar-cover` (the layer that dims the screen behind a dialog or the launcher).

The sections below show minimal examples for some compositors. The key bindings are only
suggestions. Please refer to the official documentation of your compositor for more accurate
and up to date information.

### Hyprland integration

Add the following to `~/.config/hypr/hyprland.conf`:

```ini
exec-once = minibar

# Open the quick-launch dialog with Super+D, and the launch menu by tapping the Super key.
bind = SUPER, D, exec, minibar --toggle launcher
bindr = SUPER, SUPER_L, exec, minibar --toggle launch-menu
```

Remove other `exec-once` lines that start a bar (e.g. `waybar`).

### labwc integration

Start minibar from `~/.config/labwc/autostart`, which is a shell script, so the command must be
run in the background:

```sh
minibar >/dev/null 2>&1 &
```

Add key bindings to the `<keyboard>` section of `~/.config/labwc/rc.xml`:

```xml
<keyboard>
  <default />
  <!-- Open the quick-launch dialog by tapping the Super key. -->
  <keybind key="Super_L" onRelease="yes">
    <action name="Execute" command="minibar --toggle launcher" />
  </keybind>
  <!-- Open the session menu with Super+Escape. -->
  <keybind key="W-Escape">
    <action name="Execute" command="minibar --toggle session-menu" />
  </keybind>
</keyboard>
```

Run `labwc --reconfigure` to apply changes to `rc.xml`. The `autostart` file is only read when
labwc starts.

### Sway integration

Add the following to `~/.config/sway/config`, and remove the `bar { ... }` block (which starts
swaybar):

```
exec minibar

# Open the quick-launch dialog with Mod+D, and the session menu with Mod+Shift+E.
bindsym $mod+d exec minibar --toggle launcher
bindsym $mod+Shift+e exec minibar --toggle session-menu
```

The default Sway configuration already binds these keys (to the menu program and to the exit
prompt), so replace those bindings.

### river integration

This applies to river 0.3 (river-classic), which is configured with `riverctl` from the
`~/.config/river/init` script. Add the following to it, before the line that starts the layout
generator (e.g. `rivertile`):

```sh
# Open the quick-launch dialog with Super+D, and the session menu with Super+Shift+E.
riverctl map normal Super D spawn 'minibar --toggle launcher'
riverctl map normal Super+Shift E spawn 'minibar --toggle session-menu'

riverctl spawn minibar
```

### Wayfire integration

Add the following to `~/.config/wayfire.ini`:

```ini
[autostart]
bar = minibar
# Do not start wf-panel, wf-dock and wf-background.
autostart_wf_shell = false

[command]
# Open the quick-launch dialog with Super+D.
binding_launcher = <super> KEY_D
command_launcher = minibar --toggle launcher
```

The `command` and `autostart` plugins must be enabled (they are listed in `plugins` in the `[core]`
section by default). With `autostart_wf_shell = false`, a wallpaper program such as `wf-background`
has to be started with its own entry in `[autostart]` if it is wanted.

### Nauka integration

Add the following to `~/.config/nauka/nauka.conf`:

```ini
run minibar

# Open the quick-launch dialog with Super+D, and the launch menu by tapping the Super key.
keybind super d run "minibar --toggle launcher"
keybind super l run "minibar --toggle launch-menu"
```

Remove other `exec-once` lines that start a bar (e.g. `waybar`).

### Workspace indicator support

The optional workspace indicator (see `workspace.enabled` in the
[configuration](config.md#workspace)) uses the `ext-workspace-v1` protocol, which is supported
by recent versions of Hyprland, labwc, Sway, Wayfire and Nauka (with ext-workspace plugin).

Compositors with dynamic workspaces only report existing workspaces, so the number of rectangles
changes as workspaces are created and removed.

## Controlling minibar

Passing `--toggle <ui-item>` sends a command to the running instance, asking it to toggle a UI
item: if the item is open it is closed, otherwise it is opened ready for keyboard navigation.
`<ui-item>` is one of:

- `launch-menu`: the launch menu.
- `clock-menu`: the calendar popup of the clock.
- `notify-menu`: the notifications list (only while minibar is the notification daemon).
- `network-menu`: the network menu.
- `bluetooth-menu`: the bluetooth menu (only while there is a bluetooth adapter).
- `audio-menu`: the audio volume menu (only while an audio backend is available).
- `brightness-menu`: the brightness menu (only while the brightness can be changed).
- `battery-menu`: the battery menu (only while there is a battery present).
- `session-menu`: the session menu.
- `launcher`: the quick-launch dialog.
- `file-launcher`: the home-folder fuzzy file search dialog.

If no instance is running, the command does nothing and minibar exits successfully.

This is intended to be bound to a global compositor key binding, for example in labwc's `rc.xml`:

```xml
    <keybind key="Super_L" onRelease="yes">
      <action name="Execute" command="minibar --toggle launcher" />
    </keybind>
```

### Media keys

The audio output volume, the audio input (microphone) volume and the screen brightness of the
running instance can be changed from the command line, which is intended for the media keys of the
keyboard:

- `--volume <arg>`: the volume of the default audio output.
- `--mic <arg>`: the volume of the default audio input.
- `--brightness <arg>`: the screen brightness.

`<arg>` is `up` or `down` (change by `audio.step` or `brightness.step`, see the
[configuration](config.md)), `+N` or `-N` (change by N percent), `N` (set to N percent, 0-100) or
`toggle-mute` (`--volume` and `--mic` only). The volume never goes above `audio.max_volume`, and
the brightness never goes below 1 %. An invalid argument is an error, and if no instance is
running, the command does nothing and minibar exits successfully.

Each change is shown briefly in an on-screen display (OSD) near the bottom of the screen, which is
also shown over fullscreen windows. The OSD is also shown when the volume, the mute state or the
brightness is changed by another program (e.g. `pavucontrol`) or by the firmware, but not for
changes that are made in minibar itself (e.g. with the mouse wheel over a widget). The OSD can be
turned off with `osd.enabled` in the [configuration](config.md#osd).

For example, in the `<keyboard>` section of labwc's `rc.xml`:

```xml
<keybind key="XF86AudioRaiseVolume">
  <action name="Execute" command="minibar --volume up" />
</keybind>
<keybind key="XF86AudioLowerVolume">
  <action name="Execute" command="minibar --volume down" />
</keybind>
<keybind key="XF86AudioMute">
  <action name="Execute" command="minibar --volume toggle-mute" />
</keybind>
<keybind key="XF86AudioMicMute">
  <action name="Execute" command="minibar --mic toggle-mute" />
</keybind>
<keybind key="XF86MonBrightnessUp">
  <action name="Execute" command="minibar --brightness up" />
</keybind>
<keybind key="XF86MonBrightnessDown">
  <action name="Execute" command="minibar --brightness down" />
</keybind>
```

In Sway (`--locked` makes the keys work while the screen is locked):

```
bindsym --locked XF86AudioRaiseVolume exec minibar --volume up
bindsym --locked XF86AudioLowerVolume exec minibar --volume down
bindsym --locked XF86AudioMute exec minibar --volume toggle-mute
bindsym --locked XF86AudioMicMute exec minibar --mic toggle-mute
bindsym --locked XF86MonBrightnessUp exec minibar --brightness up
bindsym --locked XF86MonBrightnessDown exec minibar --brightness down
```

In Hyprland (`bindel` repeats while the key is held, and works while the screen is locked):

```ini
bindel = , XF86AudioRaiseVolume, exec, minibar --volume up
bindel = , XF86AudioLowerVolume, exec, minibar --volume down
bindl = , XF86AudioMute, exec, minibar --volume toggle-mute
bindl = , XF86AudioMicMute, exec, minibar --mic toggle-mute
bindel = , XF86MonBrightnessUp, exec, minibar --brightness up
bindel = , XF86MonBrightnessDown, exec, minibar --brightness down
```

In Nauka:

```ini
keybind _ XF86AudioRaiseVolume run "minibar --volume up"
keybind _ XF86AudioLowerVolume run "minibar --volume down"
keybind _ XF86AudioMute run "minibar --volume toggle-mute"
keybind _ XF86AudioMicMute run "minibar --mic toggle-mute"
keybind _ XF86MonBrightnessUp run "minibar --brightness up"
keybind _ XF86MonBrightnessDown run "minibar --brightness down"
```

## External tools used by minibar

minibar does not depend on any external tools, but it uses the following tools and services when
they are installed. In general, menu items and widgets that lack their tool or service are left
out.

### Programs launched from the menus

Each of these menu items starts an external program. Unless a tool is given in the
[configuration](config.md), minibar uses the first program in the list that is found in `$PATH`.

| Menu item                                | Configuration key   | Programs that are tried                                                                                                                              |
| ---------------------------------------- | ------------------- | ---------------------------------------------------------------------------------------------------------------------------------------------------- |
| "Lock Screen" (session menu)             | `session.lock_tool` | `swaylock`, `waylock`                                                                                                                                |
| "Sound Settings..." (audio menu)         | `audio.tool`        | `pavucontrol`, `pwvucontrol`, `pavucontrol-qt`, `systemsettings kcm_pulseaudio`                                                                      |
| "Network Settings..." (network menu)     | `network.tool`      | `nm-connection-editor`, `lp-connection-editor`, `kdeconnect-settings`, `connman-gtk`, `xfce4-settings-manager`, `mate-network-properties`, `nm-tray` |
| "Bluetooth Settings..." (bluetooth menu) | `bluetooth.tool`    | `blueman-manager`, `blueberry`, `kcmshell6 kcm_bluetooth`, `overskride`                                                                              |
| "Calendar..." (clock menu)               | `clock.tool`        | `gnome-calendar`, `merkuro-calendar`, `korganizer`, `evolution -c calendar`                                                                          |

For example, to enable the "Lock Screen" item, install a Wayland screen lock tool such as
`swaylock` or `waylock`, or configure the lock tool of your preference:

```ini
[session]
lock_tool = swaylock --color 404040
```

### Audio command-line tools

When minibar is built without PipeWire and PulseAudio support, the audio widget controls the
volume with command-line tools instead. One of the following sets is required:

- `wpctl` and `pw-mon` (PipeWire with WirePlumber).
- `pactl` (PulseAudio or pipewire-pulse).

### System services

The following services are used over D-Bus (when minibar is built with D-Bus support):

| Service                                                                                                 | Used for                                                                                                                                                                                                                                                                                                                                          |
| ------------------------------------------------------------------------------------------------------- | ------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| NetworkManager                                                                                          | The WiFi network list, network control and internet connectivity status. Without it, the network widget only shows the wired and WiFi connection status.                                                                                                                                                                                          |
| BlueZ                                                                                                   | The bluetooth widget.                                                                                                                                                                                                                                                                                                                             |
| systemd-logind (or elogind)                                                                             | "Suspend", "Restart..." and "Power Off..." in the session menu (they do nothing without it), as a fallback for "Log Out...", which normally asks the compositor to exit, and for changing the screen brightness in the brightness widget (without logind, the backlight's sysfs attribute is written instead, which requires write access to it). |
| power-profiles-daemon (or another provider of `net.hadess.PowerProfiles`, such as TLP 1.9 or tuned-ppd) | The performance profile selection in the battery widget menu.                                                                                                                                                                                                                                                                                     |
| polkit                                                                                                  | The authentication agent, see [Polkit authentication](#polkit-authentication).                                                                                                                                                                                                                                                                    |

minibar also provides the desktop notification service itself, so a separate notification daemon
(such as `mako` or `dunst`) is not needed. If another notification daemon is already running,
minibar leaves it in charge. The notification service can be disabled in the
[configuration](config.md).

## Polkit authentication

When built with D-Bus support, minibar acts as the [polkit](https://github.com/polkit-org/polkit)
authentication agent for the login session, so that programs that require polkti authentication
can ask for a password (e.g. programs started via `pkexec`, such as `gparted`, or `gnome-disks`
for certain operatoins), without a separate agent such as `polkit-gnome` or `lxpolkit`.

If another agent is already registered for the session, minibar leaves it in charge. The agent
can be disabled in the [configuration](config.md).
