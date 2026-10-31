#------------------------------------------------------------------------------
# Text rendering routines (software rendering).
#------------------------------------------------------------------------------

minibar_text_deps = [minibar_base_dep, minibar_gfx_dep, freetype_dep]

minibar_text_lib = static_library(
  'minibar_text',
  files(
    'text_bidi.c', 'text_bidi.h',
    'text_renderer.c', 'text_renderer.h',
    'text_shaper.c', 'text_shaper.h', 'text_shaper_luts.h',
  ),
  include_directories: src_inc,
  dependencies: minibar_text_deps,
  c_args: extra_warnings,
)

minibar_text_dep = declare_dependency(
  link_with: minibar_text_lib,
  include_directories: src_inc,
  dependencies: minibar_text_deps,
)
