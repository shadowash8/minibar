#------------------------------------------------------------------------------
# Module libraries.
#------------------------------------------------------------------------------

subdir('base')

#------------------------------------------------------------------------------
# Shared source files. This is a temporary aggregate library; it is split into
# per-module static libraries in later stages of the cleanup.
#------------------------------------------------------------------------------

minibar_sources = files(
  'bar.c', 'bar.h',
  'config.c', 'config.h',
  'desktop_database.c', 'desktop_database.h',
  'desktop_entry.c', 'desktop_entry.h',
  'dialog.c', 'dialog.h',
  'gfx/gfx.c', 'gfx/gfx.h',
  'gfx/icon.c', 'gfx/icon.h',
  'gfx/icon_makers.c', 'gfx/icon_makers.h',
  'gfx/image.c', 'gfx/image.h',
  'gfx/image_loader.c', 'gfx/image_loader.h',
  'gfx/text_bidi.c', 'gfx/text_bidi.h',
  'gfx/text_renderer.c', 'gfx/text_renderer.h',
  'gfx/text_shaper.c', 'gfx/text_shaper.h', 'gfx/text_shaper_luts.h',
  'icon_cache.c', 'icon_cache.h',
  'icon_theme.c', 'icon_theme.h',
  'input.c', 'input.h',
  'ipc.c', 'ipc.h',
  'key_repeat.c', 'key_repeat.h',
  'launcher.c', 'launcher.h', 'launcher_factory.h',
  'menu.c', 'menu.h',
  'menu_items.c', 'menu_items.h',
  'shm.c', 'shm.h',
  'sys_utils.c', 'sys_utils.h',
  'text_edit.c', 'text_edit.h',
  'widgets/battery_widget.c', 'widgets/battery_widget.h',
  'widgets/clock_widget.c', 'widgets/clock_widget.h',
  'widgets/launch_widget.c', 'widgets/launch_widget.h',
  'widgets/network_widget.c', 'widgets/network_widget.h',
  'widgets/power_widget.c', 'widgets/power_widget.h',
  'widgets/widget.h',
)

minibar_lib = static_library(
  'minibar',
  minibar_sources,
  wl_proto_headers,
  version,
  include_directories: src_inc,
  dependencies: common_deps + [stb_image_dep, wl_proto_dep, minibar_base_dep],
  c_args: extra_warnings,
)

minibar_dep = declare_dependency(
  link_with: minibar_lib,
  include_directories: src_inc,
  dependencies: common_deps + [stb_image_dep, wl_proto_dep, minibar_base_dep],
)

executable(
  'minibar',
  'main.c',
  wl_proto_headers,
  version,
  include_directories: src_inc,
  dependencies: minibar_dep,
  c_args: extra_warnings,
  install: true,
)
