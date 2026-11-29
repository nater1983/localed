/*
 * Copyright (C) 2026 Nathaniel Russell
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * Exercise locale1 D-Bus authorization and repeated lifecycle cleanup
 * against an isolated in-process D-Bus daemon. No host system bus is touched.
 */
#include "config.h"
#include "rcl-test-config.h"

#include <errno.h>

#include <gio/gio.h>
#include <glib.h>
#include <glib/gstdio.h>
#include <string.h>
#include <unistd.h>

#include "rcl-locale.h"
#include "rcl-locale-validation.h"


typedef struct
{
  GTestDBus *bus;
  gchar *address;
  gchar *previous_system_bus_address;
  GDBusConnection *client;
  gchar *config_dir;
} Fixture;

/* Only one fixture is active in a test process. Each gets a fresh private
 * directory, so separate test processes and repeated runs cannot collide. */
static gchar *test_paths[RCL_TEST_FILE_COUNT];
static const gchar *const fixture_maps[] = {
  "uk.map", "us.map", "de.map.gz", "ch-fr.map"
};

const gchar *
rcl_locale_test_get_path(RclLocaleTestFile file)
{
  g_assert_cmpuint((guint) file, <, RCL_TEST_FILE_COUNT);
  g_assert_nonnull(test_paths[file]);
  return test_paths[file];
}

static void
fixture_config_setup(Fixture *fixture)
{
  static const gchar *const names[RCL_TEST_FILE_COUNT] = {
    [RCL_TEST_LANG_SH] = "lang.sh",
    [RCL_TEST_LANG_CSH] = "lang.csh",
    [RCL_TEST_RC_KEYMAP] = "rc.keymap",
    [RCL_TEST_RC_KEYMAP_TOGGLE] = "rc.keymap.toggle",
    [RCL_TEST_X11_KEYBOARD] = "00-keyboard.conf"
  };

  fixture->config_dir = g_build_filename(RCL_TEST_CONFIG_ROOT,
                                        "locale1-test-XXXXXX", NULL);
  if (!g_mkdtemp(fixture->config_dir))
    g_error("Cannot create isolated test configuration: %s", g_strerror(errno));

  for (guint i = 0; i < RCL_TEST_FILE_COUNT; i++) {
    g_assert_null(test_paths[i]);
    test_paths[i] = g_build_filename(fixture->config_dir, names[i], NULL);
  }

  /* The daemon's test-only search root is this fixture directory. */
  for (guint i = 0; i < G_N_ELEMENTS(fixture_maps); i++) {
    g_autofree gchar *path = g_build_filename(fixture->config_dir, fixture_maps[i], NULL);
    g_autoptr(GError) error = NULL;
    g_assert_true(g_file_set_contents(path, "", 0, &error));
    g_assert_no_error(error);
  }

  /* Retain independent fail-closed checks before any daemon is constructed. */
  g_assert_cmpstr(RCL_LANG_SH_FILE, !=, "/etc/profile.d/lang.sh");
  g_assert_cmpstr(RCL_LANG_CSH_FILE, !=, "/etc/profile.d/lang.csh");
  g_assert_cmpstr(RCL_RC_KEYMAP_FILE, !=, "/etc/rc.d/rc.keymap");
  g_assert_cmpstr(RCL_RC_KEYMAP_TOGGLE_FILE, !=, "/etc/rc.d/rc.keymap.toggle");
  g_assert_cmpstr(RCL_X11_KEYBOARD_FILE, !=, "/etc/X11/xorg.conf.d/00-keyboard.conf");
}

static void
fixture_config_teardown(Fixture *fixture)
{
  for (guint i = 0; i < RCL_TEST_FILE_COUNT; i++) {
    if (g_unlink(test_paths[i]) != 0 && errno != ENOENT)
      g_error("Cannot remove test file %s: %s", test_paths[i], g_strerror(errno));
    g_clear_pointer(&test_paths[i], g_free);
  }
  for (guint i = 0; i < G_N_ELEMENTS(fixture_maps); i++) {
    g_autofree gchar *path = g_build_filename(fixture->config_dir, fixture_maps[i], NULL);
    g_assert_cmpint(g_unlink(path), ==, 0);
  }
  if (g_rmdir(fixture->config_dir) != 0)
    g_error("Cannot remove test directory %s: %s",
            fixture->config_dir, g_strerror(errno));
  g_clear_pointer(&fixture->config_dir, g_free);
}

static GDBusConnection *
connect_test_bus(const gchar *address)
{
  GError *error = NULL;
  GDBusConnection *connection =
    g_dbus_connection_new_for_address_sync(
      address,
      G_DBUS_CONNECTION_FLAGS_AUTHENTICATION_CLIENT |
      G_DBUS_CONNECTION_FLAGS_MESSAGE_BUS_CONNECTION,
      NULL, NULL, &error);

  g_assert_no_error(error);
  g_assert_nonnull(connection);
  g_dbus_connection_set_exit_on_close(connection, FALSE);
  return connection;
}

static void
fixture_setup(Fixture *fixture, gconstpointer user_data)
{
  fixture_config_setup(fixture);
  fixture->bus = g_test_dbus_new(G_TEST_DBUS_NONE);
  g_test_dbus_up(fixture->bus);

  fixture->address = g_strdup(g_test_dbus_get_bus_address(fixture->bus));
  g_assert_nonnull(fixture->address);
  fixture->previous_system_bus_address =
    g_strdup(g_getenv("DBUS_SYSTEM_BUS_ADDRESS"));

  /* The production monitor deliberately connects to the system bus. */
  g_setenv("DBUS_SYSTEM_BUS_ADDRESS", fixture->address, TRUE);

  fixture->client = connect_test_bus(fixture->address);
}

static void
fixture_teardown(Fixture *fixture, gconstpointer user_data)
{
  if (fixture->client) {
    g_dbus_connection_close_sync(fixture->client, NULL, NULL);
    g_clear_object(&fixture->client);
  }

  g_test_dbus_down(fixture->bus);
  g_clear_object(&fixture->bus);
  if (fixture->previous_system_bus_address)
    g_setenv("DBUS_SYSTEM_BUS_ADDRESS",
             fixture->previous_system_bus_address, TRUE);
  else
    g_unsetenv("DBUS_SYSTEM_BUS_ADDRESS");
  g_free(fixture->previous_system_bus_address);
  g_free(fixture->address);
  fixture_config_teardown(fixture);
}

static void
iterate_for(guint milliseconds)
{
  gint64 deadline = g_get_monotonic_time() + ((gint64) milliseconds * 1000);

  while (g_get_monotonic_time() < deadline) {
    while (g_main_context_iteration(NULL, FALSE))
      ;
    g_usleep(1000);
  }
}

static void
test_repeated_start_stop_cleanup(Fixture *fixture, gconstpointer user_data)
{
  for (guint i = 0; i < 20; i++) {
    RclLocaleDaemon *daemon =
      g_object_new(RCL_TYPE_LOCALE_DAEMON, NULL);

    g_assert_nonnull(daemon);

    /* Exercise real object registration and repeated shutdown cleanup. */
    g_assert_true(rcl_daemon_startup(RCL_DAEMON(daemon),
                                     fixture->client));
    iterate_for(5);

    rcl_daemon_shutdown(RCL_DAEMON(daemon));
    rcl_daemon_shutdown(RCL_DAEMON(daemon));
    g_object_unref(daemon);

    /* Drain queued name-watch/closed callbacks after each disposal. */
    iterate_for(5);
  }
}

/* A minimal PolicyKit Authority used to exercise the daemon's direct D-Bus
 * authorization path without invoking the host polkitd or modifying files. */
#define TEST_POLKIT_NAME "org.freedesktop.PolicyKit1"
#define TEST_POLKIT_PATH "/org/freedesktop/PolicyKit1/Authority"

typedef struct
{
  gboolean hold_check;
  gboolean late_success;
  gboolean authorized;
  gboolean check_seen;
  gboolean cancel_seen;
  gboolean client_done;
  guint check_flags;
  gchar *check_cancellation_id;
  gchar *cancel_cancellation_id;
  GError *client_error;
  GVariant *client_reply;
  GDBusMethodInvocation *pending_check;
} PolkitFixture;

static const gchar test_polkit_xml[] =
  "<node>"
  " <interface name='org.freedesktop.PolicyKit1.Authority'>"
  "  <method name='CheckAuthorization'>"
  "   <arg type='(sa{sv})' direction='in'/>"
  "   <arg type='s' direction='in'/>"
  "   <arg type='a{ss}' direction='in'/>"
  "   <arg type='u' direction='in'/>"
  "   <arg type='s' direction='in'/>"
  "   <arg type='(bba{ss})' direction='out'/>"
  "  </method>"
  "  <method name='CancelCheckAuthorization'>"
  "   <arg type='s' direction='in'/>"
  "  </method>"
  " </interface>"
  "</node>";

static void
polkit_method_call(GDBusConnection *connection,
                   const gchar *sender,
                   const gchar *object_path,
                   const gchar *interface_name,
                   const gchar *method_name,
                   GVariant *parameters,
                   GDBusMethodInvocation *invocation,
                   gpointer user_data)
{
  PolkitFixture *fixture = user_data;

  if (g_str_equal(method_name, "CheckAuthorization")) {
    GVariant *id_value = g_variant_get_child_value(parameters, 4);
    GVariant *flags_value = g_variant_get_child_value(parameters, 3);
    const gchar *id = g_variant_get_string(id_value, NULL);

    fixture->check_flags = g_variant_get_uint32(flags_value);
    g_variant_unref(flags_value);
    fixture->check_seen = TRUE;
    g_free(fixture->check_cancellation_id);
    fixture->check_cancellation_id = g_strdup(id);
    g_variant_unref(id_value);

    if (fixture->hold_check) {
      fixture->pending_check = g_object_ref(invocation);
      return;
    }

    g_dbus_method_invocation_return_value(
      invocation,
      g_variant_new("((bb@a{ss}))", fixture->authorized, FALSE,
                    g_variant_new_array(G_VARIANT_TYPE("{ss}"), NULL, 0)));
    return;
  }

  if (g_str_equal(method_name, "CancelCheckAuthorization")) {
    GVariant *id_value = g_variant_get_child_value(parameters, 0);
    const gchar *id = g_variant_get_string(id_value, NULL);

    fixture->cancel_seen = TRUE;
    g_free(fixture->cancel_cancellation_id);
    fixture->cancel_cancellation_id = g_strdup(id);
    g_variant_unref(id_value);
    if (fixture->pending_check) {
      if (fixture->late_success)
        g_dbus_method_invocation_return_value(
          fixture->pending_check,
          g_variant_new("((bb@a{ss}))", TRUE, FALSE,
                        g_variant_new_array(G_VARIANT_TYPE("{ss}"), NULL, 0)));
      else
        g_dbus_method_invocation_return_dbus_error(
          fixture->pending_check,
          "org.freedesktop.PolicyKit1.Error.Cancelled",
          "Test authorization was cancelled");
      g_clear_object(&fixture->pending_check);
    }
    g_dbus_method_invocation_return_value(invocation, NULL);
    return;
  }

  g_dbus_method_invocation_return_dbus_error(
    invocation, "org.freedesktop.DBus.Error.UnknownMethod",
    "Unknown test PolicyKit method");
}

static const GDBusInterfaceVTable test_polkit_vtable = {
  polkit_method_call, NULL, NULL, { 0 }
};

static void
polkit_client_call_done(GObject *source,
                        GAsyncResult *result,
                        gpointer user_data)
{
  PolkitFixture *fixture = user_data;
  GVariant *reply;

  reply = g_dbus_connection_call_finish(G_DBUS_CONNECTION(source),
                                        result, &fixture->client_error);

  /*
   * Some tests reuse this fixture for sequential asynchronous calls.  Release
   * the previous reply before storing the next one.
   */
  g_clear_pointer(&fixture->client_reply, g_variant_unref);
  fixture->client_reply = reply;
  fixture->client_done = TRUE;
}

static gboolean
polkit_condition(gpointer user_data)
{
  PolkitFixture *fixture = user_data;
  return fixture->client_done;
}

static gboolean
polkit_check_condition(gpointer user_data)
{
  PolkitFixture *fixture = user_data;
  return fixture->check_seen;
}

static gboolean
polkit_cancel_condition(gpointer user_data)
{
  PolkitFixture *fixture = user_data;
  return fixture->cancel_seen && fixture->client_done;
}

static void
iterate_until(PolkitFixture *fixture,
              gboolean (*condition)(gpointer),
              guint timeout_ms)
{
  gint64 deadline = g_get_monotonic_time() + ((gint64) timeout_ms * 1000);

  while (!condition(fixture) && g_get_monotonic_time() < deadline) {
    while (g_main_context_iteration(NULL, FALSE))
      ;
    g_usleep(1000);
  }
  g_assert_true(condition(fixture));
}

static void
polkit_fixture_free(PolkitFixture *fixture)
{
  g_free(fixture->check_cancellation_id);
  g_free(fixture->cancel_cancellation_id);
  g_clear_error(&fixture->client_error);
  g_clear_pointer(&fixture->client_reply, g_variant_unref);
  g_clear_object(&fixture->pending_check);
}

static void
test_invalid_x11_keyboard_rejected_before_polkit(Fixture *fixture,
                                                  gconstpointer user_data)
{
  GDBusConnection *daemon_bus = connect_test_bus(fixture->address);
  PolkitFixture call = { 0 };
  RclDaemon *daemon = rcl_daemon_new();

  g_assert_true(rcl_daemon_startup(daemon, daemon_bus));

  /* Reject unsafe syntax and unresolvable definitions before Polkit. */
  const struct { const gchar *layout; const gchar *variant; } invalid[] = {
    { "us;touch", "" },
    { "localed_nonexistent_987654321", "" },
    { "us", "localed_nonexistent_987654321" }
  };
  for (guint i = 0; i < G_N_ELEMENTS(invalid); i++)
  {
    call.client_done = FALSE;
    call.check_seen = FALSE;
    g_clear_error(&call.client_error);
    g_dbus_connection_call(
      fixture->client, g_dbus_connection_get_unique_name(daemon_bus),
      "/org/freedesktop/locale1", "org.freedesktop.locale1", "SetX11Keyboard",
      g_variant_new("(ssssbb)", invalid[i].layout, "pc105", invalid[i].variant,
                    "", TRUE, TRUE),
      NULL, G_DBUS_CALL_FLAGS_NONE, 5000, NULL,
      polkit_client_call_done, &call);
    iterate_until(&call, polkit_condition, 5000);
    g_assert_error(call.client_error, G_DBUS_ERROR, G_DBUS_ERROR_INVALID_ARGS);
    g_assert_false(call.check_seen);
    g_assert_false(g_file_test(RCL_X11_KEYBOARD_FILE, G_FILE_TEST_EXISTS));
    g_assert_false(g_file_test(RCL_RC_KEYMAP_FILE, G_FILE_TEST_EXISTS));
    g_assert_false(g_file_test(RCL_RC_KEYMAP_TOGGLE_FILE, G_FILE_TEST_EXISTS));
  }

  polkit_fixture_free(&call);
  rcl_daemon_shutdown(daemon);
  g_object_unref(daemon);
  g_dbus_connection_close_sync(daemon_bus, NULL, NULL);
  g_object_unref(daemon_bus);
}

static gchar *
get_locale_string_property ( Fixture *fixture,
                             GDBusConnection *daemon_bus,
                             PolkitFixture *polkit_fixture,
                             const gchar *property_name )
{
  GVariant *value;
  gchar *result;

  polkit_fixture->client_done = FALSE;
  g_clear_error( &polkit_fixture->client_error );

  g_dbus_connection_call(
    fixture->client, g_dbus_connection_get_unique_name(daemon_bus),
    "/org/freedesktop/locale1", "org.freedesktop.DBus.Properties", "Get",
    g_variant_new("(ss)", "org.freedesktop.locale1", property_name),
    G_VARIANT_TYPE("(v)"), G_DBUS_CALL_FLAGS_NONE, 3000, NULL,
    polkit_client_call_done, polkit_fixture );

  iterate_until( polkit_fixture, polkit_condition, 5000 );
  g_assert_no_error( polkit_fixture->client_error );
  g_assert_nonnull( polkit_fixture->client_reply );

  g_variant_get( polkit_fixture->client_reply, "(v)", &value );
  result = g_variant_dup_string( value, NULL );
  g_variant_unref( value );

  return result;
}

static void
test_authorized_x11_keyboard_update(Fixture *fixture, gconstpointer user_data)
{
  GError *error = NULL;
  guint runtime_before = rcl_locale_test_runtime_count();
  GDBusConnection *daemon_bus = connect_test_bus(fixture->address);
  GDBusConnection *polkit_bus = connect_test_bus(fixture->address);
  GDBusNodeInfo *node = g_dbus_node_info_new_for_xml(test_polkit_xml, &error);
  PolkitFixture polkit_fixture = { .authorized = TRUE };
  RclDaemon *daemon = rcl_daemon_new();
  guint registration_id;
  guint name_result;
  GVariant *reply;
  GVariant *property;
  gchar *contents = NULL;
  gsize contents_len = 0;
  gchar *expected_path = g_strdup(RCL_X11_KEYBOARD_FILE);

  /*
   * The fixture supplies isolated configuration paths. Keep the explicit
   * safety assertions as a second line of defense.
   */
  g_assert_cmpstr(expected_path, !=, "/etc/X11/xorg.conf.d/00-keyboard.conf");
  g_assert_cmpstr(RCL_RC_KEYMAP_FILE, !=, "/etc/rc.d/rc.keymap");
  g_assert_cmpstr(RCL_RC_KEYMAP_TOGGLE_FILE, !=,
                  "/etc/rc.d/rc.keymap.toggle");

  g_assert_no_error(error);
  g_assert_nonnull(node);
  g_assert_true(rcl_daemon_startup(daemon, daemon_bus));

  reply = g_dbus_connection_call_sync(
    polkit_bus, "org.freedesktop.DBus", "/org/freedesktop/DBus",
    "org.freedesktop.DBus", "RequestName",
    g_variant_new("(su)", TEST_POLKIT_NAME, 0u),
    G_VARIANT_TYPE("(u)"), G_DBUS_CALL_FLAGS_NONE, 3000, NULL, &error);
  g_assert_no_error(error);
  g_variant_get(reply, "(u)", &name_result);
  g_variant_unref(reply);
  g_assert_true(name_result == 1u || name_result == 4u);

  registration_id = g_dbus_connection_register_object(
    polkit_bus, TEST_POLKIT_PATH,
    g_dbus_node_info_lookup_interface(node,
                                      "org.freedesktop.PolicyKit1.Authority"),
    &test_polkit_vtable, &polkit_fixture, NULL, &error);
  g_assert_no_error(error);
  g_assert_cmpuint(registration_id, >, 0);

  g_dbus_connection_call(
    fixture->client, g_dbus_connection_get_unique_name(daemon_bus),
    "/org/freedesktop/locale1", "org.freedesktop.locale1", "SetX11Keyboard",
    g_variant_new("(ssssbb)", "ch", "pc105", "fr", "", TRUE, TRUE),
    NULL, G_DBUS_CALL_FLAGS_NONE, 5000, NULL,
    polkit_client_call_done, &polkit_fixture);

  iterate_until(&polkit_fixture, polkit_condition, 5000);
  g_assert_true(polkit_fixture.check_seen);
  g_assert_no_error(polkit_fixture.client_error);
  g_assert_cmpuint(rcl_locale_test_runtime_count(), ==, runtime_before + 1);

  g_assert_true(g_file_get_contents(expected_path, &contents,
                                    &contents_len, &error));
  g_assert_no_error(error);
  g_assert_nonnull(strstr(contents, "Identifier \"system-keyboard\""));
  g_assert_nonnull(strstr(contents, "Option \"XkbLayout\" \"ch\""));
  g_assert_nonnull(strstr(contents, "Option \"XkbModel\" \"pc105\""));
  g_assert_nonnull(strstr(contents, "Option \"XkbVariant\" \"fr\""));
  g_free(contents);

  /*
   * Reverse conversion must respect the XKB variant: Swiss French maps to
   * the Slackware console keymap ch-fr, not the generic ch keymap.
   */
  g_assert_true(g_file_get_contents(RCL_RC_KEYMAP_FILE, &contents,
                                    &contents_len, &error));
  g_assert_no_error(error);
  g_assert_nonnull(strstr(contents, "loadkeys \"ch-fr\""));
  g_free(contents);

  /*
   * Exercise the opposite direction as well: the Slackware "uk" keymap
   * converts to X11 layout "gb".
   */
  polkit_fixture.client_done = FALSE;
  g_clear_error(&polkit_fixture.client_error);
  g_dbus_connection_call(
    fixture->client, g_dbus_connection_get_unique_name(daemon_bus),
    "/org/freedesktop/locale1", "org.freedesktop.locale1", "SetVConsoleKeyboard",
    g_variant_new("(ssbb)", "uk", "", TRUE, TRUE),
    NULL, G_DBUS_CALL_FLAGS_NONE, 5000, NULL,
    polkit_client_call_done, &polkit_fixture);
  iterate_until(&polkit_fixture, polkit_condition, 5000);
  g_assert_no_error(polkit_fixture.client_error);

  g_assert_true(g_file_get_contents(RCL_RC_KEYMAP_FILE, &contents,
                                    &contents_len, &error));
  g_assert_no_error(error);
  g_assert_cmpuint(rcl_locale_test_runtime_count(), ==, runtime_before + 2);
  g_assert_nonnull(strstr(contents, "loadkeys \"uk\""));
  g_free(contents);

  g_assert_true(g_file_get_contents(expected_path, &contents,
                                    &contents_len, &error));
  g_assert_no_error(error);
  g_assert_nonnull(strstr(contents, "Option \"XkbLayout\" \"gb\""));
  g_assert_nonnull(strstr(contents, "Option \"XkbModel\" \"pc105\""));
  g_assert_nonnull(strstr(contents, "Option \"XkbOptions\" \"terminate:ctrl_alt_bksp\""));
  g_free(contents);

  /*
   * Do not use call_sync() here: the daemon's object is dispatched by this
   * same test thread's main context, so a synchronous call would deadlock
   * while waiting for the property handler.
   */
  polkit_fixture.client_done = FALSE;
  g_dbus_connection_call(
    fixture->client, g_dbus_connection_get_unique_name(daemon_bus),
    "/org/freedesktop/locale1", "org.freedesktop.DBus.Properties", "Get",
    g_variant_new("(ss)", "org.freedesktop.locale1", "X11Layout"),
    G_VARIANT_TYPE("(v)"), G_DBUS_CALL_FLAGS_NONE, 3000, NULL,
    polkit_client_call_done, &polkit_fixture);
  iterate_until(&polkit_fixture, polkit_condition, 5000);
  g_assert_no_error(polkit_fixture.client_error);
  g_assert_nonnull(polkit_fixture.client_reply);
  g_variant_get(polkit_fixture.client_reply, "(v)", &property);
  g_assert_cmpstr(g_variant_get_string(property, NULL), ==, "gb");
  g_variant_unref(property);

  /*
   * Failure injection: update both console files, then fail the Xorg rename.
   * The transaction must restore the original keymap and toggle sidecar and
   * leave the X11 file and all D-Bus properties at their pre-call values.
   */
  {
    gchar *before_keymap = NULL;
    gchar *before_toggle = NULL;
    gchar *before_x11 = NULL;
    gchar *after = NULL;

    g_assert_true(g_file_get_contents(RCL_RC_KEYMAP_FILE, &before_keymap,
                                      NULL, &error));
    g_assert_no_error(error);
    g_assert_true(g_file_set_contents(RCL_RC_KEYMAP_TOGGLE_FILE,
                                      "old-toggle\n", -1, &error));
    g_assert_no_error(error);

    /* Refresh the daemon cache so the toggle property reflects the fixture. */
    rcl_daemon_sync_dbus_properties(RCL_LOCALE_DAEMON(daemon));

    g_assert_true(g_file_get_contents(RCL_RC_KEYMAP_TOGGLE_FILE,
                                      &before_toggle, NULL, &error));
    g_assert_no_error(error);
    g_assert_true(g_file_get_contents(expected_path, &before_x11,
                                      NULL, &error));
    g_assert_no_error(error);

    /* Missing primary/toggle and unsafe names fail before authorization;
     * all three configuration files must remain byte-for-byte unchanged. */
    const struct { const gchar *keymap; const gchar *toggle; gint code; } bad[] = {
      { "localed-missing-987654321", "", G_DBUS_ERROR_FAILED },
      { "uk", "localed-missing-987654321", G_DBUS_ERROR_FAILED },
      { "-C", "", G_DBUS_ERROR_INVALID_ARGS },
      { "uk", "../us", G_DBUS_ERROR_INVALID_ARGS },
    };
    for (guint i = 0; i < G_N_ELEMENTS(bad); i++) {
      polkit_fixture.client_done = FALSE;
      polkit_fixture.check_seen = FALSE;
      g_clear_error(&polkit_fixture.client_error);
      g_dbus_connection_call(fixture->client, g_dbus_connection_get_unique_name(daemon_bus),
        "/org/freedesktop/locale1", "org.freedesktop.locale1", "SetVConsoleKeyboard",
        g_variant_new("(ssbb)", bad[i].keymap, bad[i].toggle, TRUE, TRUE),
        NULL, G_DBUS_CALL_FLAGS_NONE, 5000, NULL,
        polkit_client_call_done, &polkit_fixture);
      iterate_until(&polkit_fixture, polkit_condition, 5000);
      g_assert_error(polkit_fixture.client_error, G_DBUS_ERROR, bad[i].code);
      g_assert_false(polkit_fixture.check_seen);
      g_assert_true(g_file_get_contents(RCL_RC_KEYMAP_FILE, &after, NULL, &error));
      g_assert_no_error(error);
      g_assert_cmpstr(after, ==, before_keymap);
      g_clear_pointer(&after, g_free);
      g_assert_true(g_file_get_contents(RCL_RC_KEYMAP_TOGGLE_FILE, &after, NULL, &error));
      g_assert_no_error(error);
      g_assert_cmpstr(after, ==, before_toggle);
      g_clear_pointer(&after, g_free);
      g_assert_true(g_file_get_contents(expected_path, &after, NULL, &error));
      g_assert_no_error(error);
      g_assert_cmpstr(after, ==, before_x11);
      g_clear_pointer(&after, g_free);
    }

    {
      const gchar *failure_paths[] = {
        RCL_RC_KEYMAP_FILE,
        RCL_RC_KEYMAP_TOGGLE_FILE,
        expected_path
      };
      guint i;

      for( i = 0; i < G_N_ELEMENTS(failure_paths); i++ )
      {
        rcl_locale_test_fail_rename_to( failure_paths[i] );
        polkit_fixture.client_done = FALSE;
        g_clear_error( &polkit_fixture.client_error );
        g_dbus_connection_call(
          fixture->client, g_dbus_connection_get_unique_name(daemon_bus),
          "/org/freedesktop/locale1", "org.freedesktop.locale1",
          "SetVConsoleKeyboard",
          g_variant_new("(ssbb)", "de", "us", TRUE, TRUE),
          NULL, G_DBUS_CALL_FLAGS_NONE, 5000, NULL,
          polkit_client_call_done, &polkit_fixture );
        iterate_until( &polkit_fixture, polkit_condition, 5000 );
        rcl_locale_test_fail_rename_to( NULL );

        g_assert_nonnull( polkit_fixture.client_error );
        g_assert_nonnull( strstr( polkit_fixture.client_error->message,
                                  "rename(" ) );

        g_assert_true( g_file_get_contents(RCL_RC_KEYMAP_FILE, &after,
                                           NULL, &error) );
        g_assert_no_error( error );
        g_assert_cmpstr( after, ==, before_keymap );
        g_clear_pointer( &after, g_free );

        g_assert_true( g_file_get_contents(RCL_RC_KEYMAP_TOGGLE_FILE, &after,
                                           NULL, &error) );
        g_assert_no_error( error );
        g_assert_cmpstr( after, ==, before_toggle );
        g_clear_pointer( &after, g_free );

        g_assert_true( g_file_get_contents(expected_path, &after,
                                           NULL, &error) );
        g_assert_no_error( error );
        g_assert_cmpstr( after, ==, before_x11 );
        g_clear_pointer( &after, g_free );
      }
    }

    after = get_locale_string_property(fixture, daemon_bus,
                                       &polkit_fixture, "VConsoleKeymap");
    g_assert_cmpstr(after, ==, "uk");
    g_clear_pointer(&after, g_free);

    after = get_locale_string_property(fixture, daemon_bus,
                                       &polkit_fixture, "VConsoleKeymapToggle");
    g_assert_cmpstr(after, ==, "old-toggle");
    g_clear_pointer(&after, g_free);

    after = get_locale_string_property(fixture, daemon_bus,
                                       &polkit_fixture, "X11Layout");
    g_assert_cmpstr(after, ==, "gb");
    g_clear_pointer(&after, g_free);

    g_assert_cmpuint(rcl_locale_test_runtime_count(), ==, runtime_before + 2);
    g_free(before_keymap);
    g_free(before_toggle);
    g_free(before_x11);
  }

  /* A failed runtime application is logged but committed configuration
   * still succeeds. An unchanged request must not reapply the console. */
  for (guint i = 0; i < 2; i++)
  {
    if (i == 0)
    {
      rcl_locale_test_runtime_fail_next();
      g_test_expect_message(NULL, G_LOG_LEVEL_WARNING,
                            "*Console keymap saved but runtime application failed*");
    }
    polkit_fixture.client_done = FALSE;
    g_clear_error(&polkit_fixture.client_error);
    g_dbus_connection_call(fixture->client, g_dbus_connection_get_unique_name(daemon_bus),
      "/org/freedesktop/locale1", "org.freedesktop.locale1", "SetVConsoleKeyboard",
      g_variant_new("(ssbb)", "de", "us", FALSE, TRUE),
      NULL, G_DBUS_CALL_FLAGS_NONE, 5000, NULL,
      polkit_client_call_done, &polkit_fixture);
    iterate_until(&polkit_fixture, polkit_condition, 5000);
    g_assert_no_error(polkit_fixture.client_error);
    if (i == 0)
      g_test_assert_expected_messages();
    g_assert_cmpuint(rcl_locale_test_runtime_count(), ==, runtime_before + 3);
    g_assert_true(g_file_get_contents(RCL_RC_KEYMAP_FILE, &contents, NULL, &error));
    g_assert_no_error(error);
    g_assert_nonnull(strstr(contents, "loadkeys \"de\""));
    g_free(contents);
    contents = NULL;
  }

  polkit_fixture_free(&polkit_fixture);
  rcl_daemon_shutdown(daemon);
  g_object_unref(daemon);
  g_dbus_connection_unregister_object(polkit_bus, registration_id);
  g_dbus_node_info_unref(node);
  g_dbus_connection_close_sync(polkit_bus, NULL, NULL);
  g_dbus_connection_close_sync(daemon_bus, NULL, NULL);
  g_object_unref(polkit_bus);
  g_object_unref(daemon_bus);
  unlink(expected_path);
  unlink(RCL_RC_KEYMAP_FILE);
  unlink(RCL_RC_KEYMAP_TOGGLE_FILE);
  g_free(expected_path);
}

static void
test_polkit_denial(Fixture *fixture, gconstpointer user_data)
{
  GError *error = NULL;
  GDBusConnection *daemon_bus = connect_test_bus(fixture->address);
  GDBusConnection *polkit_bus = connect_test_bus(fixture->address);
  GDBusNodeInfo *node = g_dbus_node_info_new_for_xml(test_polkit_xml, &error);
  PolkitFixture polkit_fixture = { 0 };
  RclDaemon *daemon = rcl_daemon_new();
  guint registration_id;
  guint name_result;
  const gchar *locale[] = { "LANG=C", NULL };

  g_assert_no_error(error);
  g_assert_nonnull(node);
  g_assert_true(rcl_daemon_startup(daemon, daemon_bus));

  GVariant *name_reply = g_dbus_connection_call_sync(
    polkit_bus, "org.freedesktop.DBus", "/org/freedesktop/DBus",
    "org.freedesktop.DBus", "RequestName",
    g_variant_new("(su)", TEST_POLKIT_NAME, 0u),
    G_VARIANT_TYPE("(u)"), G_DBUS_CALL_FLAGS_NONE, 3000, NULL, &error);
  g_assert_no_error(error);
  g_variant_get(name_reply, "(u)", &name_result);
  g_variant_unref(name_reply);
  g_assert_true(name_result == 1u || name_result == 4u);

  registration_id = g_dbus_connection_register_object(
    polkit_bus, TEST_POLKIT_PATH,
    g_dbus_node_info_lookup_interface(node,
                                      "org.freedesktop.PolicyKit1.Authority"),
    &test_polkit_vtable, &polkit_fixture, NULL, &error);
  g_assert_no_error(error);
  g_assert_cmpuint(registration_id, >, 0);

  g_dbus_connection_call(
    fixture->client, g_dbus_connection_get_unique_name(daemon_bus),
    "/org/freedesktop/locale1", "org.freedesktop.locale1", "SetLocale",
    g_variant_new("(@asb)", g_variant_new_strv(locale, -1), TRUE),
    NULL, G_DBUS_CALL_FLAGS_NONE, 5000, NULL,
    polkit_client_call_done, &polkit_fixture);

  iterate_until(&polkit_fixture, polkit_condition, 5000);
  g_assert_true(polkit_fixture.check_seen);
  g_assert_nonnull(polkit_fixture.check_cancellation_id);
  g_assert_cmpstr(polkit_fixture.check_cancellation_id, !=, "");
  g_assert_cmpuint(polkit_fixture.check_flags, ==, 1u);
  g_assert_nonnull(polkit_fixture.client_error);
  {
    gchar *remote_error =
      g_dbus_error_get_remote_error(polkit_fixture.client_error);
    g_assert_cmpstr(remote_error, ==, "org.freedesktop.DBus.Error.AuthFailed");
    g_free(remote_error);
  }

  polkit_fixture_free(&polkit_fixture);
  rcl_daemon_shutdown(daemon);
  g_object_unref(daemon);
  g_dbus_connection_unregister_object(polkit_bus, registration_id);
  g_dbus_node_info_unref(node);
  g_dbus_connection_close_sync(polkit_bus, NULL, NULL);
  g_dbus_connection_close_sync(daemon_bus, NULL, NULL);
  g_object_unref(polkit_bus);
  g_object_unref(daemon_bus);
}

static void
test_polkit_cancellation(Fixture *fixture, gconstpointer user_data)
{
  GError *error = NULL;
  GDBusConnection *daemon_bus = connect_test_bus(fixture->address);
  GDBusConnection *polkit_bus = connect_test_bus(fixture->address);
  GDBusNodeInfo *node = g_dbus_node_info_new_for_xml(test_polkit_xml, &error);
  PolkitFixture polkit_fixture = { .hold_check = TRUE,
    .late_success = GPOINTER_TO_INT(user_data) };
  RclDaemon *daemon = rcl_daemon_new();
  guint registration_id;
  guint name_result;
  const gchar *locale[] = { "LANG=C", NULL };

  g_assert_no_error(error);
  g_assert_nonnull(node);
  g_assert_true(rcl_daemon_startup(daemon, daemon_bus));

  GVariant *name_reply = g_dbus_connection_call_sync(
    polkit_bus, "org.freedesktop.DBus", "/org/freedesktop/DBus",
    "org.freedesktop.DBus", "RequestName",
    g_variant_new("(su)", TEST_POLKIT_NAME, 0u),
    G_VARIANT_TYPE("(u)"), G_DBUS_CALL_FLAGS_NONE, 3000, NULL, &error);
  g_assert_no_error(error);
  g_variant_get(name_reply, "(u)", &name_result);
  g_variant_unref(name_reply);
  g_assert_true(name_result == 1u || name_result == 4u);

  registration_id = g_dbus_connection_register_object(
    polkit_bus, TEST_POLKIT_PATH,
    g_dbus_node_info_lookup_interface(node,
                                      "org.freedesktop.PolicyKit1.Authority"),
    &test_polkit_vtable, &polkit_fixture, NULL, &error);
  g_assert_no_error(error);
  g_assert_cmpuint(registration_id, >, 0);

  g_dbus_connection_call(
    fixture->client, g_dbus_connection_get_unique_name(daemon_bus),
    "/org/freedesktop/locale1", "org.freedesktop.locale1", "SetLocale",
    g_variant_new("(@asb)", g_variant_new_strv(locale, -1), TRUE),
    NULL, G_DBUS_CALL_FLAGS_NONE, 5000, NULL,
    polkit_client_call_done, &polkit_fixture);

  iterate_until(&polkit_fixture, polkit_check_condition, 5000);
  g_assert_nonnull(polkit_fixture.check_cancellation_id);
  g_assert_cmpstr(polkit_fixture.check_cancellation_id, !=, "");
  g_assert_cmpuint(polkit_fixture.check_flags, ==, 1u);

  /* Even an expired idle deadline cannot interrupt pending authorization. */
  g_assert_false(rcl_daemon_is_idle(daemon, 0));

  /* Shutting down the daemon cancels the pending authorization. */
  rcl_daemon_shutdown(daemon);
  rcl_daemon_drain_authorizations(daemon);
  iterate_until(&polkit_fixture, polkit_cancel_condition, 5000);
  g_assert_true(rcl_daemon_is_idle(daemon, 0));
  g_assert_false(rcl_daemon_is_idle(daemon, 30 * G_TIME_SPAN_SECOND));

  g_assert_cmpstr(polkit_fixture.cancel_cancellation_id, ==,
                  polkit_fixture.check_cancellation_id);
  g_assert_nonnull(polkit_fixture.client_error);
  g_assert_false(g_file_test(RCL_LANG_SH_FILE, G_FILE_TEST_EXISTS));
  g_assert_false(g_file_test(RCL_LANG_CSH_FILE, G_FILE_TEST_EXISTS));

  polkit_fixture_free(&polkit_fixture);
  g_object_unref(daemon);
  g_dbus_connection_unregister_object(polkit_bus, registration_id);
  g_dbus_node_info_unref(node);
  g_dbus_connection_close_sync(polkit_bus, NULL, NULL);
  g_dbus_connection_close_sync(daemon_bus, NULL, NULL);
  g_object_unref(polkit_bus);
  g_object_unref(daemon_bus);
}

static void
call_locale_method(Fixture *fixture, GDBusConnection *daemon_bus,
                   PolkitFixture *polkit, const gchar *method,
                   const gchar *const *assignments)
{
  polkit->client_done = FALSE;
  polkit->check_seen = FALSE;
  g_clear_error(&polkit->client_error);
  g_dbus_connection_call(fixture->client,
      g_dbus_connection_get_unique_name(daemon_bus),
      "/org/freedesktop/locale1", "org.freedesktop.locale1", method,
      g_variant_new("(@asb)", g_variant_new_strv(assignments, -1), TRUE),
      NULL, G_DBUS_CALL_FLAGS_NONE, 5000, NULL,
      polkit_client_call_done, polkit);
  iterate_until(polkit, polkit_condition, 5000);
  g_assert_true(polkit->check_seen);
}

static void
assert_locale_files(const gchar *sh_expected, const gchar *csh_expected)
{
  g_autoptr(GError) error = NULL;
  g_autofree gchar *sh = NULL;
  g_autofree gchar *csh = NULL;

  g_assert_true(g_file_get_contents(RCL_LANG_SH_FILE, &sh, NULL, &error));
  g_assert_no_error(error);
  g_assert_true(g_file_get_contents(RCL_LANG_CSH_FILE, &csh, NULL, &error));
  g_assert_no_error(error);
  g_assert_cmpstr(sh, ==, sh_expected);
  g_assert_cmpstr(csh, ==, csh_expected);
}


/* Source only our isolated test fixtures, never host configuration. */
static void
assert_shell_locale(const gchar *shell, gboolean csh,
                    const gchar *const *assignments)
{
  g_autofree gchar *script_env = g_strdup_printf("RCL_TEST_SCRIPT=%s",
    csh ? RCL_LANG_CSH_FILE : RCL_LANG_SH_FILE);
  gchar *env[] = { "PATH=/usr/bin:/bin", "LANG=C", script_env, NULL };
  gchar *argv[] = { (gchar *)shell, csh ? "-f" : "--noprofile",
    csh ? "-c" : "--norc", csh
      ? "source \"$RCL_TEST_SCRIPT\"; exec /usr/bin/env"
      : "-c", csh ? NULL : ". \"$RCL_TEST_SCRIPT\"; exec /usr/bin/env", NULL };
  g_autofree gchar *output = NULL;
  g_autofree gchar *stderr_text = NULL;
  g_autoptr(GError) error = NULL;
  gint status;
  g_assert_true(g_spawn_sync(NULL, argv, env, 0, NULL, NULL,
                              &output, &stderr_text, &status, &error));
  g_assert_no_error(error);
  g_assert_true(g_spawn_check_exit_status(status, &error));
  g_assert_no_error(error);
  g_auto(GStrv) lines = g_strsplit(output, "\n", -1);
  for (guint i = 0; assignments[i]; i++)
    g_assert_true(g_strv_contains((const gchar *const *)lines, assignments[i]));
  for (guint i = 0; lines[i]; i++)
    g_assert_false(g_str_has_prefix(lines[i], "LC_ALL="));
}

static void
assert_locale_property(Fixture *fixture, GDBusConnection *daemon_bus,
                       PolkitFixture *polkit, const gchar *const *expected)
{
  polkit->client_done = FALSE;
  g_clear_error(&polkit->client_error);
  g_dbus_connection_call(fixture->client, g_dbus_connection_get_unique_name(daemon_bus),
    "/org/freedesktop/locale1", "org.freedesktop.DBus.Properties", "Get",
    g_variant_new("(ss)", "org.freedesktop.locale1", "Locale"),
    G_VARIANT_TYPE("(v)"), G_DBUS_CALL_FLAGS_NONE, 3000, NULL,
    polkit_client_call_done, polkit);
  iterate_until(polkit, polkit_condition, 5000);
  g_assert_no_error(polkit->client_error);
  g_assert_nonnull(polkit->client_reply);
  g_autoptr(GVariant) value = NULL;
  g_variant_get(polkit->client_reply, "(v)", &value);
  g_assert_true(g_variant_is_of_type(value, G_VARIANT_TYPE_STRING_ARRAY));
  g_auto(GStrv) actual = g_variant_dup_strv(value, NULL);
  guint i = 0;
  for (; expected[i]; i++)
    g_assert_cmpstr(actual[i], ==, expected[i]);
  g_assert_null(actual[i]);
}

static void
test_partial_locale_update(Fixture *fixture, gconstpointer user_data)
{
  const gchar *initial_sh =
    "# Keep this comment\nexport LANG=en_US.UTF-8\n"
    "export LC_COLLATE=C\nexport LC_TIME=en_GB.UTF-8\n"
    "export LANGUAGE=\"en_US:en\"\n";
  const gchar *initial_csh =
    "#!/bin/csh\nsetenv LANG en_US.UTF-8\nsetenv LC_COLLATE C\n"
    "setenv LC_TIME en_GB.UTF-8\nsetenv LANGUAGE en_US:en\n";
  const gchar *changed_sh =
    "# Keep this comment\nexport LANG=\"C\"\n"
    "export LC_COLLATE=C\nexport LC_TIME=en_GB.UTF-8\n"
    "export LANGUAGE=\"en_US:en\"\n";
  const gchar *changed_csh =
    "#!/bin/csh\nsetenv LANG C\nsetenv LC_COLLATE C\n"
    "setenv LC_TIME en_GB.UTF-8\nsetenv LANGUAGE en_US:en\n";
  const gchar *unset_sh =
    "# Keep this comment\nexport LANG=\"C\"\n"
    "export LC_TIME=en_GB.UTF-8\nexport LANGUAGE=\"en_US:en\"\n";
  const gchar *unset_csh =
    "#!/bin/csh\nsetenv LANG C\nsetenv LC_TIME en_GB.UTF-8\n"
    "setenv LANGUAGE en_US:en\n";
  const gchar *lang[] = { "LANG=C", NULL };
  const gchar *unset[] = { "LC_COLLATE=", NULL };
  const gchar *invalid[] = { "LC_TIME=C", "UNKNOWN=C", NULL };
  const gchar *duplicate[] = { "LC_TIME=C", "LC_TIME=POSIX", NULL };
  const gchar *empty[] = { NULL };
  const gchar *replace[] = { "LANG=POSIX", NULL };
  const gchar *redundant[] = { "LC_TIME=POSIX", NULL };
  const gchar *bare[] = { "en_AU", NULL };
  const gchar *restore[] = { "LANG=POSIX", "LC_TIME=C", NULL };
  const gchar *explicit_language[] = { "LANG=en_AU", "LANGUAGE=C", NULL };
  const gchar *bad_standard[] = { "LANGUAGE=en_US:en", NULL };
  const gchar *missing_locale[] = { "LANG=zz_ZZ.localed_nonexistent_987654321", NULL };
  const gchar *mixed_invalid[] = { "LANG=POSIX", "LC_TIME=zz_ZZ.localed_nonexistent_987654321", NULL };
  const gchar *invalid_language[] = { "LANGUAGE=es::en", NULL };
  g_autoptr(GError) error = NULL;
  GDBusConnection *daemon_bus = connect_test_bus(fixture->address);
  GDBusConnection *polkit_bus = connect_test_bus(fixture->address);
  GDBusNodeInfo *node = g_dbus_node_info_new_for_xml(test_polkit_xml, &error);
  PolkitFixture polkit = { .authorized = TRUE };
  RclDaemon *daemon = rcl_daemon_new();
  guint registration_id, name_result;
  GVariant *reply;
  g_autofree gchar *after = NULL;

  g_assert_cmpstr(RCL_LANG_SH_FILE, !=, "/etc/profile.d/lang.sh");
  g_assert_cmpstr(RCL_LANG_CSH_FILE, !=, "/etc/profile.d/lang.csh");
  g_assert_cmpstr(RCL_LANG_SH_FILE, !=, RCL_LANG_CSH_FILE);
  g_assert_no_error(error);
  g_assert_true(g_file_set_contents(RCL_LANG_SH_FILE, initial_sh, -1, &error));
  g_assert_no_error(error);
  g_assert_true(g_file_set_contents(RCL_LANG_CSH_FILE, initial_csh, -1, &error));
  g_assert_no_error(error);
  g_assert_true(rcl_daemon_startup(daemon, daemon_bus));

  reply = g_dbus_connection_call_sync(polkit_bus, "org.freedesktop.DBus",
      "/org/freedesktop/DBus", "org.freedesktop.DBus", "RequestName",
      g_variant_new("(su)", TEST_POLKIT_NAME, 0u), G_VARIANT_TYPE("(u)"),
      G_DBUS_CALL_FLAGS_NONE, 3000, NULL, &error);
  g_assert_no_error(error);
  g_variant_get(reply, "(u)", &name_result);
  g_variant_unref(reply);
  g_assert_true(name_result == 1u || name_result == 4u);
  registration_id = g_dbus_connection_register_object(polkit_bus,
      TEST_POLKIT_PATH, g_dbus_node_info_lookup_interface(node,
      "org.freedesktop.PolicyKit1.Authority"), &test_polkit_vtable,
      &polkit, NULL, &error);
  g_assert_no_error(error);
  g_assert_cmpuint(registration_id, >, 0);

  call_locale_method(fixture, daemon_bus, &polkit, "UpdateLocale", lang);
  g_assert_no_error(polkit.client_error);
  assert_locale_files(changed_sh, changed_csh);

  polkit.authorized = FALSE;
  call_locale_method(fixture, daemon_bus, &polkit, "UpdateLocale", unset);
  g_assert_error(polkit.client_error, G_DBUS_ERROR, G_DBUS_ERROR_AUTH_FAILED);
  assert_locale_files(changed_sh, changed_csh);
  polkit.authorized = TRUE;

  call_locale_method(fixture, daemon_bus, &polkit, "UpdateLocale", invalid);
  g_assert_error(polkit.client_error, G_DBUS_ERROR, G_DBUS_ERROR_INVALID_ARGS);
  assert_locale_files(changed_sh, changed_csh);
  call_locale_method(fixture, daemon_bus, &polkit, "UpdateLocale", duplicate);
  g_assert_error(polkit.client_error, G_DBUS_ERROR, G_DBUS_ERROR_INVALID_ARGS);
  assert_locale_files(changed_sh, changed_csh);
  call_locale_method(fixture, daemon_bus, &polkit, "UpdateLocale", empty);
  g_assert_error(polkit.client_error, G_DBUS_ERROR, G_DBUS_ERROR_INVALID_ARGS);
  assert_locale_files(changed_sh, changed_csh);

  /* Reject unavailable locales through either method, including a mixed
   * request with a valid first assignment. Neither file may change. */
  call_locale_method(fixture, daemon_bus, &polkit, "SetLocale", missing_locale);
  g_assert_error(polkit.client_error, G_DBUS_ERROR, G_DBUS_ERROR_INVALID_ARGS);
  assert_locale_files(changed_sh, changed_csh);
  call_locale_method(fixture, daemon_bus, &polkit, "UpdateLocale", mixed_invalid);
  g_assert_error(polkit.client_error, G_DBUS_ERROR, G_DBUS_ERROR_INVALID_ARGS);
  assert_locale_files(changed_sh, changed_csh);
  call_locale_method(fixture, daemon_bus, &polkit, "SetLocale", mixed_invalid);
  g_assert_error(polkit.client_error, G_DBUS_ERROR, G_DBUS_ERROR_INVALID_ARGS);
  assert_locale_files(changed_sh, changed_csh);
  call_locale_method(fixture, daemon_bus, &polkit, "UpdateLocale", invalid_language);
  g_assert_error(polkit.client_error, G_DBUS_ERROR, G_DBUS_ERROR_INVALID_ARGS);
  assert_locale_files(changed_sh, changed_csh);

  rcl_locale_test_fail_rename_to(RCL_LANG_CSH_FILE);
  call_locale_method(fixture, daemon_bus, &polkit, "UpdateLocale", unset);
  rcl_locale_test_fail_rename_to(NULL);
  g_assert_nonnull(polkit.client_error);
  assert_locale_files(changed_sh, changed_csh);

  call_locale_method(fixture, daemon_bus, &polkit, "UpdateLocale", unset);
  g_assert_no_error(polkit.client_error);
  assert_locale_files(unset_sh, unset_csh);

  /* A missing companion is seeded from the existing locale, not from defaults. */
  g_assert_cmpint(unlink(RCL_LANG_CSH_FILE), ==, 0);
  call_locale_method(fixture, daemon_bus, &polkit, "UpdateLocale", lang);
  g_assert_no_error(polkit.client_error);
  g_assert_true(g_file_get_contents(RCL_LANG_CSH_FILE, &after, NULL, &error));
  g_assert_no_error(error);
  g_assert_nonnull(strstr(after, "setenv LC_TIME en_GB.UTF-8"));
  g_assert_null(strstr(after, "LC_COLLATE"));
  g_clear_pointer(&after, g_free);

  /* Standard SetLocale rejects empty and duplicate assignments. */
  call_locale_method(fixture, daemon_bus, &polkit, "SetLocale", unset);
  g_assert_error(polkit.client_error, G_DBUS_ERROR, G_DBUS_ERROR_INVALID_ARGS);
  call_locale_method(fixture, daemon_bus, &polkit, "SetLocale", duplicate);
  g_assert_error(polkit.client_error, G_DBUS_ERROR, G_DBUS_ERROR_INVALID_ARGS);
  call_locale_method(fixture, daemon_bus, &polkit, "SetLocale", bad_standard);
  g_assert_error(polkit.client_error, G_DBUS_ERROR, G_DBUS_ERROR_INVALID_ARGS);

  /* Match systemd v262 merge semantics and keep the companion consistent. */
  call_locale_method(fixture, daemon_bus, &polkit, "SetLocale", replace);
  g_assert_no_error(polkit.client_error);
  g_assert_true(g_file_get_contents(RCL_LANG_SH_FILE, &after, NULL, &error));
  g_assert_no_error(error);
  g_assert_nonnull(strstr(after, "LC_TIME=en_GB.UTF-8"));
  g_assert_nonnull(strstr(after, "export LANG=\"POSIX\""));
  g_assert_nonnull(strstr(after, "LANGUAGE=\"en_US:en\""));
  g_assert_null(strstr(after, "LC_COLLATE"));
  g_clear_pointer(&after, g_free);

  /* A value identical to LANG is simplified away from both scripts. */
  call_locale_method(fixture, daemon_bus, &polkit, "SetLocale", redundant);
  g_assert_no_error(polkit.client_error);
  g_assert_true(g_file_get_contents(RCL_LANG_SH_FILE, &after, NULL, &error));
  g_assert_no_error(error);
  g_assert_null(strstr(after, "LC_TIME"));
  g_clear_pointer(&after, g_free);
  g_assert_true(g_file_get_contents(RCL_LANG_CSH_FILE, &after, NULL, &error));
  g_assert_no_error(error);
  g_assert_null(strstr(after, "LC_TIME"));
  g_clear_pointer(&after, g_free);

  /* Test fallback against a real locale when available; CI provisions en_AU.
   * A minimal Slackware installation is still able to run the core suite. */
  if (rcl_locale_name_is_installed("en_AU", NULL))
  {
    call_locale_method(fixture, daemon_bus, &polkit, "SetLocale", bare);
    g_assert_no_error(polkit.client_error);
    g_assert_true(g_file_get_contents(RCL_LANG_SH_FILE, &after, NULL, &error));
    g_assert_no_error(error);
    g_assert_nonnull(strstr(after, "LANGUAGE=\"en_AU:en_GB\""));
    g_clear_pointer(&after, g_free);
    call_locale_method(fixture, daemon_bus, &polkit, "SetLocale", explicit_language);
    g_assert_no_error(polkit.client_error);
    g_assert_true(g_file_get_contents(RCL_LANG_SH_FILE, &after, NULL, &error));
    g_assert_no_error(error);
    g_assert_nonnull(strstr(after, "LANGUAGE=\"C\""));
    g_clear_pointer(&after, g_free);
  }
  else
  {
    g_assert_null(g_getenv("RCL_TEST_REQUIRE_FALLBACK_LOCALE"));
    g_test_message("en_AU not installed; optional language-fallback checks omitted");
  }

  const gchar *bare_posix[] = { "POSIX", NULL };
  call_locale_method(fixture, daemon_bus, &polkit, "SetLocale", bare_posix);
  g_assert_no_error(polkit.client_error);
  const gchar *language_chain[] = { "LANGUAGE=es:en_US:en", NULL };
  call_locale_method(fixture, daemon_bus, &polkit, "UpdateLocale", language_chain);
  g_assert_no_error(polkit.client_error);
  g_assert_true(g_file_get_contents(RCL_LANG_SH_FILE, &after, NULL, &error));
  g_assert_no_error(error);
  g_assert_nonnull(strstr(after, "LANGUAGE=\"es:en_US:en\""));
  g_clear_pointer(&after, g_free);

  call_locale_method(fixture, daemon_bus, &polkit, "SetLocale", restore);
  g_assert_no_error(polkit.client_error);

  /* An empty array preserves the current settings (after simplification). */
  call_locale_method(fixture, daemon_bus, &polkit, "SetLocale", empty);
  g_assert_no_error(polkit.client_error);
  g_assert_true(g_file_get_contents(RCL_LANG_SH_FILE, &after, NULL, &error));
  g_assert_no_error(error);
  g_assert_nonnull(strstr(after, "LC_TIME=\"C\""));
  g_clear_pointer(&after, g_free);

  /* Repeating an authorized identical update must not replace either file. */
  {
    GStatBuf sh_before, csh_before, sh_after, csh_after;
    g_assert_cmpint(g_stat(RCL_LANG_SH_FILE, &sh_before), ==, 0);
    g_assert_cmpint(g_stat(RCL_LANG_CSH_FILE, &csh_before), ==, 0);
    call_locale_method(fixture, daemon_bus, &polkit, "SetLocale", replace);
    g_assert_no_error(polkit.client_error);
    g_assert_cmpint(g_stat(RCL_LANG_SH_FILE, &sh_after), ==, 0);
    g_assert_cmpint(g_stat(RCL_LANG_CSH_FILE, &csh_after), ==, 0);
    g_assert_true(sh_before.st_ino == sh_after.st_ino);
    g_assert_true(csh_before.st_ino == csh_after.st_ino);
    g_assert_cmpint(g_unlink(RCL_LANG_CSH_FILE), ==, 0);
    call_locale_method(fixture, daemon_bus, &polkit, "SetLocale", replace);
    g_assert_no_error(polkit.client_error);
    g_assert_cmpint(g_stat(RCL_LANG_SH_FILE, &sh_after), ==, 0);
    g_assert_true(sh_before.st_ino == sh_after.st_ino);
    g_assert_cmpint(g_stat(RCL_LANG_CSH_FILE, &csh_after), ==, 0);
  }

  /* All twelve categories and LANGUAGE must survive authorized updates,
   * actual shell sourcing, and recovery from a missing Bourne script. */
  const gchar *all[] = {
    "LANG=POSIX", "LANGUAGE=es:en", "LC_CTYPE=C", "LC_NUMERIC=C",
    "LC_TIME=C", "LC_COLLATE=C", "LC_MONETARY=C", "LC_MESSAGES=C",
    "LC_PAPER=C", "LC_NAME=C", "LC_ADDRESS=C", "LC_TELEPHONE=C",
    "LC_MEASUREMENT=C", "LC_IDENTIFICATION=C", NULL
  };
  call_locale_method(fixture, daemon_bus, &polkit, "UpdateLocale", all);
  g_assert_no_error(polkit.client_error);
  assert_locale_property(fixture, daemon_bus, &polkit, all);

  g_autofree gchar *bash = g_find_program_in_path("bash");
  g_assert_nonnull(bash);
  assert_shell_locale(bash, FALSE, all);
  g_autofree gchar *csh = g_find_program_in_path("tcsh");
  if (!csh)
    csh = g_find_program_in_path("csh");
  if (csh)
    assert_shell_locale(csh, TRUE, all);
  else
  {
    g_assert_null(g_getenv("RCL_TEST_REQUIRE_CSH"));
    g_test_message("No C shell installed; C-shell sourcing check omitted");
  }

  g_assert_cmpint(g_unlink(RCL_LANG_SH_FILE), ==, 0);
  rcl_daemon_sync_dbus_properties(RCL_LOCALE_DAEMON(daemon));
  assert_locale_property(fixture, daemon_bus, &polkit, all);
  call_locale_method(fixture, daemon_bus, &polkit, "UpdateLocale", all);
  g_assert_no_error(polkit.client_error);
  assert_shell_locale(bash, FALSE, all);

  /* A single-quoted literal and trailing comment must be understood
   * identically by property reads and the write-side snapshot parser. */
  g_assert_true(g_file_set_contents(RCL_LANG_SH_FILE,
    "export LANG='POSIX' # admin comment\nexport LC_TIME=C\n", -1, &error));
  g_assert_no_error(error);
  rcl_daemon_sync_dbus_properties(RCL_LOCALE_DAEMON(daemon));
  const gchar *literal[] = { "LANG=POSIX", "LC_TIME=C", NULL };
  assert_locale_property(fixture, daemon_bus, &polkit, literal);

  /* A present empty authoritative script is not a missing script. */
  g_assert_true(g_file_set_contents(RCL_LANG_SH_FILE, "", 0, &error));
  g_assert_no_error(error);
  rcl_daemon_sync_dbus_properties(RCL_LOCALE_DAEMON(daemon));
  assert_locale_property(fixture, daemon_bus, &polkit, empty);

  polkit_fixture_free(&polkit);
  rcl_daemon_shutdown(daemon);
  g_object_unref(daemon);
  g_dbus_connection_unregister_object(polkit_bus, registration_id);
  g_dbus_node_info_unref(node);
  g_dbus_connection_close_sync(polkit_bus, NULL, NULL);
  g_dbus_connection_close_sync(daemon_bus, NULL, NULL);
  g_object_unref(polkit_bus);
  g_object_unref(daemon_bus);
  g_assert_cmpint(unlink(RCL_LANG_SH_FILE), ==, 0);
  g_assert_cmpint(unlink(RCL_LANG_CSH_FILE), ==, 0);
}

int
main(int argc, char **argv)
{
  g_test_init(&argc, &argv, NULL);

  g_test_add("/dbus/partial-locale-update", Fixture, NULL,
             fixture_setup, test_partial_locale_update, fixture_teardown);

  g_test_add("/dbus/repeated-start-stop-cleanup", Fixture, NULL,
             fixture_setup, test_repeated_start_stop_cleanup, fixture_teardown);
  g_test_add("/dbus/invalid-x11-before-polkit", Fixture, NULL,
             fixture_setup, test_invalid_x11_keyboard_rejected_before_polkit,
             fixture_teardown);
  g_test_add("/dbus/authorized-x11-update", Fixture, NULL,
             fixture_setup, test_authorized_x11_keyboard_update,
             fixture_teardown);
  g_test_add("/polkit/denial", Fixture, NULL,
             fixture_setup, test_polkit_denial, fixture_teardown);
  g_test_add("/polkit/cancellation", Fixture, NULL,
             fixture_setup, test_polkit_cancellation, fixture_teardown);
  g_test_add("/polkit/cancellation-late-success", Fixture, GINT_TO_POINTER(TRUE),
             fixture_setup, test_polkit_cancellation, fixture_teardown);

  return g_test_run();
}
