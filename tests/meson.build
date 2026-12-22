file_mode_test = executable(
  'test-file-mode',
  'test-file-mode.c',
  dependencies        : [glib_dep, gio_dep],
  include_directories : include_directories('../src', '../src/backends/gnome'),
)

test('configuration file mode preservation', file_mode_test)

dbus_lifecycle_test = executable(
  'test-dbus-lifecycle',
  [
    'test-dbus-lifecycle.c',
    '../src/rcl-accounts-service.c',
    '../src/rcl-file-transaction.c',
    '../src/rcl-xkb-config.c',
    '../src/rcl-locale.c',
  ],
  dependencies        : [glib_dep, gio_dep, gio_unix],
  include_directories : [config_h_inc, include_directories('../src')],
  c_args              : ['-DRCL_LOCALE_TESTING'],
)

test(
  'D-Bus lifecycle and resource cleanup',
  dbus_lifecycle_test,
  is_parallel : false,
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

if get_option('desktop-backend') == 'gnome'
  input_sources_test = executable(
    'test-input-sources',
    [
      'backends/gnome/test-input-sources.c',
      '../src/backends/gnome/gnome-backend.c',
      '../src/backends/backend-interface.c',
      '../src/rcl-file-transaction.c',
      '../src/rcl-xkb-config.c',
      '../src/rcl-locale.c',
    ],
    dependencies        : [glib_dep, gio_dep, gio_unix],
    include_directories : [config_h_inc, include_directories('../src', '../src/backends/gnome')],
    c_args : ['-DRCL_BACKEND_TESTING'],
  )
  
  test(
    'GNOME input-sources backend lifecycle',
    input_sources_test,
    is_parallel : false,
    timeout : 30,
    env : ['G_DEBUG=fatal-warnings', 'G_SLICE=always-malloc'],
  )
  
endif

if get_option('desktop-backend') == 'plasma6'
  plasma6_input_sources_test = executable(
    'test-plasma6-input-sources',
    [
      'backends/plasma6/test-input-sources.c',
      '../src/backends/plasma6/plasma6-backend.c',
      '../src/backends/plasma6/plasma6-input-sources-helper.c',
      '../src/backends/backend-interface.c',
      '../src/rcl-file-transaction.c',
      '../src/rcl-xkb-config.c',
      '../src/rcl-locale.c',
    ],
    dependencies        : [glib_dep, gio_dep, gio_unix],
    include_directories : [
      config_h_inc,
      include_directories('../src', '../src/backends', '../src/backends/plasma6'),
    ],
    c_args : ['-DRCL_BACKEND_TESTING'],
  )

  test(
    'Plasma 6 input-sources backend lifecycle',
    plasma6_input_sources_test,
    is_parallel : false,
    timeout : 30,
    env : ['G_DEBUG=fatal-warnings', 'G_SLICE=always-malloc'],
  )
endif

# Verify stdout protocol isolation for both desktop helper configurations.
if get_option('desktop-backend') != 'none'
  helper_protocol_stub = executable(
    'test-helper-protocol-stub',
    ['test-helper-protocol-stub.c', '../src/backends/input-sources-helper.c'],
    dependencies : [glib_dep, gio_dep],
    include_directories : [config_h_inc, include_directories('../src/backends')],
  )
  helper_test_python = import('python').find_installation()
  test('input-sources helper stdout protocol', helper_test_python,
    args : [files('test-helper-protocol.py'), 'protocol', helper_protocol_stub],
  )
  if get_option('desktop-backend') == 'gnome'
    schema_compiler = find_program('glib-compile-schemas')
    test('GNOME helper configured MRU selection', helper_test_python,
      args : [files('test-helper-protocol.py'), 'gnome',
              input_sources_helper, schema_compiler.full_path()],
      timeout : 60,
    )
  endif
endif

# Meson already requires Python; use its standard library to verify the
# actual configured installation manifest and shipped Polkit defaults.
polkit_test_python = import('python').find_installation()
test(
  'Polkit policy and installation manifest',
  polkit_test_python,
  args : [files('test-polkit-policy.py'),
          meson.project_source_root(), meson.project_build_root()],
)

# Verify that test-enabled builds cannot point at the host's live settings.
test(
  'isolated test configuration paths',
  polkit_test_python,
  args : [files('test-isolated-config-paths.py'), meson.project_build_root()],
)
