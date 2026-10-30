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

#------------------------------------------------------------------------------
# Generate the version.h file.
#------------------------------------------------------------------------------

env = find_program('env', native: true)
generate_version_sh = files('generate-version.sh')
version = custom_target(
  'generate_version',
  build_always_stale: true,
  output: 'version.h',
  command: [env, 'LC_ALL=C', generate_version_sh, meson.project_version(), '@CURRENT_SOURCE_DIR@', '@OUTPUT@'])

version_dep = declare_dependency(
  sources: version,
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
# Generated Wayland protocol code.
#------------------------------------------------------------------------------

wl_proto_lib = static_library('wayland_protocols', wl_proto_src)
wl_proto_dep = declare_dependency(link_with: wl_proto_lib)

#------------------------------------------------------------------------------
# Subdirectories.
#------------------------------------------------------------------------------

subdir('third_party')

#------------------------------------------------------------------------------
# Common dependencies and include paths.
#------------------------------------------------------------------------------

common_deps = [
  freetype,
  wayland_client,
  wayland_cursor,
  xkbcommon,
  tllist,
  math,
  dbus,
  intl,
]

src_inc = include_directories('src')

subdir('src')
subdir('po')
subdir('test')
