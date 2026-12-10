#------------------------------------------------------------------------------
# System integration.
#------------------------------------------------------------------------------

minibar_system_deps = [
  minibar_base_dep,
  minibar_sound_dep,
  tllist_dep,
  wayland_client_dep,
  wayland_proto_dep]

# Select which audio mixer solution to use. PulseAudio takes precedence over
# PipeWire, since it uses slightly less memory.
if pulseaudio_dep.found()
  audio_mixer_sources = files('audio_mixer_pulseaudio.c')
  minibar_system_deps += [pulseaudio_dep]
elif pipewire_dep.found()
  audio_mixer_sources = files('audio_mixer_pipewire.c')
  minibar_system_deps += [pipewire_dep, math_dep]
else
  # Fall back to a command-line based solution.
  audio_mixer_sources = files('audio_mixer_cmd.c')
endif

# The services that track a daemon over D-Bus share the connection handling.
dbus_sources = []
if dbus_dep.found()
  dbus_sources = files('dbus_source.c')
endif

# Select the bluetooth backend. BlueZ is controlled via D-Bus.
if dbus_dep.found()
  bluetooth_sources = files('bluetooth_bluez.c')
  minibar_system_deps += [dbus_dep]
else
  bluetooth_sources = files('bluetooth_none.c')
endif

# Select the performance profile backend. Power Profiles Daemon is controlled via D-Bus.
if dbus_dep.found()
  performance_profile_sources = files('performance_profile_dbus.c')
  minibar_system_deps += [dbus_dep]
else
  performance_profile_sources = files('performance_profile_none.c')
endif

# Select the system tray backend. StatusNotifierItem is served over D-Bus.
if dbus_dep.found()
  systray_sources = files('systray_dbus.c')
  minibar_system_deps += [dbus_dep]
else
  systray_sources = files('systray_none.c')
endif

# The network monitor. NetworkManager is controlled via D-Bus.
network_sources = files('network.c', 'network_rtnetlink.c')
if dbus_dep.found()
  network_sources += files('network_nm.c')
endif
minibar_system_deps += [version_dep]

minibar_system_inc = include_directories('include')

minibar_system_lib = static_library(
  'minibar_system',
  audio_mixer_sources,
  bluetooth_sources,
  dbus_sources,
  network_sources,
  performance_profile_sources,
  systray_sources,
  files(
    'battery.c',
    'brightness.c',
    'ipc.c',
    'logind.c',
    'sys_info.c',
    'sys_utils.c',
    'uevent.c',
    'wall_clock.c',
    'wayland_peer.c',
    'workspace.c',
  ),
  include_directories: minibar_system_inc,
  dependencies: minibar_system_deps,
  c_args: extra_warnings,
)

minibar_system_dep = declare_dependency(
  link_with: minibar_system_lib,
  include_directories: minibar_system_inc,
  dependencies: minibar_system_deps,
)
