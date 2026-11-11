#------------------------------------------------------------------------------
# Third party dependencies.
#------------------------------------------------------------------------------

minitest_dep = declare_dependency(
  sources: files('minitest/minitest.c', 'minitest/minitest.h'),
  include_directories: include_directories('minitest'),
)

stb_image_lib = static_library(
  'stb_image',
  files('stb/stb_image_impl.c', 'stb/stb_image.h'),
  c_args: ['-w'],
)

stb_image_dep = declare_dependency(
  link_with: stb_image_lib,
  include_directories: include_directories('stb'),
)

# The SVG parser and rasterizer is only built when SVG support is enabled.
if has_svg
  nanosvg_lib = static_library(
    'nanosvg',
    files('nanosvg/nanosvg_impl.c', 'nanosvg/nanosvg.h', 'nanosvg/nanosvgrast.h'),
    c_args: ['-w'],
  )

  nanosvg_dep = declare_dependency(
    link_with: nanosvg_lib,
    include_directories: include_directories('nanosvg'),
  )
endif

tllist_dep = declare_dependency(
  sources: files('tllist/tllist.h'),
  include_directories: include_directories('tllist'),
)
