file_mode_test = executable(
  'test-file-mode',
  'test-file-mode.c',
  dependencies        : [glib_dep, gio_dep],
  include_directories : include_directories('../src'),
)

test('configuration file mode preservation', file_mode_test)

# Give only the D-Bus test harness a private configuration root. Each
# fixture creates a unique directory here; production config.h is unchanged.
test_config = configuration_data()
test_config.set_quoted('RCL_TEST_CONFIG_ROOT', meson.current_build_dir())
test_config.set_quoted('RCL_TEST_CONVERSION_MAP', join_paths(meson.project_source_root(), 'data', 'kbd-model-map'))
configure_file(output: 'rcl-test-config.h', configuration: test_config)

dbus_lifecycle_test = executable(
  'test-dbus-lifecycle',
  [
    'test-dbus-lifecycle.c',
    '../src/rcl-file-transaction.c',
    '../src/rcl-xkb-config.c',
    '../src/rcl-xkb-validation.c',
    '../src/rcl-locale.c',
    '../src/rcl-locale-validation.c',
    '../src/rcl-keymap-validation.c',
    '../src/rcl-keymap-conversion.c',
  ],
  dependencies        : [glib_dep, gio_dep, gio_unix, xkbcommon_dep],
  include_directories : [config_h_inc, include_directories('../src')],
  c_args              : ['-DRCL_LOCALE_TESTING'],
)

test(
  'D-Bus lifecycle and resource cleanup',
  dbus_lifecycle_test,
  timeout : 30,
  env : ['G_DEBUG=fatal-warnings', 'G_SLICE=always-malloc'],
)

file_transaction_test = executable(
  'test-file-transaction',
  [
    'test-file-transaction.c',
    '../src/rcl-file-transaction.c',
  ],
  dependencies        : [glib_dep, gio_dep],
  include_directories : include_directories('../src'),
  c_args              : ['-DRCL_FILE_TRANSACTION_TESTING'],
)

test('configuration file transaction rollback', file_transaction_test)

xkb_config_test = executable(
  'test-xkb-config',
  [
    'test-xkb-config.c',
    '../src/rcl-xkb-config.c',
  ],
  dependencies        : [glib_dep, gio_dep],
  include_directories : include_directories('../src'),
)

test('Xorg XKB configuration parsing', xkb_config_test)


# Exercise companion launch and cleanup without using the installed binary.
desktop_companion_test = executable(
  'test-desktop-companion',
  [
    'test-desktop-companion.c',
    '../src/rcl-desktop-companion.c',
  ],
  dependencies        : [glib_dep, gio_dep],
  include_directories : include_directories('../src'),
  c_args              : ['-DRCL_DESKTOP_COMPANION_TESTING'],
)

test('optional desktop companion lifecycle', desktop_companion_test, timeout : 15)

locale_validation_test = executable(
  'test-locale-validation',
  ['test-locale-validation.c', '../src/rcl-locale-validation.c'],
  dependencies        : [glib_dep, gio_dep],
  include_directories : include_directories('../src'),
)
test('locale syntax and availability validation', locale_validation_test)

keymap_validation_test = executable(
  'test-keymap-validation',
  ['test-keymap-validation.c', '../src/rcl-keymap-validation.c'],
  dependencies        : [glib_dep, gio_dep],
  include_directories : include_directories('../src'),
)
test('console keymap validation', keymap_validation_test)

xkb_validation_test = executable(
  'test-xkb-validation',
  ['test-xkb-validation.c', '../src/rcl-xkb-config.c', '../src/rcl-xkb-validation.c'],
  dependencies        : [glib_dep, gio_dep, xkbcommon_dep],
  include_directories : include_directories('../src'),
)
test('XKB keymap compilation validation', xkb_validation_test)

keymap_conversion_test = executable(
  'test-keymap-conversion',
  ['test-keymap-conversion.c', '../src/rcl-keymap-conversion.c',
   '../src/rcl-keymap-validation.c', '../src/rcl-xkb-config.c',
   '../src/rcl-xkb-validation.c'],
  dependencies : [glib_dep, gio_dep, xkbcommon_dep],
  include_directories : include_directories('../src'),
)
test('upstream keyboard conversion', keymap_conversion_test)

# Native localectl smoke tests do not require a running system bus.
test('native localectl help', native_localectl, args : ['--help'])
test('native localectl version', native_localectl, args : ['--version'])

native_localectl_dbus_test = executable(
  'test-localectl-dbus',
  ['test-localectl-dbus.c', '../src/localectl/localectl-dbus.c'],
  dependencies        : [glib_dep, gio_dep],
  include_directories : include_directories('../src/localectl'),
)

test('native localectl typed D-Bus requests', native_localectl_dbus_test,
     env : ['RCL_TEST_LOCALECTL=' + native_localectl.full_path()],
     depends : native_localectl,
     timeout : 30)

native_localectl_locale_test = executable(
  'test-localectl-locale',
  ['test-localectl-locale.c', '../src/localectl/localectl-locale.c'],
  dependencies        : [glib_dep, gio_dep],
  include_directories : include_directories('../src/localectl'),
)
test('native localectl locale argument parsing', native_localectl_locale_test)
test('native localectl list locales', native_localectl,
     args : ['--no-pager', 'list-locales', 'C'])

native_localectl_keymap_test = executable(
  'test-localectl-keymap',
  ['test-localectl-keymap.c', '../src/localectl/localectl-keymap.c',
   '../src/rcl-keymap-validation.c'],
  dependencies        : [glib_dep, gio_dep],
  include_directories : include_directories('../src/localectl'),
)
test('native localectl console keymaps', native_localectl_keymap_test)

native_localectl_xkb_test = executable(
  'test-localectl-xkb',
  ['test-localectl-xkb.c', '../src/localectl/localectl-xkb.c',
   '../src/rcl-xkb-config.c'],
  dependencies        : [glib_dep, gio_dep],
  include_directories : include_directories('../src/localectl'),
)
test('native localectl XKB parsing and enumeration', native_localectl_xkb_test)

native_localectl_pager_test = executable(
  'test-localectl-pager',
  ['test-localectl-pager.c', '../src/localectl/localectl-pager.c'],
  dependencies        : [glib_dep, gio_dep],
  include_directories : include_directories('../src/localectl'),
)
test('native localectl secure pager policy', native_localectl_pager_test)

# Assert exact CLI failures, not merely nonzero exits (a crash is not success).
native_localectl_python = find_program('python3')
native_localectl_cli_script = files('test-localectl-cli.py')
test('native localectl rejects unsupported commands', native_localectl_python,
     args : [native_localectl_cli_script, native_localectl.full_path(), 'reject', 'Unknown command', 'not-a-command'],
     depends : native_localectl,
     timeout : 20)
test('native localectl missing locale arguments', native_localectl_python,
     args : [native_localectl_cli_script, native_localectl.full_path(), 'reject', 'set-locale requires', 'set-locale'],
     depends : native_localectl,
     timeout : 20)
test('native localectl missing unset arguments', native_localectl_python,
     args : [native_localectl_cli_script, native_localectl.full_path(), 'reject', 'unset-locale requires', 'unset-locale'],
     depends : native_localectl,
     timeout : 20)
test('native localectl missing keymap arguments', native_localectl_python,
     args : [native_localectl_cli_script, native_localectl.full_path(), 'reject', 'set-keymap requires', '--no-convert', 'set-keymap'],
     depends : native_localectl,
     timeout : 20)
test('native localectl rejects unsafe keymap', native_localectl_python,
     args : [native_localectl_cli_script, native_localectl.full_path(), 'reject', 'Invalid console keymap name', 'set-keymap', '--no-convert', '../us'],
     depends : native_localectl,
     timeout : 20)
test('native localectl missing X11 arguments', native_localectl_python,
     args : [native_localectl_cli_script, native_localectl.full_path(), 'reject', 'set-x11-keymap requires', 'set-x11-keymap'],
     depends : native_localectl,
     timeout : 20)
test('native localectl rejects invalid X11 layout', native_localectl_python,
     args : [native_localectl_cli_script, native_localectl.full_path(), 'reject', 'Invalid X11 keyboard value', '--no-convert', 'set-x11-keymap', 'us,,es'],
     depends : native_localectl,
     timeout : 20)

test('native localectl terminal pager integration', native_localectl_python,
     args : [native_localectl_cli_script, native_localectl.full_path(), 'pager'],
     depends : native_localectl,
     timeout : 90)

console_runtime_test = executable(
  'test-console-runtime',
  ['test-console-runtime.c', '../src/rcl-console-runtime.c',
   '../src/rcl-keymap-validation.c'],
  dependencies : [glib_dep, gio_dep],
  include_directories : [config_h_inc, include_directories('../src')],
  c_args : ['-DRCL_CONSOLE_RUNTIME_TESTING'],
)
test('console keymap runtime application', console_runtime_test)

# Compile a separate daemon whose defaults path is inside the test build.
# The production executable always reads /etc/default/localed.
idle_defaults_path = join_paths(meson.current_build_dir(), 'idle-test-defaults')
idle_daemon = executable(
  'localed-idle-test',
  localed_sources,
  dependencies : [glib_dep, gio_dep, gio_unix, xkbcommon_dep],
  include_directories : [config_h_inc, include_directories('../src')],
  c_args : ['-DRCL_DEFAULTS_FILE="@0@"'.format(idle_defaults_path)],
)
test('daemon idle termination', native_localectl_python,
     args : [files('test-daemon-idle.py'), idle_daemon.full_path(), idle_defaults_path],
     depends : idle_daemon,
     timeout : 45)

defaults_test = executable(
  'test-defaults',
  ['test-defaults.c', '../src/rcl-defaults.c'],
  dependencies : glib_dep,
  include_directories : include_directories('../src'),
)
test('daemon defaults parsing', defaults_test)
