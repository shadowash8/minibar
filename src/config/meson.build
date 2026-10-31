#------------------------------------------------------------------------------
# Application configuration.
#------------------------------------------------------------------------------

minibar_config_deps = [minibar_base_dep]

minibar_config_lib = static_library(
  'minibar_config',
  files(
    'config.c', 'config.h',
  ),
  include_directories: src_inc,
  dependencies: minibar_config_deps,
  c_args: extra_warnings,
)

minibar_config_dep = declare_dependency(
  link_with: minibar_config_lib,
  include_directories: src_inc,
  dependencies: minibar_config_deps,
)
