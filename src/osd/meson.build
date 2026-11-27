#------------------------------------------------------------------------------
# On-screen display (OSD).
#------------------------------------------------------------------------------

minibar_osd_deps = [
  minibar_base_dep,
  minibar_config_dep,
  minibar_gfx_dep,
  minibar_text_dep,
  minibar_ui_dep,
  minibar_wayland_dep,
  wayland_client_dep,
  wayland_proto_dep]

minibar_osd_inc = include_directories('include')

minibar_osd_lib = static_library(
  'minibar_osd',
  files(
    'osd.c',
  ),
  include_directories: minibar_osd_inc,
  dependencies: minibar_osd_deps,
  c_args: extra_warnings,
)

minibar_osd_dep = declare_dependency(
  link_with: minibar_osd_lib,
  include_directories: minibar_osd_inc,
  dependencies: minibar_osd_deps,
)
