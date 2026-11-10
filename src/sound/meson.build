#------------------------------------------------------------------------------
# Programmatic sound generation.
#------------------------------------------------------------------------------

minibar_sound_deps = [math_dep]

minibar_sound_inc = include_directories('include')

minibar_sound_lib = static_library(
  'minibar_sound',
  files(
    'sound.c',
    'sound_makers.c',
  ),
  include_directories: minibar_sound_inc,
  dependencies: minibar_sound_deps,
  c_args: extra_warnings + size_optimize_flags,
)

minibar_sound_dep = declare_dependency(
  link_with: minibar_sound_lib,
  include_directories: minibar_sound_inc,
  dependencies: minibar_sound_deps,
)
