#------------------------------------------------------------------------------
# Application (not a reusable library).
#------------------------------------------------------------------------------

minibar_app_deps = [
  minibar_bar_dep,
  minibar_wayland_dep,
  minibar_base_dep,
  minibar_system_dep,
  minibar_config_dep,
  minibar_input_dep,
  minibar_text_dep,
  wayland_client,
  wayland_cursor,
  tllist,
  wl_proto_dep,
  version_dep]

executable(
  'minibar',
  files('main.c', 'output.c', 'output.h'),
  wl_proto_headers,
  include_directories: src_inc,
  dependencies: minibar_app_deps,
  c_args: extra_warnings,
  install: true,
)
