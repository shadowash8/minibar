#------------------------------------------------------------------------------
# Widgets library.
#------------------------------------------------------------------------------

minibar_widgets_lib = static_library(
  'minibar_widgets',
  files(
    'battery_widget.c', 'battery_widget.h',
    'clock_widget.c', 'clock_widget.h',
    'launch_widget.c', 'launch_widget.h',
    'network_widget.c', 'network_widget.h',
    'power_widget.c', 'power_widget.h',
  ),
  include_directories: src_inc,
  dependencies: [
    minibar_ui_dep,
    minibar_base_dep,
    minibar_system_dep,
    minibar_config_dep,
    minibar_desktop_dep,
    minibar_input_dep,
    version_dep,
    dbus],
  c_args: extra_warnings,
)

minibar_widgets_dep = declare_dependency(
  link_with: minibar_widgets_lib,
  include_directories: src_inc,
  dependencies: [
    minibar_ui_dep,
    minibar_base_dep,
    minibar_system_dep,
    minibar_config_dep,
    minibar_desktop_dep,
    minibar_input_dep],
)
