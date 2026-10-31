#------------------------------------------------------------------------------
# System application icon discovery.
#------------------------------------------------------------------------------

minibar_icons_deps = [minibar_base_dep, minibar_gfx_dep]

minibar_icons_lib = static_library(
  'minibar_icons',
  files(
    'icon_cache.c', 'icon_cache.h',
    'icon_theme.c', 'icon_theme.h',
  ),
  include_directories: src_inc,
  dependencies: minibar_icons_deps,
  c_args: extra_warnings,
)

minibar_icons_dep = declare_dependency(
  link_with: minibar_icons_lib,
  include_directories: src_inc,
  dependencies: minibar_icons_deps,
)
