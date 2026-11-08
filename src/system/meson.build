#------------------------------------------------------------------------------
# System integration.
#------------------------------------------------------------------------------

minibar_system_deps = [minibar_base_dep]

minibar_system_inc = include_directories('include')

minibar_system_lib = static_library(
  'minibar_system',
  files(
    'audio_mixer_cmd.c',
    'ipc.c',
    'sys_utils.c',
    'wayland_peer.c',
  ),
  include_directories: minibar_system_inc,
  dependencies: minibar_system_deps,
  c_args: extra_warnings + size_optimize_flags,
)

minibar_system_dep = declare_dependency(
  link_with: minibar_system_lib,
  include_directories: minibar_system_inc,
  dependencies: minibar_system_deps,
)
