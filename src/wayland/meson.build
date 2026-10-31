#------------------------------------------------------------------------------
# Wayland.
#------------------------------------------------------------------------------

minibar_wayland_deps = [
  minibar_base_dep,
  minibar_gfx_dep,
  tllist_dep,
  wayland_client_dep]

minibar_wayland_lib = static_library(
  'minibar_wayland',
  files(
    'shm.c', 'shm.h',
  ),
  include_directories: src_inc,
  dependencies: minibar_wayland_deps,
  c_args: extra_warnings,
)

minibar_wayland_dep = declare_dependency(
  link_with: minibar_wayland_lib,
  include_directories: src_inc,
  dependencies: minibar_wayland_deps,
)
