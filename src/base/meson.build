#------------------------------------------------------------------------------
# Base utilities.
#------------------------------------------------------------------------------

minibar_base_deps = [intl_dep]

minibar_base_lib = static_library(
  'minibar_base',
  files(
    'hash_map.h',
    'hash_utils.h',
    'i18n.h',
    'ini.c', 'ini.h',
    'log.c', 'log.h',
    'string_utils.c', 'string_utils.h',
    'time_utils.h',
  ),
  include_directories: src_inc,
  dependencies: minibar_base_deps,
  c_args: extra_warnings,
)

minibar_base_dep = declare_dependency(
  link_with: minibar_base_lib,
  include_directories: src_inc,
  dependencies: minibar_base_deps,
)
