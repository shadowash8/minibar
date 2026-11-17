#------------------------------------------------------------------------------
# Base utilities.
#------------------------------------------------------------------------------

minibar_base_deps = [intl_dep]

minibar_base_inc = include_directories('include')

minibar_base_lib = static_library(
  'minibar_base',
  files(
    'deferred.c',
    'fd_watch.c',
    'ini.c',
    'job.c',
    'log.c',
    'string_utils.c',
    'wake.c',
  ),
  include_directories: minibar_base_inc,
  dependencies: minibar_base_deps,
  c_args: extra_warnings,
)

minibar_base_dep = declare_dependency(
  link_with: minibar_base_lib,
  include_directories: minibar_base_inc,
  dependencies: minibar_base_deps,
)
