#------------------------------------------------------------------------------
# Application configuration.
#------------------------------------------------------------------------------

minibar_config_deps = [minibar_base_dep]

minibar_config_inc = include_directories('include')

minibar_config_lib = static_library(
  'minibar_config',
  files(
    'config.c',
  ),
  include_directories: minibar_config_inc,
  dependencies: minibar_config_deps,
  c_args: extra_warnings + size_optimize_flags,
)

minibar_config_dep = declare_dependency(
  link_with: minibar_config_lib,
  include_directories: minibar_config_inc,
  dependencies: minibar_config_deps,
)
