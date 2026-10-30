#------------------------------------------------------------------------------
# Module libraries.
#------------------------------------------------------------------------------

subdir('base')
subdir('system')
subdir('config')
subdir('desktop')
subdir('gfx')
subdir('text')

#------------------------------------------------------------------------------
# Shared source files. This is a temporary aggregate library; it is split into
# per-module static libraries in later stages of the cleanup.
#------------------------------------------------------------------------------

minibar_sources = files(
  'bar.c', 'bar.h',
  'dialog.c', 'dialog.h',
  'icon_cache.c', 'icon_cache.h',
  'icon_theme.c', 'icon_theme.h',
  'input.c', 'input.h',
  'key_repeat.c', 'key_repeat.h',
  'launcher.c', 'launcher.h', 'launcher_factory.h',
  'menu.c', 'menu.h',
  'menu_items.c', 'menu_items.h',
  'shm.c', 'shm.h',
  'text_edit.c', 'text_edit.h',
  'widgets/battery_widget.c', 'widgets/battery_widget.h',
  'widgets/clock_widget.c', 'widgets/clock_widget.h',
  'widgets/launch_widget.c', 'widgets/launch_widget.h',
  'widgets/network_widget.c', 'widgets/network_widget.h',
  'widgets/power_widget.c', 'widgets/power_widget.h',
  'widgets/widget.h',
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
    minibar_text_dep]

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
