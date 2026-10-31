#------------------------------------------------------------------------------
# Tests and benchmarks.
#------------------------------------------------------------------------------

test_data_dir = join_paths(meson.current_source_dir(), 'data')
test_env = ['TEST_DATA_DIR=' + test_data_dir]

benchmark_text_renderer = executable(
  'benchmark_text_renderer',
  'benchmark_text_renderer.c',
  dependencies: [minitest, minibar_text_dep],
)
test('benchmark text renderer', benchmark_text_renderer)

test_text_renderer = executable(
  'test_text_renderer',
  'test_text_renderer.c',
  dependencies: [minitest, minibar_text_dep],
)
test('test text renderer', test_text_renderer)

test_text_bidi = executable(
  'test_text_bidi',
  'test_text_bidi.c',
  dependencies: [minitest, minibar_text_dep],
)
test('test text bidi', test_text_bidi)

test_text_shaper = executable(
  'test_text_shaper',
  'test_text_shaper.c',
  dependencies: [minitest, minibar_text_dep],
)
test('test text shaper', test_text_shaper)

test_text_edit = executable(
  'test_text_edit',
  'test_text_edit.c',
  dependencies: [minitest, minibar_ui_dep],
)
test('test text edit', test_text_edit)

test_string_utils = executable(
  'test_string_utils',
  'test_string_utils.c',
  dependencies: [minitest, minibar_base_dep],
)
test('test string utils', test_string_utils)

test_ini = executable(
  'test_ini',
  'test_ini.c',
  dependencies: [minitest, minibar_base_dep],
)
test('test ini', test_ini)

test_key_repeat = executable(
  'test_key_repeat',
  'test_key_repeat.c',
  dependencies: [minitest, minibar_input_dep],
)
test('test key repeat', test_key_repeat)

test_gfx = executable(
  'test_gfx',
  'test_gfx.c',
  dependencies: [minitest, minibar_gfx_dep],
)
test('test gfx', test_gfx)

test_image_loader = executable(
  'test_image_loader',
  'test_image_loader.c',
  dependencies: [minitest, minibar_gfx_dep],
)
test('test image loader', test_image_loader, env: test_env)

test_icon_theme = executable(
  'test_icon_theme',
  'test_icon_theme.c',
  dependencies: [minitest, minibar_icons_dep],
)
test('test icon theme', test_icon_theme)

test_icon_cache = executable(
  'test_icon_cache',
  'test_icon_cache.c',
  dependencies: [minitest, minibar_icons_dep],
)
test('test icon cache', test_icon_cache, env: test_env)
