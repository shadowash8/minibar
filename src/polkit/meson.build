#------------------------------------------------------------------------------
# Polkit authentication agent (requires D-Bus).
#------------------------------------------------------------------------------

minibar_polkit_deps = [
  minibar_base_dep,
  dbus_dep]

minibar_polkit_inc = include_directories('include')

minibar_polkit_lib = static_library(
  'minibar_polkit',
  files(
    'polkit_agent.c',
    'polkit_helper.c',
  ),
  include_directories: minibar_polkit_inc,
  dependencies: minibar_polkit_deps,
  c_args: extra_warnings + size_optimize_flags,
)

minibar_polkit_dep = declare_dependency(
  link_with: minibar_polkit_lib,
  include_directories: minibar_polkit_inc,
  dependencies: minibar_polkit_deps,
)
