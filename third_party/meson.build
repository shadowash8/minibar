#------------------------------------------------------------------------------
# Third party dependencies.
#------------------------------------------------------------------------------

tllist = declare_dependency(
  sources: files('tllist/tllist.h'),
  include_directories: include_directories('tllist'),
)

stb_image_lib = static_library(
  'stb_image',
  files('stb/stb_image_impl.c', 'stb/stb_image.h'),
  c_args: ['-w'],
)
stb_image_dep = declare_dependency(link_with: stb_image_lib)

minitest = declare_dependency(
  sources: files('minitest/minitest.c', 'minitest/minitest.h'),
  include_directories: include_directories('minitest'),
)
