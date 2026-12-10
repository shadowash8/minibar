#------------------------------------------------------------------------------
# UI logic.
#------------------------------------------------------------------------------

minibar_ui_deps = [minibar_base_dep, minibar_gfx_dep, minibar_input_dep, minibar_text_dep]

minibar_ui_inc = include_directories('include')

minibar_ui_lib = static_library(
  'minibar_ui',
  files(
    'control.c',
    'menu_items.c',
    'notify_card.c',
    'slide.c',
    'slider.c',
    'text_edit.c',
    'text_field.c',
    'widget.c',
  ),
  include_directories: minibar_ui_inc,
  dependencies: minibar_ui_deps,
  c_args: extra_warnings,
)

minibar_ui_dep = declare_dependency(
  link_with: minibar_ui_lib,
  include_directories: minibar_ui_inc,
  dependencies: minibar_ui_deps,
)
