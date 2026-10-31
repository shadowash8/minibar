#------------------------------------------------------------------------------
# Launcher ui component.
#------------------------------------------------------------------------------

minibar_launcher_lib = static_library(
  'minibar_launcher',
  files(
    'launcher.c', 'launcher.h',
  ),
  wl_proto_headers,  # TODO(m): Bake this into wl_proto_dep?
  include_directories: src_inc,
  dependencies: [
    minibar_ui_dep,
    minibar_base_dep,
    minibar_system_dep,
    minibar_config_dep,
    minibar_desktop_dep,
    minibar_gfx_dep,
    minibar_text_dep,
    minibar_icons_dep,
    minibar_input_dep,
    minibar_wayland_dep,
    wl_proto_dep],
  c_args: extra_warnings,
)

minibar_launcher_dep = declare_dependency(
  link_with: minibar_launcher_lib,
  include_directories: src_inc,
  dependencies: [
    minibar_ui_dep,
    minibar_base_dep,
    minibar_system_dep,
    minibar_config_dep,
    minibar_desktop_dep,
    minibar_gfx_dep,
    minibar_text_dep,
    minibar_icons_dep,
    minibar_input_dep,
    minibar_wayland_dep,
    wl_proto_dep],
)
