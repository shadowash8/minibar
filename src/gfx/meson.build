#------------------------------------------------------------------------------
# Graphics routines (software rendering).
#------------------------------------------------------------------------------

minibar_gfx_deps = [minibar_base_dep, math_dep, stb_image_dep]

minibar_gfx_lib = static_library(
  'minibar_gfx',
  files(
    'gfx.c', 'gfx.h',
    'icon_makers.c', 'icon_makers.h',
    'image.c', 'image.h',
    'image_loader.c', 'image_loader.h',
    'mask.c', 'mask.h',
  ),
  include_directories: src_inc,
  dependencies: minibar_gfx_deps,
  c_args: extra_warnings,
)

minibar_gfx_dep = declare_dependency(
  link_with: minibar_gfx_lib,
  include_directories: src_inc,
  dependencies: minibar_gfx_deps,
)
