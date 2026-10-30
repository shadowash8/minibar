#------------------------------------------------------------------------------
# UI logic.
#------------------------------------------------------------------------------

minibar_ui_lib = static_library(
  'minibar_ui',
  files(
    'dialog_factory.h',
    'launcher_factory.h',
    'menu_items.c', 'menu_items.h',
    'text_edit.c', 'text_edit.h',
    'widget.c', 'widget.h',
  ),
  include_directories: src_inc,
  dependencies: [minibar_base_dep, minibar_gfx_dep, minibar_text_dep],
  c_args: extra_warnings,
)

minibar_ui_dep = declare_dependency(
  link_with: minibar_ui_lib,
  include_directories: src_inc,
  dependencies: [minibar_base_dep, minibar_gfx_dep, minibar_text_dep],
)
