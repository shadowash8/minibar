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
  c_args: ['-w'] + size_optimize_flags,
)

stb_image_dep = declare_dependency(
  link_with: stb_image_lib,
  include_directories: include_directories('stb'),
)

tllist_dep = declare_dependency(
  sources: files('tllist/tllist.h'),
  include_directories: include_directories('tllist'),
)
