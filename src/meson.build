localed_sources = files(
  'main.c',
  'rcl-defaults.c',
  'rcl-desktop-companion.c',
  'rcl-file-transaction.c',
  'rcl-xkb-config.c',
  'rcl-xkb-validation.c',
  'rcl-locale.c',
  'rcl-locale-validation.c',
  'rcl-keymap-validation.c',
  'rcl-keymap-conversion.c',
  'rcl-console-runtime.c',
)

localed_daemon = executable(
  'localed',
  localed_sources,
  dependencies          : [glib_dep, gio_dep, gio_unix, xkbcommon_dep],
  include_directories   : [config_h_inc, include_directories('.')],
  install               : true,
  install_dir           : get_option('libexecdir'),
  gnu_symbol_visibility : 'hidden',
)

subdir('localectl')
