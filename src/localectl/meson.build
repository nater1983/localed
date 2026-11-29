# Install the native locale1 client in the configured executable directory.
native_localectl = executable(
  'localectl',
  ['localectl.c', 'localectl-dbus.c', 'localectl-locale.c', 'localectl-keymap.c',
   '../rcl-keymap-validation.c', 'localectl-xkb.c', '../rcl-xkb-config.c', 'localectl-pager.c'],
  dependencies          : [glib_dep, gio_dep],
  include_directories   : config_h_inc,
  install               : true,
  install_dir           : get_option('bindir'),
  install_mode          : 'rwxr-xr-x',
  gnu_symbol_visibility : 'hidden',
)
