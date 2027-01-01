#------------------------------------------------------------------------------
# Tests and benchmarks.
#------------------------------------------------------------------------------

test_env = environment()
test_env.set('TEST_DATA_DIR', join_paths(meson.current_source_dir(), 'data'))

benchmark_image_resample = executable(
  'benchmark_image_resample',
  'benchmark_image_resample.c',
  dependencies: [minitest_dep, minibar_gfx_dep],
)
test('benchmark image resample', benchmark_image_resample)

benchmark_gfx = executable(
  'benchmark_gfx',
  'benchmark_gfx.c',
  dependencies: [minitest_dep, minibar_gfx_dep],
)
test('benchmark gfx', benchmark_gfx)

benchmark_box_shadow = executable(
  'benchmark_box_shadow',
  'benchmark_box_shadow.c',
  dependencies: [minitest_dep, minibar_gfx_dep],
)
test('benchmark box shadow', benchmark_box_shadow)

benchmark_sound_makers = executable(
  'benchmark_sound_makers',
  'benchmark_sound_makers.c',
  dependencies: [minitest_dep, minibar_sound_dep],
)
test('benchmark sound makers', benchmark_sound_makers)

benchmark_text_renderer = executable(
  'benchmark_text_renderer',
  'benchmark_text_renderer.c',
  dependencies: [minitest_dep, minibar_text_dep],
)
test('benchmark text renderer', benchmark_text_renderer)

test_text_renderer = executable(
  'test_text_renderer',
  'test_text_renderer.c',
  dependencies: [minitest_dep, minibar_text_dep],
)
test('test text renderer', test_text_renderer)

test_text_bidi = executable(
  'test_text_bidi',
  'test_text_bidi.c',
  dependencies: [minitest_dep, minibar_text_dep],
)
test('test text bidi', test_text_bidi)

test_text_shaper = executable(
  'test_text_shaper',
  'test_text_shaper.c',
  dependencies: [minitest_dep, minibar_text_dep],
)
test('test text shaper', test_text_shaper)

test_control = executable(
  'test_control',
  'test_control.c',
  dependencies: [minitest_dep, minibar_ui_dep],
)
test('test control', test_control)

test_text_edit = executable(
  'test_text_edit',
  'test_text_edit.c',
  dependencies: [minitest_dep, minibar_ui_dep],
)
test('test text edit', test_text_edit)

test_string_utils = executable(
  'test_string_utils',
  'test_string_utils.c',
  dependencies: [minitest_dep, minibar_base_dep],
)
test('test string utils', test_string_utils)

test_ini = executable(
  'test_ini',
  'test_ini.c',
  dependencies: [minitest_dep, minibar_base_dep],
)
test('test ini', test_ini)

test_color = executable(
  'test_color',
  'test_color.c',
  dependencies: [minitest_dep, minibar_base_dep],
)
test('test color', test_color)

test_config = executable(
  'test_config',
  'test_config.c',
  dependencies: [minitest_dep, minibar_config_dep],
)
test('test config', test_config)

test_key_repeat = executable(
  'test_key_repeat',
  'test_key_repeat.c',
  dependencies: [minitest_dep, minibar_input_dep],
)
test('test key repeat', test_key_repeat)

test_gfx = executable(
  'test_gfx',
  'test_gfx.c',
  dependencies: [minitest_dep, minibar_gfx_dep],
)
test('test gfx', test_gfx)

test_box_shadow = executable(
  'test_box_shadow',
  'test_box_shadow.c',
  dependencies: [minitest_dep, minibar_gfx_dep],
)
test('test box shadow', test_box_shadow)

test_popup_frame = executable(
  'test_popup_frame',
  'test_popup_frame.c',
  dependencies: [minitest_dep, minibar_wayland_dep],
)
test('test popup frame', test_popup_frame)

test_scale = executable(
  'test_scale',
  'test_scale.c',
  dependencies: [minitest_dep, minibar_wayland_dep],
)
test('test scale', test_scale)

test_image_loader = executable(
  'test_image_loader',
  'test_image_loader.c',
  dependencies: [minitest_dep, minibar_gfx_dep],
)
test('test image loader', test_image_loader, env: test_env)

test_image_resample = executable(
  'test_image_resample',
  'test_image_resample.c',
  dependencies: [minitest_dep, minibar_gfx_dep],
)
test('test image resample', test_image_resample)

test_icon_theme = executable(
  'test_icon_theme',
  'test_icon_theme.c',
  dependencies: [minitest_dep, minibar_icons_dep],
)
test('test icon theme', test_icon_theme)

test_icon_cache = executable(
  'test_icon_cache',
  'test_icon_cache.c',
  dependencies: [minitest_dep, minibar_icons_dep],
)
test('test icon cache', test_icon_cache, env: test_env)

test_launch_history = executable(
  'test_launch_history',
  'test_launch_history.c',
  dependencies: [minitest_dep, minibar_desktop_dep],
)
test('test launch history', test_launch_history)

test_desktop_entry = executable(
  'test_desktop_entry',
  'test_desktop_entry.c',
  dependencies: [minitest_dep, minibar_desktop_dep],
)
test('test desktop entry', test_desktop_entry)

test_desktop_database = executable(
  'test_desktop_database',
  'test_desktop_database.c',
  dependencies: [minitest_dep, minibar_desktop_dep],
)
test('test desktop database', test_desktop_database)

test_file_index = executable(
  'test_file_index',
  'test_file_index.c',
  dependencies: [minitest_dep, minibar_desktop_dep],
)
test('test file index', test_file_index)

test_throttle = executable(
  'test_throttle',
  'test_throttle.c',
  dependencies: [minitest_dep, minibar_base_dep],
)
test('test throttle', test_throttle)

test_fd_watch = executable(
  'test_fd_watch',
  'test_fd_watch.c',
  dependencies: [minitest_dep, minibar_base_dep],
)
test('test fd watch', test_fd_watch)

test_wake = executable(
  'test_wake',
  'test_wake.c',
  dependencies: [minitest_dep, minibar_base_dep],
)
test('test wake', test_wake)

# Tests a function of the uevent source that is private to the system module.
test_uevent = executable(
  'test_uevent',
  'test_uevent.c',
  include_directories: include_directories('../src/system'),
  dependencies: [minitest_dep, minibar_system_dep],
)
test('test uevent', test_uevent)

test_job = executable(
  'test_job',
  'test_job.c',
  dependencies: [minitest_dep, minibar_base_dep],
)
test('test job', test_job)

test_wall_clock = executable(
  'test_wall_clock',
  'test_wall_clock.c',
  dependencies: [minitest_dep, minibar_system_dep],
)
test('test wall clock', test_wall_clock)

if dbus_dep.found()
  # Tests a function of the NetworkManager backend that is private to the system module.
  test_network_nm = executable(
    'test_network_nm',
    'test_network_nm.c',
    include_directories: include_directories('../src/system'),
    dependencies: [minitest_dep, minibar_system_dep],
  )
  test('test network nm', test_network_nm)
endif

test_sound_makers = executable(
  'test_sound_makers',
  'test_sound_makers.c',
  dependencies: [minitest_dep, minibar_sound_dep],
)
test('test sound makers', test_sound_makers)

test_workspace = executable(
  'test_workspace',
  'test_workspace.c',
  include_directories: include_directories('../src/system'),
  dependencies: [minitest_dep, minibar_system_dep],
)
test('test workspace', test_workspace)

test_slider = executable(
  'test_slider',
  'test_slider.c',
  dependencies: [minitest_dep, minibar_ui_dep],
)
test('test slider', test_slider)

test_notify_store = executable(
  'test_notify_store',
  'test_notify_store.c',
  dependencies: [minitest_dep, minibar_notify_dep],
)
test('test notify store', test_notify_store)

if dbus_dep.found()
  test_polkit_helper = executable(
    'test_polkit_helper',
    'test_polkit_helper.c',
    dependencies: [minitest_dep, minibar_polkit_dep],
  )
  test('test polkit helper', test_polkit_helper)
endif
