project('minibar', 'c',
        version: '0.19.3',
        license: 'MIT',
        meson_version: '>=0.58.0',
        default_options: [
            'c_std=c11',
            'warning_level=1',
            'werror=true',
            'b_ndebug=if-release',
            'strip=true'])

#------------------------------------------------------------------------------
# Compiler and build configuration.
#------------------------------------------------------------------------------

cc = meson.get_compiler('c')
is_debug_build = get_option('buildtype').startswith('debug')
src_inc = include_directories('src')

#------------------------------------------------------------------------------
# Project-wide compiler arguments.
#------------------------------------------------------------------------------

localedir = join_paths(get_option('prefix'), get_option('localedir'))
themedir = join_paths(get_option('prefix'), get_option('datadir'), 'minibar', 'themes')

add_project_arguments(
  ['-D_POSIX_C_SOURCE=200809L', '-D_GNU_SOURCE', '-DENABLE_NLS',
   '-DLOCALEDIR="' + localedir + '"',
   '-DTHEMEDIR="' + themedir + '"'] +
  (is_debug_build ? ['-D_DEBUG'] : []),
  language: 'c',
)

# Unwind tables are not needed by C code, and make up a large part of the binary (they are kept in
# debug builds for reliable backtraces).
if not is_debug_build
  add_project_arguments(
    cc.get_supported_arguments(['-fno-asynchronous-unwind-tables', '-fno-unwind-tables']),
    language: 'c',
  )
endif

#------------------------------------------------------------------------------
# Link time optimization (optimized non-debug builds only).
#------------------------------------------------------------------------------

lto_args = ['-flto=auto']
use_lto = not is_debug_build and get_option('optimization') in ['2', '3', 's']
if use_lto and cc.has_multi_arguments(lto_args) and cc.has_multi_link_arguments(lto_args)
  add_project_arguments(lto_args, language: 'c')
  add_project_link_arguments(lto_args, language: 'c')
endif

#------------------------------------------------------------------------------
# Release builds use --buildtype=minsize (optimize for size). Files with hot
# code paths (drawing, resampling, text rendering) opt in to speed with
# override_options: speed_override_options, in a separate *_speed_lib target of
# their module.
#------------------------------------------------------------------------------

speed_override_options = []
if get_option('optimization') == 's'
  speed_override_options = ['optimization=3']
endif

# b_ndebug=if-release only covers the release and plain build types.
if get_option('buildtype') == 'minsize' and get_option('b_ndebug') == 'if-release'
  add_project_arguments('-DNDEBUG', language: 'c')
endif

#------------------------------------------------------------------------------
# Reduce binary size with function/data sections and garbage collection.
#------------------------------------------------------------------------------

section_args = ['-ffunction-sections', '-fdata-sections']
gc_sections_arg = '-Wl,--gc-sections'

if cc.has_multi_arguments(section_args) and cc.has_link_argument(gc_sections_arg)
  add_project_arguments(section_args, language: 'c')
  add_project_link_arguments(gc_sections_arg, language: 'c')
endif

# Store relative relocations in the compact RELR format. A PIE binary has one relative relocation
# per pointer in initialized data (e.g. string tables), and RELR shrinks them from 24 bytes each to
# a few bits. The linker only accepts the flag if the C library supports RELR (glibc >= 2.36).
relr_arg = '-Wl,-z,pack-relative-relocs'
if cc.has_link_argument(relr_arg)
  add_project_link_arguments(relr_arg, language: 'c')
endif

#------------------------------------------------------------------------------
# Compute the relative path used by compiler invocations.
#------------------------------------------------------------------------------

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
# External dependencies.
#------------------------------------------------------------------------------

freetype_dep = dependency('freetype2')
math_dep = cc.find_library('m')
wayland_client_dep = dependency('wayland-client')
wayland_cursor_dep = dependency('wayland-cursor')
wayland_protocols_dep = dependency('wayland-protocols')
xkbcommon_dep = dependency('xkbcommon')

# Optional dependencies.
dbus_dep = dependency('dbus-1', required: get_option('dbus'))
if dbus_dep.found()
  add_project_arguments('-DHAS_DBUS', language: 'c')
endif

pipewire_dep = dependency('libpipewire-0.3',
                          required: get_option('pipewire'),
                          include_type: 'system',
                          version: '>=1.0.0')
pulseaudio_dep = dependency('libpulse', required: get_option('pulseaudio'))

# Optional features.
has_svg = get_option('svg')
if has_svg
  add_project_arguments('-DHAS_SVG', language: 'c')
endif

#------------------------------------------------------------------------------
# i18n / gettext.
#------------------------------------------------------------------------------

if cc.has_function('gettext')
  intl_dep = dependency('', required: false)
else
  intl_dep = cc.find_library('intl', required: true)
endif

#------------------------------------------------------------------------------
# Generate Wayland protocol code.
#------------------------------------------------------------------------------

wayland_scanner_dep = dependency('wayland-scanner', native: true)
wayland_scanner_prog = find_program(
  wayland_scanner_dep.get_variable('wayland_scanner'), native: true)

wayland_protocols_pkgdatadir = wayland_protocols_dep.get_variable('pkgdatadir')

wayland_proto_headers = []
wayland_proto_src = []
foreach protocol : [
    'external/alpha-modifier-v1.xml',
    'external/ext-workspace-v1.xml',
    'external/fractional-scale-v1.xml',
    'external/wlr-layer-shell-unstable-v1.xml',
    'external/wlr-output-management-unstable-v1.xml',
    wayland_protocols_pkgdatadir + '/stable/viewporter/viewporter.xml',
    wayland_protocols_pkgdatadir + '/stable/xdg-shell/xdg-shell.xml']

  protocol_name = protocol.underscorify()

  wayland_proto_headers += custom_target(
    protocol_name + '-client-header',
    output: '@BASENAME@.h',
    input: protocol,
    command: [wayland_scanner_prog, 'client-header', '@INPUT@', '@OUTPUT@'])

  wayland_proto_src += custom_target(
    protocol_name + '-private-code',
    output: '@BASENAME@.c',
    input: protocol,
    command: [wayland_scanner_prog, 'private-code', '@INPUT@', '@OUTPUT@'])
endforeach

wayland_proto_lib = static_library(
  'wayland_protocols',
  wayland_proto_src,
  dependencies: wayland_client_dep,
)

wayland_proto_dep = declare_dependency(
  link_with: wayland_proto_lib,
  sources: wayland_proto_headers,
  dependencies: wayland_client_dep,
)

#------------------------------------------------------------------------------
# Generate version.h.
#------------------------------------------------------------------------------

env_prog = find_program('env', native: true)
generate_version_script = files('generate-version.sh')

version_h = custom_target(
  'generate_version',
  build_always_stale: true,
  output: 'version.h',
  command: [env_prog, 'LC_ALL=C', generate_version_script,
            meson.project_version(), '@CURRENT_SOURCE_DIR@', '@OUTPUT@'])

version_dep = declare_dependency(sources: version_h)

#------------------------------------------------------------------------------
# Extra warnings for src/ only (not test targets).
#------------------------------------------------------------------------------

extra_warnings = []
foreach warning : [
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
  if cc.has_argument(warning)
    extra_warnings += warning
  endif
endforeach
if cc.get_id() == 'gcc'
  extra_warnings += '-Wlogical-op'
endif

#------------------------------------------------------------------------------
# Subdirectories.
#------------------------------------------------------------------------------

subdir('third_party')
subdir('src')
subdir('po')
subdir('test')

#------------------------------------------------------------------------------
# Themes.
#------------------------------------------------------------------------------

install_data(
  'themes/dark.ini',
  'themes/light.ini',
  install_dir: themedir,
)
