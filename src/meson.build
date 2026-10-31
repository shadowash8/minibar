#------------------------------------------------------------------------------
# Module libraries.
#------------------------------------------------------------------------------

subdir('base')
subdir('system')
subdir('config')
subdir('desktop')
subdir('gfx')
subdir('text')
subdir('icons')
subdir('input')
subdir('wayland')
subdir('ui')
subdir('widgets')
subdir('menu')
subdir('dialog')
subdir('launcher')

#------------------------------------------------------------------------------
# Shared source files. This is a temporary aggregate library; it is split into
# per-module static libraries in later stages of the cleanup.
#------------------------------------------------------------------------------

minibar_sources = files(
  'bar.c', 'bar.h',
)

minibar_deps = common_deps + [
    stb_image_dep,
    wl_proto_dep,
    version_dep,
    minibar_base_dep,
    minibar_system_dep,
    minibar_config_dep,
    minibar_desktop_dep,
    minibar_gfx_dep,
    minibar_text_dep,
    minibar_icons_dep,
    minibar_input_dep,
    minibar_wayland_dep,
    minibar_ui_dep,
    minibar_widgets_dep,
    minibar_menu_dep,
    minibar_dialog_dep,
    minibar_launcher_dep]

minibar_lib = static_library(
  'minibar',
  minibar_sources,
  wl_proto_headers,
  include_directories: src_inc,
  dependencies: minibar_deps,
  c_args: extra_warnings,
)

minibar_dep = declare_dependency(
  link_with: minibar_lib,
  include_directories: src_inc,
  dependencies: minibar_deps,
)

executable(
  'minibar',
  'main.c',
  wl_proto_headers,
  include_directories: src_inc,
  dependencies: minibar_dep,
  c_args: extra_warnings,
  install: true,
)
