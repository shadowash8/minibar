#------------------------------------------------------------------------------
# Wayland.
#------------------------------------------------------------------------------

minibar_wayland_deps = [
  minibar_base_dep,
  minibar_gfx_dep,
  tllist_dep,
  wayland_client_dep]

minibar_wayland_inc = include_directories('include')

minibar_wayland_lib = static_library(
  'minibar_wayland',
  files(
    'popup_frame.c',
    'scale.c',
    'shm.c',
  ),
  include_directories: minibar_wayland_inc,
  dependencies: minibar_wayland_deps,
  c_args: extra_warnings,
)

minibar_wayland_dep = declare_dependency(
  link_with: minibar_wayland_lib,
  include_directories: minibar_wayland_inc,
  dependencies: minibar_wayland_deps,
)
