#------------------------------------------------------------------------------
# Text rendering routines (software rendering).
#------------------------------------------------------------------------------

minibar_text_deps = [minibar_base_dep, minibar_gfx_dep, freetype_dep]

minibar_text_inc = include_directories('include')

# Hot code paths (text rendering) are optimized for speed.
minibar_text_speed_lib = static_library(
  'minibar_text_speed',
  files(
    'text_renderer.c',
  ),
  include_directories: minibar_text_inc,
  dependencies: minibar_text_deps,
  c_args: extra_warnings,
  override_options: speed_override_options,
)

minibar_text_lib = static_library(
  'minibar_text',
  files(
    'font_loader.c',
    'text_bidi.c',
    'text_shaper.c',
  ),
  objects: minibar_text_speed_lib.extract_all_objects(recursive: false),
  include_directories: minibar_text_inc,
  dependencies: minibar_text_deps,
  c_args: extra_warnings,
)

minibar_text_dep = declare_dependency(
  link_with: minibar_text_lib,
  include_directories: minibar_text_inc,
  dependencies: minibar_text_deps,
)
