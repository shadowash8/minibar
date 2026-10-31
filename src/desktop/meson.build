#------------------------------------------------------------------------------
# Desktop entry logic (system installed applications discovery).
#------------------------------------------------------------------------------

minibar_desktop_deps = [minibar_base_dep, minibar_system_dep]

minibar_desktop_lib = static_library(
  'minibar_desktop',
  files(
    'desktop_database.c', 'desktop_database.h',
    'desktop_entry.c', 'desktop_entry.h',
  ),
  include_directories: src_inc,
  dependencies: minibar_desktop_deps,
  c_args: extra_warnings,
)

minibar_desktop_dep = declare_dependency(
  link_with: minibar_desktop_lib,
  include_directories: src_inc,
  dependencies: minibar_desktop_deps,
)
