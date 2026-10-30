project('minibar', 'c',
        version: '0.9.1',
        license: 'MIT',
        meson_version: '>=0.58.0',
        default_options: [
            'c_std=c11',
            'warning_level=1',
            'werror=true',
            'b_ndebug=if-release'])

is_debug_build = get_option('buildtype').startswith('debug')

cc = meson.get_compiler('c')

#------------------------------------------------------------------------------
# Enable linker garbage collection (reduce binary size).
#------------------------------------------------------------------------------

if cc.has_multi_arguments(
    '-ffunction-sections',
    '-fdata-sections',
    '-Wl,--gc-sections')
  add_project_arguments(
    '-ffunction-sections',
    '-fdata-sections',
    language : 'c')
  add_project_link_arguments('-Wl,--gc-sections', language : 'c')
endif

#------------------------------------------------------------------------------
# i18n / gettext.
#------------------------------------------------------------------------------

if cc.has_function('gettext')
  intl = dependency('', required: false)
else
  intl = cc.find_library('intl', required: true)
endif

localedir = join_paths(get_option('prefix'), get_option('localedir'))

add_project_arguments(
  ['-D_POSIX_C_SOURCE=200809L', '-D_GNU_SOURCE', '-DENABLE_NLS',
   '-DLOCALEDIR="' + localedir + '"'] +
  (is_debug_build ? ['-D_DEBUG'] : []),
  language: 'c',
)

#------------------------------------------------------------------------------
# Compute the relative path used by compiler invocations.
source_root = meson.current_source_dir().split('/')
build_root = meson.global_build_root().split('/')
relative_dir_parts = []
i = 0
in_prefix = true
foreach p : build_root
  if i >= source_root.length() or not in_prefix or p != source_root[i]
    in_prefix = false
    relative_dir_parts += '..'
  endif
  i += 1
endforeach
i = 0
in_prefix = true
foreach p : source_root
  if i >= build_root.length() or not in_prefix or build_root[i] != p
    in_prefix = false
    relative_dir_parts += p
  endif
  i += 1
endforeach
relative_dir = join_paths(relative_dir_parts) + '/'

if cc.has_argument('-fmacro-prefix-map=/foo=')
  add_project_arguments('-fmacro-prefix-map=@0@='.format(relative_dir), language: 'c')
endif

#------------------------------------------------------------------------------
# Dependencies.
#------------------------------------------------------------------------------

math = cc.find_library('m')

freetype = dependency('freetype2')
wayland_protocols = dependency('wayland-protocols')
wayland_client = dependency('wayland-client')
wayland_cursor = dependency('wayland-cursor')
xkbcommon = dependency('xkbcommon')

dbus = dependency('dbus-1', required: false)
if dbus.found()
  add_project_arguments('-DHAS_DBUS', language: 'c')
endif

wayland_protocols_datadir = wayland_protocols.get_variable('pkgdatadir')

wscanner = dependency('wayland-scanner', native: true)
wscanner_prog = find_program(
  wscanner.get_variable('wayland_scanner'), native: true)

wl_proto_headers = []
wl_proto_src = []
foreach prot : [
    'external/wlr-layer-shell-unstable-v1.xml',
    'external/wlr-output-management-unstable-v1.xml',
    wayland_protocols_datadir + '/stable/xdg-shell/xdg-shell.xml']

  wl_proto_headers += custom_target(
    prot.underscorify() + '-client-header',
    output: '@BASENAME@.h',
    input: prot,
    command: [wscanner_prog, 'client-header', '@INPUT@', '@OUTPUT@'])

  wl_proto_src += custom_target(
    prot.underscorify() + '-private-code',
    output: '@BASENAME@.c',
    input: prot,
    command: [wscanner_prog, 'private-code', '@INPUT@', '@OUTPUT@'])
endforeach

env = find_program('env', native: true)
generate_version_sh = files('generate-version.sh')
version = custom_target(
  'generate_version',
  build_always_stale: true,
  output: 'version.h',
  command: [env, 'LC_ALL=C', generate_version_sh, meson.project_version(), '@CURRENT_SOURCE_DIR@', '@OUTPUT@'])

#------------------------------------------------------------------------------
# Third party libraries.
#------------------------------------------------------------------------------

tllist = declare_dependency(
  sources: ['third_party/tllist/tllist.h'],
  include_directories: 'third_party/tllist',
)

stb_image_lib = static_library(
  'stb_image',
  'third_party/stb/stb_image_impl.c',
  'third_party/stb/stb_image.h',
  c_args: ['-w']
)

#------------------------------------------------------------------------------
# Extra warnings for src/ only (not test targets).
#------------------------------------------------------------------------------

extra_warnings = []
foreach flag : [
    '-Wextra',
    '-Wpedantic',
    '-Wshadow',
    '-Wstrict-prototypes',
    '-Wold-style-definition',
    '-Wmissing-prototypes',
    '-Wmissing-declarations',
    '-Wimplicit-fallthrough',
    '-Wundef',
    '-Wwrite-strings',
    '-Wsign-conversion',
    '-Wfloat-equal',
    '-Wredundant-decls',
    '-Wnested-externs',
  ]
  if cc.has_argument(flag)
    extra_warnings += flag
  endif
endforeach
if cc.get_id() == 'gcc'
  extra_warnings += '-Wlogical-op'
endif

#------------------------------------------------------------------------------
# The main program.
#------------------------------------------------------------------------------

executable(
    'minibar',
    'src/main.c',
    'src/bar.c', 'src/bar.h',
    'src/config.c', 'src/config.h',
    'src/desktop_database.c', 'src/desktop_database.h',
    'src/desktop_entry.c', 'src/desktop_entry.h',
    'src/dialog.c', 'src/dialog.h',
    'src/gfx/gfx.c', 'src/gfx/gfx.h',
    'src/gfx/icon.c', 'src/gfx/icon.h',
    'src/gfx/icon_makers.c', 'src/gfx/icon_makers.h',
    'src/gfx/image.c', 'src/gfx/image.h',
    'src/gfx/image_loader.c', 'src/gfx/image_loader.h',
    'src/gfx/text_bidi.c', 'src/gfx/text_bidi.h',
    'src/gfx/text_renderer.c', 'src/gfx/text_renderer.h',
    'src/gfx/text_shaper.c', 'src/gfx/text_shaper.h', 'src/gfx/text_shaper_luts.h',
    'src/hash_map.h',
    'src/i18n.h',
    'src/icon_cache.c', 'src/icon_cache.h',
    'src/icon_theme.c', 'src/icon_theme.h',
    'src/ini.c', 'src/ini.h',
    'src/input.c', 'src/input.h',
    'src/ipc.c', 'src/ipc.h',
    'src/key_repeat.c', 'src/key_repeat.h',
    'src/launcher.c', 'src/launcher.h', 'src/launcher_factory.h',
    'src/log.c', 'src/log.h',
    'src/menu.c', 'src/menu.h',
    'src/menu_items.c', 'src/menu_items.h',
    'src/shm.c', 'src/shm.h',
    'src/string_utils.c', 'src/string_utils.h',
    'src/sys_utils.c', 'src/sys_utils.h',
    'src/text_edit.c', 'src/text_edit.h',
    'src/time_utils.h',
    'src/widgets/battery_widget.c', 'src/widgets/battery_widget.h',
    'src/widgets/clock_widget.c', 'src/widgets/clock_widget.h',
    'src/widgets/launch_widget.c', 'src/widgets/launch_widget.h',
    'src/widgets/network_widget.c', 'src/widgets/network_widget.h',
    'src/widgets/power_widget.c', 'src/widgets/power_widget.h',
    'src/widgets/widget.h',
    wl_proto_src + wl_proto_headers, version,
    link_with: stb_image_lib,
    dependencies: [freetype, wayland_client, wayland_cursor, xkbcommon, tllist, math, dbus, intl],
    c_args: extra_warnings,
    install: true)

#------------------------------------------------------------------------------
# Translations.
#------------------------------------------------------------------------------

subdir('po')

#------------------------------------------------------------------------------
# Unit tests.
#------------------------------------------------------------------------------

minitest = declare_dependency(
  sources: [
      'third_party/minitest/minitest.c',
      'third_party/minitest/minitest.h',
  ],
  include_directories: 'third_party/minitest',
)

benchmark_text_renderer = executable(
  'benchmark_text_renderer',
  ['test/benchmark_text_renderer.c',
   'src/gfx/text_bidi.c',
   'src/gfx/text_renderer.c',
   'src/gfx/text_shaper.c',
   'src/gfx/text_shaper_luts.h',
   'src/gfx/gfx.c',
   'src/gfx/image.c',
   'src/log.c',
   'src/string_utils.c'],
  dependencies: [minitest, freetype])
test('benchmark text renderer', benchmark_text_renderer)

test_text_renderer = executable(
  'test_text_renderer',
  ['test/test_text_renderer.c',
   'src/gfx/text_bidi.c',
   'src/gfx/text_renderer.c',
   'src/gfx/text_shaper.c',
   'src/gfx/text_shaper_luts.h',
   'src/gfx/gfx.c',
   'src/gfx/image.c',
   'src/log.c',
   'src/string_utils.c'],
  dependencies: [minitest, freetype])
test('test text renderer', test_text_renderer)

test_text_bidi = executable(
  'test_text_bidi',
  ['test/test_text_bidi.c',
   'src/gfx/text_bidi.c',
   'src/string_utils.c'],
  dependencies: [minitest])
test('test text bidi', test_text_bidi)

test_text_shaper = executable(
  'test_text_shaper',
  ['test/test_text_shaper.c',
   'src/gfx/text_shaper.c',
   'src/gfx/text_shaper_luts.h'],
  dependencies: [minitest])
test('test text shaper', test_text_shaper)

test_text_edit = executable(
  'test_text_edit',
  ['test/test_text_edit.c',
   'src/text_edit.c',
   'src/string_utils.c'],
  dependencies: [minitest])
test('test text edit', test_text_edit)

test_string_utils = executable(
  'test_string_utils',
  ['test/test_string_utils.c',
   'src/string_utils.c'],
  dependencies: [minitest])
test('test string utils', test_string_utils)

test_ini = executable(
  'test_ini',
  ['test/test_ini.c',
   'src/ini.c',
   'src/log.c'],
  dependencies: [minitest])
test('test ini', test_ini)

test_key_repeat = executable(
  'test_key_repeat',
  ['test/test_key_repeat.c',
   'src/key_repeat.c',
   'src/log.c'],
  dependencies: [minitest])
test('test key repeat', test_key_repeat)

test_gfx = executable(
  'test_gfx',
  ['test/test_gfx.c',
   'src/gfx/gfx.c',
   'src/gfx/image.c',
   'src/log.c'],
  dependencies: [minitest])
test('test gfx', test_gfx)

test_data_dir = join_paths(meson.current_source_dir(), 'test', 'data')
test_env = ['TEST_DATA_DIR=' + test_data_dir]

test_image_loader = executable(
  'test_image_loader',
  ['test/test_image_loader.c',
   'src/gfx/image_loader.c',
   'src/gfx/image.c',
   'src/log.c'],
  link_with: stb_image_lib,
  dependencies: [minitest, math])
test('test image loader', test_image_loader, env: test_env)

test_icon_theme = executable(
  'test_icon_theme',
  ['test/test_icon_theme.c',
   'src/icon_theme.c',
   'src/ini.c',
   'src/string_utils.c',
   'src/log.c'],
  dependencies: [minitest])
test('test icon theme', test_icon_theme)

test_icon_cache = executable(
  'test_icon_cache',
  ['test/test_icon_cache.c',
   'src/icon_cache.c',
   'src/icon_theme.c',
   'src/gfx/image_loader.c',
   'src/gfx/image.c',
   'src/ini.c',
   'src/string_utils.c',
   'src/log.c'],
  link_with: stb_image_lib,
  dependencies: [minitest, math])
test('test icon cache', test_icon_cache, env: test_env)
