#------------------------------------------------------------------------------
# Launcher ui component.
#------------------------------------------------------------------------------

minibar_launcher_deps = [
  minibar_base_dep,
  minibar_config_dep,
  minibar_desktop_dep,
  minibar_gfx_dep,
  minibar_icons_dep,
  minibar_input_dep,
  minibar_system_dep,
  minibar_text_dep,
  minibar_ui_dep,
  minibar_wayland_dep,
  wayland_proto_dep]

minibar_launcher_inc = include_directories('include')

minibar_launcher_lib = static_library(
  'minibar_launcher',
  files(
    'launcher.c',
  ),
  include_directories: minibar_launcher_inc,
  dependencies: minibar_launcher_deps,
  c_args: extra_warnings + size_optimize_flags,
)

minibar_launcher_dep = declare_dependency(
  link_with: minibar_launcher_lib,
  include_directories: minibar_launcher_inc,
  dependencies: minibar_launcher_deps,
)
