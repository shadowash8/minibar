#------------------------------------------------------------------------------
# Desktop notifications (the D-Bus server requires D-Bus).
#------------------------------------------------------------------------------

minibar_notify_deps = [
  minibar_base_dep]

minibar_notify_src = files(
  'notify_store.c',
)

if dbus_dep.found()
  minibar_notify_deps += [minibar_system_dep, dbus_dep]
  minibar_notify_src += files('notify_server.c')
endif

minibar_notify_inc = include_directories('include')

minibar_notify_lib = static_library(
  'minibar_notify',
  minibar_notify_src,
  include_directories: minibar_notify_inc,
  dependencies: minibar_notify_deps,
  c_args: extra_warnings +
          ['-DNOTIFY_SERVER_VERSION="@0@"'.format(meson.project_version())],
)

minibar_notify_dep = declare_dependency(
  link_with: minibar_notify_lib,
  include_directories: minibar_notify_inc,
  dependencies: minibar_notify_deps,
)
