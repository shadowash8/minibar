#------------------------------------------------------------------------------
# Widgets library.
#------------------------------------------------------------------------------

minibar_widgets_deps = [
  minibar_base_dep,
  minibar_config_dep,
  minibar_desktop_dep,
  minibar_gfx_dep,
  minibar_icons_dep,
  minibar_input_dep,
  minibar_notify_dep,
  minibar_sound_dep,
  minibar_system_dep,
  minibar_text_dep,
  minibar_ui_dep,
  version_dep]

minibar_widgets_inc = include_directories('include')

minibar_widgets_lib = static_library(
  'minibar_widgets',
  files(
    'audio_widget.c',
    'battery_widget.c',
    'bluetooth_widget.c',
    'brightness_widget.c',
    'clock_widget.c',
    'launch_widget.c',
    'network_widget.c',
    'notify_widget.c',
    'session_widget.c',
    'tray_widget.c',
    'workspace_widget.c',
  ),
  include_directories: minibar_widgets_inc,
  dependencies: minibar_widgets_deps,
  c_args: extra_warnings,
)

minibar_widgets_dep = declare_dependency(
  link_with: minibar_widgets_lib,
  include_directories: minibar_widgets_inc,
  dependencies: minibar_widgets_deps,
)
