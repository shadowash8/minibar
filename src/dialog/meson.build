#------------------------------------------------------------------------------
# Dialog ui component.
#------------------------------------------------------------------------------

minibar_dialog_deps = [
  minibar_base_dep,
  minibar_config_dep,
  minibar_gfx_dep,
  minibar_input_dep,
  minibar_system_dep,
  minibar_text_dep,
  minibar_ui_dep,
  minibar_wayland_dep,
  version_dep,
  wayland_client_dep,
  wayland_proto_dep]

minibar_dialog_inc = include_directories('include')

minibar_dialog_lib = static_library(
  'minibar_dialog',
  files(
    'cover.c',
    'dialog.c',
    'dialog_about.c',
    'dialog_password.c',
    'dialog_question.c',
  ),
  include_directories: minibar_dialog_inc,
  dependencies: minibar_dialog_deps,
  c_args: extra_warnings,
)

minibar_dialog_dep = declare_dependency(
  link_with: minibar_dialog_lib,
  include_directories: minibar_dialog_inc,
  dependencies: minibar_dialog_deps,
)
