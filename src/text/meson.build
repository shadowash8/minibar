#------------------------------------------------------------------------------
# Text rendering routines (software rendering).
#------------------------------------------------------------------------------

minibar_text_deps = [minibar_base_dep, minibar_gfx_dep, freetype_dep]

minibar_text_inc = include_directories('include')

minibar_text_lib = static_library(
  'minibar_text',
  files(
    'text_bidi.c',
    'text_renderer.c',
    'text_shaper.c',
  ),
  include_directories: minibar_text_inc,
  dependencies: minibar_text_deps,
  c_args: extra_warnings,
)

minibar_text_dep = declare_dependency(
  link_with: minibar_text_lib,
  include_directories: minibar_text_inc,
  dependencies: minibar_text_deps,
)
