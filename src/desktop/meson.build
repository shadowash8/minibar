#------------------------------------------------------------------------------
# Desktop entry logic (system installed applications discovery).
#------------------------------------------------------------------------------

minibar_desktop_deps = [minibar_base_dep, minibar_system_dep]

minibar_desktop_inc = include_directories('include')

minibar_desktop_lib = static_library(
  'minibar_desktop',
  files(
    'desktop_database.c',
    'desktop_entry.c',
    'launch_history.c',
  ),
  include_directories: minibar_desktop_inc,
  dependencies: minibar_desktop_deps,
  c_args: extra_warnings + size_optimize_flags,
)

minibar_desktop_dep = declare_dependency(
  link_with: minibar_desktop_lib,
  include_directories: minibar_desktop_inc,
  dependencies: minibar_desktop_deps,
)
