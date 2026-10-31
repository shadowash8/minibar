#------------------------------------------------------------------------------
# System integration.
#------------------------------------------------------------------------------

minibar_system_deps = [minibar_base_dep]

minibar_system_lib = static_library(
  'minibar_system',
  files(
    'ipc.c', 'ipc.h',
    'sys_utils.c', 'sys_utils.h',
  ),
  include_directories: src_inc,
  dependencies: minibar_system_deps,
  c_args: extra_warnings,
)

minibar_system_dep = declare_dependency(
  link_with: minibar_system_lib,
  include_directories: src_inc,
  dependencies: minibar_system_deps,
)
