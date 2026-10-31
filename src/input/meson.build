#------------------------------------------------------------------------------
# User input logic.
#------------------------------------------------------------------------------

minibar_input_deps = [minibar_base_dep, xkbcommon_dep]

minibar_input_lib = static_library(
  'minibar_input',
  files(
    'events.h',
    'key_repeat.c', 'key_repeat.h',
    'keyboard.c', 'keyboard.h',
  ),
  include_directories: src_inc,
  dependencies: minibar_input_deps,
  c_args: extra_warnings,
)

minibar_input_dep = declare_dependency(
  link_with: minibar_input_lib,
  include_directories: src_inc,
  dependencies: minibar_input_deps,
)
