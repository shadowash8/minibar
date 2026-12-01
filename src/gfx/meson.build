#------------------------------------------------------------------------------
# Graphics routines (software rendering).
#------------------------------------------------------------------------------

minibar_gfx_deps = [minibar_base_dep, math_dep, stb_image_dep]
if has_svg
  minibar_gfx_deps += nanosvg_dep
endif

minibar_gfx_inc = include_directories('include')

# Hot code paths (drawing, resampling) are optimized for speed.
minibar_gfx_speed_lib = static_library(
  'minibar_gfx_speed',
  files(
    'gfx.c',
    'image_resample.c',
  ),
  include_directories: minibar_gfx_inc,
  dependencies: minibar_gfx_deps,
  c_args: extra_warnings,
  override_options: speed_override_options,
)

minibar_gfx_lib = static_library(
  'minibar_gfx',
  files(
    'box_shadow.c',
    'icon_makers.c',
    'image.c',
    'image_loader.c',
    'mask.c',
  ),
  objects: minibar_gfx_speed_lib.extract_all_objects(recursive: false),
  include_directories: minibar_gfx_inc,
  dependencies: minibar_gfx_deps,
  c_args: extra_warnings,
)

minibar_gfx_dep = declare_dependency(
  link_with: minibar_gfx_lib,
  include_directories: minibar_gfx_inc,
  dependencies: minibar_gfx_deps,
)
