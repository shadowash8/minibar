#------------------------------------------------------------------------------
# Menu ui component.
#------------------------------------------------------------------------------

minibar_menu_deps = [
  minibar_base_dep,
  minibar_config_dep,
  minibar_gfx_dep,
  minibar_input_dep,
  minibar_text_dep,
  minibar_ui_dep,
  minibar_wayland_dep,
  wayland_client_dep,
  wayland_proto_dep]

minibar_menu_inc = include_directories('include')

minibar_menu_lib = static_library(
  'minibar_menu',
  files(
    'menu.c',
  ),
  include_directories: minibar_menu_inc,
  dependencies: minibar_menu_deps,
  c_args: extra_warnings + size_optimize_flags,
)

minibar_menu_dep = declare_dependency(
  link_with: minibar_menu_lib,
  include_directories: minibar_menu_inc,
  dependencies: minibar_menu_deps,
)
