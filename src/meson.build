localed_sources = files(
  'main.c',
  'rcl-locale.c',
)

localed_deps = [
  glib_dep,
  gio_dep,
  gio_unix,
  polkit,
]

localed_inc = [
  config_h_inc,
  include_directories('.'),
]

executable(
  'localed',
  localed_sources,
  dependencies          : localed_deps,
  include_directories   : localed_inc,
  install               : true,
  install_dir           : get_option('libexecdir'),
  gnu_symbol_visibility : 'hidden',
  c_args                : [
    '-DGLIB_DISABLE_DEPRECATION_WARNINGS',
  ],
)

# Exercise the original private snapshot helpers without a running daemon.
# This test is not installed and does not touch system configuration.
file_security_test = executable(
  'test-file-security',
  '../tests/test-file-security.c',
  dependencies : localed_deps,
  include_directories : localed_inc,
  build_by_default : false,
)
test('Privileged filesystem snapshot and rollback', file_security_test)

# Private D-Bus authorization regression; no host policy or config writes.
auth_security_test = executable(
  'test-auth-security',
  '../tests/test-auth-security.c',
  dependencies : localed_deps,
  include_directories : localed_inc,
  build_by_default : false,
)
test('Managed D-Bus authorization and cancellation', auth_security_test, timeout : 30)
