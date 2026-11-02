#------------------------------------------------------------------------------
# User input logic.
#------------------------------------------------------------------------------

minibar_input_deps = [minibar_base_dep, xkbcommon_dep]

minibar_input_inc = include_directories('include')

minibar_input_lib = static_library(
  'minibar_input',
  files(
    'key_repeat.c',
    'keyboard.c',
  ),
  include_directories: minibar_input_inc,
  dependencies: minibar_input_deps,
  c_args: extra_warnings + size_optimize_flags,
)

minibar_input_dep = declare_dependency(
  link_with: minibar_input_lib,
  include_directories: minibar_input_inc,
  dependencies: minibar_input_deps,
)
