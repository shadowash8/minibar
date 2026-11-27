#------------------------------------------------------------------------------
# Notification banners (popups).
#------------------------------------------------------------------------------

minibar_banner_deps = [
  minibar_base_dep,
  minibar_config_dep,
  minibar_gfx_dep,
  minibar_input_dep,
  minibar_notify_dep,
  minibar_text_dep,
  minibar_ui_dep,
  minibar_wayland_dep,
  wayland_client_dep,
  wayland_proto_dep]

minibar_banner_inc = include_directories('include')

minibar_banner_lib = static_library(
  'minibar_banner',
  files(
    'banner.c',
  ),
  include_directories: minibar_banner_inc,
  dependencies: minibar_banner_deps,
  c_args: extra_warnings,
)

minibar_banner_dep = declare_dependency(
  link_with: minibar_banner_lib,
  include_directories: minibar_banner_inc,
  dependencies: minibar_banner_deps,
)
