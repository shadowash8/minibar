#------------------------------------------------------------------------------
# Application (not a reusable library).
#------------------------------------------------------------------------------

minibar_app_deps = [
  minibar_bar_dep,
  minibar_base_dep,
  minibar_config_dep,
  minibar_input_dep,
  minibar_notify_dep,
  minibar_system_dep,
  minibar_text_dep,
  minibar_ui_dep,
  minibar_wayland_dep,
  tllist_dep,
  version_dep,
  wayland_client_dep,
  wayland_cursor_dep,
  wayland_proto_dep]

if dbus_dep.found()
  minibar_app_deps += minibar_polkit_dep
endif

minibar_app_inc = include_directories('include')

executable(
  'minibar',
  files(
    'main.c',
    'output.c',
  ),
  include_directories: minibar_app_inc,
  dependencies: minibar_app_deps,
  c_args: extra_warnings + size_optimize_flags,
  install: true,
)
