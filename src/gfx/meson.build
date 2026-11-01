#------------------------------------------------------------------------------
# Graphics routines (software rendering).
#------------------------------------------------------------------------------

minibar_gfx_deps = [minibar_base_dep, math_dep, stb_image_dep]

minibar_gfx_inc = include_directories('include')

minibar_gfx_lib = static_library(
  'minibar_gfx',
  files(
    'gfx.c',
    'icon_makers.c',
    'image.c',
    'image_loader.c',
    'image_resample.c',
    'mask.c',
  ),
  include_directories: minibar_gfx_inc,
  dependencies: minibar_gfx_deps,
  c_args: extra_warnings,
)

minibar_gfx_dep = declare_dependency(
  link_with: minibar_gfx_lib,
  include_directories: minibar_gfx_inc,
  dependencies: minibar_gfx_deps,
)
