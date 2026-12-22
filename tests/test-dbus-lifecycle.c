/*
 * Copyright (C) 2026 Nathaniel Russell
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * Exercise AccountsService name monitoring and repeated lifecycle cleanup
 * against an isolated in-process D-Bus daemon. No host system bus is touched.
 */
#include "config.h"

#include <gio/gio.h>
#include <glib.h>
#include <glib/gstdio.h>
#include <sys/stat.h>
#include <string.h>
#include <unistd.h>

#include "rcl-accounts-service.h"
#include "rcl-locale.h"

#define TEST_ACCOUNTS_NAME "org.freedesktop.Accounts"

typedef struct
{
  GTestDBus *bus;
  gchar *address;
  gchar *previous_system_bus_address;
  GDBusConnection *client;
} Fixture;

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
request_accounts_name(Fixture *fixture, gboolean acquire)
{
  GError *error = NULL;
  GVariant *reply;
  guint result;

  reply = g_dbus_connection_call_sync(
    fixture->client,
    "org.freedesktop.DBus",
    "/org/freedesktop/DBus",
    "org.freedesktop.DBus",
    acquire ? "RequestName" : "ReleaseName",
    acquire
      ? g_variant_new("(su)", TEST_ACCOUNTS_NAME, 0u)
      : g_variant_new("(s)", TEST_ACCOUNTS_NAME),
    G_VARIANT_TYPE(acquire ? "(u)" : "(u)"),
    G_DBUS_CALL_FLAGS_NONE, 3000, NULL, &error);

  g_assert_no_error(error);
  g_assert_nonnull(reply);
  g_variant_get(reply, "(u)", &result);
  g_variant_unref(reply);

  if (acquire)
    g_assert_true(result == 1u || result == 4u); /* PRIMARY_OWNER / ALREADY_OWNER */
  else
    g_assert_cmpuint(result, ==, 1u); /* RELEASED */
}

static void
test_accounts_name_lifecycle(Fixture *fixture, gconstpointer user_data)
{
  RclLocaleDaemon *daemon;
  RclAccountsService *service;

  daemon = g_object_new(RCL_TYPE_LOCALE_DAEMON, NULL);
  g_assert_nonnull(daemon);
  service = rcl_accounts_service_new();
  g_assert_nonnull(service);

  /* Appearance triggers a PropertiesChanged subscription; disappearance
   * removes it. Repeat to catch stale watch/subscription identifiers. */
  g_assert_true(rcl_accounts_service_start(service, NULL));
  iterate_for(50);
  request_accounts_name(fixture, TRUE);
  iterate_for(100);
  request_accounts_name(fixture, FALSE);
  iterate_for(100);

  rcl_accounts_service_stop(service);
  rcl_accounts_service_stop(service); /* stop is intentionally idempotent */

  g_object_unref(service);
  g_object_unref(daemon);
}

/* Deliver a real property signal from the isolated AccountsService owner
 * and wait for the production callback, rather than only sleeping. */
static void
emit_accounts_language(Fixture *fixture, RclAccountsService *service,
                       const gchar *path, const gchar *language)
{
  g_autoptr(GError) error = NULL;
  GVariantBuilder changed;
  guint before = rcl_accounts_service_test_observed_languages(service);
  gint64 deadline = g_get_monotonic_time() + 5 * G_TIME_SPAN_SECOND;

  g_variant_builder_init(&changed, G_VARIANT_TYPE("a{sv}"));
  g_variant_builder_add(&changed, "{sv}", "Language",
                        g_variant_new_string(language));
  g_assert_true(g_dbus_connection_emit_signal(fixture->client, NULL, path,
      "org.freedesktop.DBus.Properties", "PropertiesChanged",
      g_variant_new("(sa{sv}@as)", "org.freedesktop.Accounts.User",
                    &changed, g_variant_new_strv(NULL, 0)), &error));
  g_assert_no_error(error);
  g_assert_true(g_dbus_connection_flush_sync(fixture->client, NULL, &error));
  g_assert_no_error(error);

  while (rcl_accounts_service_test_observed_languages(service) == before &&
         g_get_monotonic_time() < deadline)
    iterate_for(10);

  g_assert_cmpuint(rcl_accounts_service_test_observed_languages(service),
                   ==, before + 1);
}

static void
test_accounts_language_observation(Fixture *fixture, gconstpointer user_data)
{
  const gchar *paths[] = { RCL_LANG_SH_FILE, RCL_LANG_CSH_FILE };
  const gchar *contents[] = {
    "# Existing locale\nexport LANG=\"en_US.UTF-8\"\nexport LC_COLLATE=C\n",
    "# Existing locale\nsetenv LANG en_US.UTF-8\nsetenv LC_COLLATE C\n"
  };
  GStatBuf before[G_N_ELEMENTS(paths)];
  g_autoptr(RclAccountsService) service = rcl_accounts_service_new();
  g_autoptr(GError) error = NULL;
  guint i;

  g_assert_cmpstr(paths[0], !=, "/etc/profile.d/lang.sh");
  g_assert_cmpstr(paths[1], !=, "/etc/profile.d/lang.csh");
  g_assert_cmpstr(paths[0], !=, paths[1]);

  for (i = 0; i < G_N_ELEMENTS(paths); i++)
  {
    g_assert_true(g_file_set_contents(paths[i], contents[i], -1, &error));
    g_assert_no_error(error);
    g_assert_cmpint(g_stat(paths[i], &before[i]), ==, 0);
  }

  request_accounts_name(fixture, TRUE);
  g_assert_true(rcl_accounts_service_start(service, &error));
  g_assert_no_error(error);
  {
    gint64 deadline = g_get_monotonic_time() + 5 * G_TIME_SPAN_SECOND;
    while (!rcl_accounts_service_test_is_subscribed(service) &&
           g_get_monotonic_time() < deadline)
      iterate_for(10);
    g_assert_true(rcl_accounts_service_test_is_subscribed(service));
  }

  /* Account UID and privileged-group membership cannot authorize writes. */
  emit_accounts_language(fixture, service,
                         "/org/freedesktop/Accounts/User0", "es_ES.UTF-8");
  emit_accounts_language(fixture, service,
                         "/org/freedesktop/Accounts/User1000", "de_DE.UTF-8");

  for (i = 0; i < G_N_ELEMENTS(paths); i++)
  {
    GStatBuf after;
    g_autofree gchar *actual = NULL;
    g_assert_cmpint(g_stat(paths[i], &after), ==, 0);
    g_assert_cmpuint(after.st_ino, ==, before[i].st_ino);
    g_assert_cmpint(after.st_mtim.tv_sec, ==, before[i].st_mtim.tv_sec);
    g_assert_cmpint(after.st_mtim.tv_nsec, ==, before[i].st_mtim.tv_nsec);
    g_assert_true(g_file_get_contents(paths[i], &actual, NULL, &error));
    g_assert_no_error(error);
    g_assert_cmpstr(actual, ==, contents[i]);
    g_assert_cmpint(g_unlink(paths[i]), ==, 0);
  }

  emit_accounts_language(fixture, service,
                         "/org/freedesktop/Accounts/User1000", "fr_FR.UTF-8");
  for (i = 0; i < G_N_ELEMENTS(paths); i++)
    g_assert_false(g_file_test(paths[i], G_FILE_TEST_EXISTS));

  rcl_accounts_service_stop(service);
  request_accounts_name(fixture, FALSE);
}

static void
test_repeated_start_stop_cleanup(Fixture *fixture, gconstpointer user_data)
{
  for (guint i = 0; i < 20; i++) {
    RclLocaleDaemon *daemon =
      g_object_new(RCL_TYPE_LOCALE_DAEMON, NULL);
    RclAccountsService *service =
      rcl_accounts_service_new();

    g_assert_nonnull(daemon);
    g_assert_nonnull(service);

    /* Exercise real object registration and repeated shutdown cleanup. */
    g_assert_true(rcl_daemon_startup(RCL_DAEMON(daemon),
                                     fixture->client));
    g_assert_true(rcl_accounts_service_start(service, NULL));
    iterate_for(5);

    rcl_accounts_service_stop(service);
    rcl_daemon_shutdown(RCL_DAEMON(daemon));
    rcl_daemon_shutdown(RCL_DAEMON(daemon));
    g_object_unref(service);
    g_object_unref(daemon);

    /* Drain queued name-watch/closed callbacks after each disposal. */
    iterate_for(5);
  }
}

static void
test_system_bus_restart(Fixture *fixture, gconstpointer user_data)
{
  RclLocaleDaemon *daemon =
    g_object_new(RCL_TYPE_LOCALE_DAEMON, NULL);
  RclAccountsService *service = rcl_accounts_service_new();

  g_assert_nonnull(daemon);
  g_assert_nonnull(service);
  g_assert_true(rcl_accounts_service_start(service, NULL));
  iterate_for(100);

  /* Stop the private test bus. The monitor must discard its closed
   * connection and retry against a newly started bus daemon. */
  g_test_dbus_down(fixture->bus);
  iterate_for(100);

  if (fixture->client) {
    g_clear_object(&fixture->client);
  }

  g_test_dbus_up(fixture->bus);
  g_free(fixture->address);
  fixture->address = g_strdup(g_test_dbus_get_bus_address(fixture->bus));
  g_assert_nonnull(fixture->address);
  g_setenv("DBUS_SYSTEM_BUS_ADDRESS", fixture->address, TRUE);
  fixture->client = connect_test_bus(fixture->address);

  /* The production retry interval is 2.5 seconds. */
  iterate_for(2800);

  request_accounts_name(fixture, TRUE);
  iterate_for(100);
  request_accounts_name(fixture, FALSE);
  iterate_for(100);

  rcl_accounts_service_stop(service);
  g_object_unref(service);
  g_object_unref(daemon);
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
  gchar *check_subject;
  gchar *check_action;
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
    g_autoptr(GVariant) subject = g_variant_get_child_value(parameters, 0);
    g_autoptr(GVariant) subject_details = NULL;
    g_autoptr(GVariant) action = g_variant_get_child_value(parameters, 1);
    const gchar *kind, *name = NULL;
    g_variant_get(subject, "(&s@a{sv})", &kind, &subject_details);
    g_assert_cmpstr(kind, ==, "system-bus-name");
    g_assert_true(g_variant_lookup(subject_details, "name", "&s", &name));
    g_free(fixture->check_subject);
    fixture->check_subject = g_strdup(name);
    g_free(fixture->check_action);
    fixture->check_action = g_variant_dup_string(action, NULL);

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
  g_free(fixture->check_subject);
  g_free(fixture->check_action);
  g_clear_error(&fixture->client_error);
  g_clear_pointer(&fixture->client_reply, g_variant_unref);
  g_clear_object(&fixture->pending_check);
}

static void
test_locale_property_csh_fallback(Fixture *fixture, gconstpointer user_data)
{
  static const gchar *const expected[] = {
    "LANG=en_US.UTF-8",
    "LANGUAGE=en_US:en",
    "LC_CTYPE=C.UTF-8",
    "LC_NUMERIC=C",
    "LC_TIME=en_GB.UTF-8",
    "LC_COLLATE=C",
    "LC_MONETARY=en_GB.UTF-8",
    "LC_MESSAGES=en_US.UTF-8",
    "LC_PAPER=letter",
    "LC_NAME=en_US.UTF-8",
    "LC_ADDRESS=en_US.UTF-8",
    "LC_TELEPHONE=en_US.UTF-8",
    "LC_MEASUREMENT=metric",
    "LC_IDENTIFICATION=en_US.UTF-8",
    NULL
  };
  const gchar *csh_contents =
    "setenv LANG en_US.UTF-8\n"
    "setenv LANGUAGE en_US:en\n"
    "setenv LC_CTYPE C.UTF-8\n"
    "setenv LC_NUMERIC C\n"
    "setenv LC_TIME en_GB.UTF-8\n"
    "setenv LC_COLLATE C\n"
    "setenv LC_MONETARY en_GB.UTF-8\n"
    "setenv LC_MESSAGES en_US.UTF-8\n"
    "setenv LC_PAPER letter\n"
    "setenv LC_NAME en_US.UTF-8\n"
    "setenv LC_ADDRESS en_US.UTF-8\n"
    "setenv LC_TELEPHONE en_US.UTF-8\n"
    "setenv LC_MEASUREMENT metric\n"
    "setenv LC_IDENTIFICATION en_US.UTF-8\n";
  GDBusConnection *daemon_bus;
  RclDaemon *daemon;
  PolkitFixture call = { 0 };
  GVariant *boxed = NULL;
  guint i;

  g_assert_cmpstr(RCL_LANG_SH_FILE, !=, "/etc/profile.d/lang.sh");
  g_assert_cmpstr(RCL_LANG_CSH_FILE, !=, "/etc/profile.d/lang.csh");
  g_assert_cmpstr(RCL_LANG_SH_FILE, !=, RCL_LANG_CSH_FILE);

  /* An absent lang.sh selects lang.csh, including every supported variable. */
  g_unlink(RCL_LANG_SH_FILE);
  g_assert_true(g_file_set_contents(RCL_LANG_CSH_FILE, csh_contents, -1, NULL));

  daemon_bus = connect_test_bus(fixture->address);
  daemon = rcl_daemon_new();
  g_assert_true(rcl_daemon_startup(daemon, daemon_bus));

  g_dbus_connection_call(
    fixture->client, g_dbus_connection_get_unique_name(daemon_bus),
    "/org/freedesktop/locale1", "org.freedesktop.DBus.Properties", "Get",
    g_variant_new("(ss)", "org.freedesktop.locale1", "Locale"),
    G_VARIANT_TYPE("(v)"), G_DBUS_CALL_FLAGS_NONE, 3000, NULL,
    polkit_client_call_done, &call);
  iterate_until(&call, polkit_condition, 5000);
  g_assert_no_error(call.client_error);
  g_assert_nonnull(call.client_reply);
  g_variant_get(call.client_reply, "(v)", &boxed);
  g_assert_true(g_variant_is_of_type(boxed, G_VARIANT_TYPE("as")));
  g_assert_cmpuint(g_variant_n_children(boxed), ==, 14);
  for (i = 0; expected[i]; i++)
  {
    g_autoptr(GVariant) child = g_variant_get_child_value(boxed, i);
    g_assert_cmpstr(g_variant_get_string(child, NULL), ==, expected[i]);
  }
  g_clear_pointer(&boxed, g_variant_unref);

  /* lang.sh takes precedence whenever present, even if it is partial. */
  g_assert_true(g_file_set_contents(RCL_LANG_SH_FILE,
                                    "export LANG=fr_FR.UTF-8\\n", -1, NULL));
  rcl_daemon_sync_dbus_properties(RCL_LOCALE_DAEMON(daemon));
  call.client_done = FALSE;
  g_clear_error(&call.client_error);
  g_clear_pointer(&call.client_reply, g_variant_unref);
  g_dbus_connection_call(
    fixture->client, g_dbus_connection_get_unique_name(daemon_bus),
    "/org/freedesktop/locale1", "org.freedesktop.DBus.Properties", "Get",
    g_variant_new("(ss)", "org.freedesktop.locale1", "Locale"),
    G_VARIANT_TYPE("(v)"), G_DBUS_CALL_FLAGS_NONE, 3000, NULL,
    polkit_client_call_done, &call);
  iterate_until(&call, polkit_condition, 5000);
  g_assert_no_error(call.client_error);
  g_variant_get(call.client_reply, "(v)", &boxed);
  g_assert_cmpuint(g_variant_n_children(boxed), ==, 1);
  {
    g_autoptr(GVariant) child = g_variant_get_child_value(boxed, 0);
    g_assert_cmpstr(g_variant_get_string(child, NULL), ==, "LANG=fr_FR.UTF-8");
  }
  g_clear_pointer(&boxed, g_variant_unref);

  /* Removing lang.sh switches back to the C-shell fallback on refresh. */
  g_assert_cmpint(g_unlink(RCL_LANG_SH_FILE), ==, 0);
  rcl_daemon_sync_dbus_properties(RCL_LOCALE_DAEMON(daemon));
  call.client_done = FALSE;
  g_clear_error(&call.client_error);
  g_clear_pointer(&call.client_reply, g_variant_unref);
  g_dbus_connection_call(
    fixture->client, g_dbus_connection_get_unique_name(daemon_bus),
    "/org/freedesktop/locale1", "org.freedesktop.DBus.Properties", "Get",
    g_variant_new("(ss)", "org.freedesktop.locale1", "Locale"),
    G_VARIANT_TYPE("(v)"), G_DBUS_CALL_FLAGS_NONE, 3000, NULL,
    polkit_client_call_done, &call);
  iterate_until(&call, polkit_condition, 5000);
  g_assert_no_error(call.client_error);
  g_variant_get(call.client_reply, "(v)", &boxed);
  g_assert_cmpuint(g_variant_n_children(boxed), ==, 14);
  g_clear_pointer(&boxed, g_variant_unref);

  polkit_fixture_free(&call);
  rcl_daemon_shutdown(daemon);
  g_object_unref(daemon);
  g_dbus_connection_close_sync(daemon_bus, NULL, NULL);
  g_object_unref(daemon_bus);
  g_assert_cmpint(g_unlink(RCL_LANG_CSH_FILE), ==, 0);
}

static void
test_invalid_x11_keyboard_rejected_before_polkit(Fixture *fixture,
                                                  gconstpointer user_data)
{
  GDBusConnection *daemon_bus = connect_test_bus(fixture->address);
  PolkitFixture call = { 0 };
  RclDaemon *daemon = rcl_daemon_new();

  g_assert_true(rcl_daemon_startup(daemon, daemon_bus));

  /*
   * No PolicyKit authority is registered on this test bus.  The malformed
   * layout must be rejected locally with InvalidArgs, rather than attempting
   * an authorization call and failing with ServiceUnknown.
   */
  g_dbus_connection_call(
    fixture->client, g_dbus_connection_get_unique_name(daemon_bus),
    "/org/freedesktop/locale1", "org.freedesktop.locale1", "SetX11Keyboard",
    g_variant_new("(ssssbb)", "us;touch", "pc105", "", "", FALSE, TRUE),
    NULL, G_DBUS_CALL_FLAGS_NONE, 5000, NULL,
    polkit_client_call_done, &call );

  iterate_until(&call, polkit_condition, 5000);
  g_assert_nonnull(call.client_error);
  {
    gchar *remote_error = g_dbus_error_get_remote_error(call.client_error);
    g_assert_cmpstr(remote_error, ==, "org.freedesktop.DBus.Error.InvalidArgs");
    g_free(remote_error);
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

static void assert_locale_file_unchanged(const gchar *path, const GStatBuf *before);

static void
test_authorized_x11_keyboard_update(Fixture *fixture, gconstpointer user_data)
{
  GError *error = NULL;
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
  const gchar *locale_paths[] = { RCL_LANG_SH_FILE, RCL_LANG_CSH_FILE };
  const gchar *locale_contents[] = { "export LANG=C\n", "setenv LANG C\n" };
  GStatBuf locale_before[G_N_ELEMENTS(locale_paths)];
  guint i;

  /*
   * This test writes a real configuration file.  Require an explicitly
   * isolated Meson test path so a developer's /etc/X11 configuration can
   * never be overwritten by the test.
   */
  g_assert_cmpstr(expected_path, !=, "/etc/X11/xorg.conf.d/00-keyboard.conf");
  g_assert_cmpstr(RCL_RC_KEYMAP_FILE, !=, "/etc/rc.d/rc.keymap");
  g_assert_cmpstr(RCL_RC_KEYMAP_TOGGLE_FILE, !=,
                  "/etc/rc.d/rc.keymap.toggle");

  g_assert_no_error(error);
  g_assert_nonnull(node);

  /* Keyboard requests must not depend on or modify the configured locale. */
  g_assert_cmpstr(RCL_LANG_SH_FILE, !=, "/etc/profile.d/lang.sh");
  g_assert_cmpstr(RCL_LANG_CSH_FILE, !=, "/etc/profile.d/lang.csh");
  for (i = 0; i < G_N_ELEMENTS(locale_paths); i++)
  {
    g_assert_true(g_file_set_contents(locale_paths[i], locale_contents[i],
                                      -1, &error));
    g_assert_no_error(error);
    g_assert_cmpint(g_stat(locale_paths[i], &locale_before[i]), ==, 0);
  }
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

  /* The X11-to-console direction must also be idempotent. */
  {
    GStatBuf vc_stat, x11_stat;
    g_assert_cmpint(g_stat(RCL_RC_KEYMAP_FILE, &vc_stat), ==, 0);
    g_assert_cmpint(g_stat(expected_path, &x11_stat), ==, 0);
    rcl_locale_test_fail_rename_to(RCL_RC_KEYMAP_FILE);
    polkit_fixture.client_done = FALSE;
    polkit_fixture.check_seen = FALSE;
    g_clear_error(&polkit_fixture.client_error);
    g_dbus_connection_call(
      fixture->client, g_dbus_connection_get_unique_name(daemon_bus),
      "/org/freedesktop/locale1", "org.freedesktop.locale1", "SetX11Keyboard",
      g_variant_new("(ssssbb)", "ch", "pc105", "fr", "", TRUE, TRUE),
      NULL, G_DBUS_CALL_FLAGS_NONE, 5000, NULL,
      polkit_client_call_done, &polkit_fixture);
    iterate_until(&polkit_fixture, polkit_condition, 5000);
    rcl_locale_test_fail_rename_to(NULL);
    g_assert_true(polkit_fixture.check_seen);
    g_assert_no_error(polkit_fixture.client_error);
    assert_locale_file_unchanged(RCL_RC_KEYMAP_FILE, &vc_stat);
    assert_locale_file_unchanged(expected_path, &x11_stat);
  }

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
  g_assert_nonnull(strstr(contents, "loadkeys \"uk\""));
  g_free(contents);

  g_assert_true(g_file_get_contents(expected_path, &contents,
                                    &contents_len, &error));
  g_assert_no_error(error);
  g_assert_nonnull(strstr(contents, "Option \"XkbLayout\" \"gb\""));
  g_free(contents);

  /* A repeated authorized conversion must not rename either file. */
  {
    GStatBuf vc_stat, x11_stat;
    g_assert_cmpint(g_stat(RCL_RC_KEYMAP_FILE, &vc_stat), ==, 0);
    g_assert_cmpint(g_stat(expected_path, &x11_stat), ==, 0);
    rcl_locale_test_fail_rename_to(expected_path);
    polkit_fixture.client_done = FALSE;
    polkit_fixture.check_seen = FALSE;
    g_clear_error(&polkit_fixture.client_error);
    g_dbus_connection_call(
      fixture->client, g_dbus_connection_get_unique_name(daemon_bus),
      "/org/freedesktop/locale1", "org.freedesktop.locale1", "SetVConsoleKeyboard",
      g_variant_new("(ssbb)", "uk", "", TRUE, TRUE),
      NULL, G_DBUS_CALL_FLAGS_NONE, 5000, NULL,
      polkit_client_call_done, &polkit_fixture);
    iterate_until(&polkit_fixture, polkit_condition, 5000);
    rcl_locale_test_fail_rename_to(NULL);
    g_assert_true(polkit_fixture.check_seen);
    g_assert_no_error(polkit_fixture.client_error);
    assert_locale_file_unchanged(RCL_RC_KEYMAP_FILE, &vc_stat);
    assert_locale_file_unchanged(expected_path, &x11_stat);
  }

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

    g_free(before_keymap);
    g_free(before_toggle);
    g_free(before_x11);
  }

  /* Spanish XKB is valid with LANG=C; do not request console conversion. */
  polkit_fixture.client_done = FALSE;
  polkit_fixture.check_seen = FALSE;
  g_clear_error(&polkit_fixture.client_error);
  g_dbus_connection_call(
    fixture->client, g_dbus_connection_get_unique_name(daemon_bus),
    "/org/freedesktop/locale1", "org.freedesktop.locale1", "SetX11Keyboard",
    g_variant_new("(ssssbb)", "us,es", "pc105", "", "", FALSE, TRUE),
    NULL, G_DBUS_CALL_FLAGS_NONE, 5000, NULL,
    polkit_client_call_done, &polkit_fixture);
  iterate_until(&polkit_fixture, polkit_condition, 5000);
  g_assert_true(polkit_fixture.check_seen);
  g_assert_no_error(polkit_fixture.client_error);
  contents = get_locale_string_property(fixture, daemon_bus,
                                        &polkit_fixture, "X11Layout");
  g_assert_cmpstr(contents, ==, "us,es");
  g_free(contents);

  for (i = 0; i < G_N_ELEMENTS(locale_paths); i++)
  {
    g_assert_true(g_file_get_contents(locale_paths[i], &contents, NULL, &error));
    g_assert_no_error(error);
    g_assert_cmpstr(contents, ==, locale_contents[i]);
    g_free(contents);
    assert_locale_file_unchanged(locale_paths[i], &locale_before[i]);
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
  for (i = 0; i < G_N_ELEMENTS(locale_paths); i++)
    g_assert_cmpint(unlink(locale_paths[i]), ==, 0);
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
  const gchar *locale[] = { "LANG=de_DE.UTF-8", NULL };
  const gchar *paths[] = { RCL_LANG_SH_FILE, RCL_LANG_CSH_FILE,
      RCL_RC_KEYMAP_FILE, RCL_RC_KEYMAP_TOGGLE_FILE, RCL_X11_KEYBOARD_FILE };
  const gchar *contents[] = {
    "export LANG=en_US.UTF-8\nexport LC_COLLATE=C\n",
    "setenv LANG en_US.UTF-8\nsetenv LC_COLLATE C\n",
    "#!/bin/bash\n/usr/bin/loadkeys \"us\"\n",
    "uk\n",
    "Section \"InputClass\"\n    Identifier \"system-keyboard\"\n"
    "    MatchIsKeyboard \"on\"\n    Option \"XkbLayout\" \"us\"\nEndSection\n"
  };
  const gchar *methods[] = { "SetLocale", "UpdateLocale",
                            "SetVConsoleKeyboard", "SetX11Keyboard" };
  GStatBuf before[G_N_ELEMENTS(paths)];
  guint i, j;

  g_assert_cmpstr(paths[0], !=, "/etc/profile.d/lang.sh");
  g_assert_cmpstr(paths[1], !=, "/etc/profile.d/lang.csh");
  g_assert_cmpstr(paths[2], !=, "/etc/rc.d/rc.keymap");
  g_assert_cmpstr(paths[3], !=, "/etc/rc.d/rc.keymap.toggle");
  g_assert_cmpstr(paths[4], !=, "/etc/X11/xorg.conf.d/00-keyboard.conf");
  for (i = 0; i < G_N_ELEMENTS(paths); i++)
  {
    g_assert_true(g_file_set_contents(paths[i], contents[i], -1, &error));
    g_assert_no_error(error);
    g_assert_cmpint(g_stat(paths[i], &before[i]), ==, 0);
  }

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

  for (i = 0; i < G_N_ELEMENTS(methods); i++)
  {
    GVariant *parameters;
    const gchar *action = i < 2 ? "org.freedesktop.locale1.set-locale" :
                                  "org.freedesktop.locale1.set-keyboard";

    if (i < 2)
      parameters = g_variant_new("(@asb)", g_variant_new_strv(locale, -1), TRUE);
    else if (i == 2)
      parameters = g_variant_new("(ssbb)", "de", "us", TRUE, TRUE);
    else
      parameters = g_variant_new("(ssssbb)", "de", "pc105", "", "", TRUE, TRUE);

    polkit_fixture.client_done = FALSE;
    polkit_fixture.check_seen = FALSE;
    g_clear_error(&polkit_fixture.client_error);
    g_dbus_connection_call(
      fixture->client, g_dbus_connection_get_unique_name(daemon_bus),
      "/org/freedesktop/locale1", "org.freedesktop.locale1", methods[i],
      parameters, NULL, G_DBUS_CALL_FLAGS_NONE, 5000, NULL,
      polkit_client_call_done, &polkit_fixture);

    iterate_until(&polkit_fixture, polkit_condition, 5000);
    g_assert_true(polkit_fixture.check_seen);
    g_assert_cmpstr(polkit_fixture.check_subject, ==,
                    g_dbus_connection_get_unique_name(fixture->client));
    g_assert_cmpstr(polkit_fixture.check_action, ==, action);
    g_assert_nonnull(polkit_fixture.check_cancellation_id);
    g_assert_cmpstr(polkit_fixture.check_cancellation_id, !=, "");
    g_assert_cmpuint(polkit_fixture.check_flags, ==, 1u);
    g_assert_error(polkit_fixture.client_error, G_DBUS_ERROR, G_DBUS_ERROR_AUTH_FAILED);

    for (j = 0; j < G_N_ELEMENTS(paths); j++)
    {
      g_autofree gchar *actual = NULL;
      assert_locale_file_unchanged(paths[j], &before[j]);
      g_assert_true(g_file_get_contents(paths[j], &actual, NULL, &error));
      g_assert_no_error(error);
      g_assert_cmpstr(actual, ==, contents[j]);
    }
  }

  for (j = 0; j < G_N_ELEMENTS(paths); j++)
    g_assert_cmpint(g_unlink(paths[j]), ==, 0);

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
  const gchar *locale[] = { "LANG=en_US.UTF-8", NULL };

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

  /* Shutting down the daemon cancels the pending authorization. */
  rcl_daemon_shutdown(daemon);
  rcl_daemon_drain_authorizations(daemon);
  iterate_until(&polkit_fixture, polkit_cancel_condition, 5000);

  g_assert_false(g_file_test(RCL_LANG_SH_FILE, G_FILE_TEST_EXISTS));
  g_assert_false(g_file_test(RCL_LANG_CSH_FILE, G_FILE_TEST_EXISTS));
  g_assert_cmpstr(polkit_fixture.cancel_cancellation_id, ==,
                  polkit_fixture.check_cancellation_id);
  g_assert_nonnull(polkit_fixture.client_error);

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
test_polkit_timeout(Fixture *fixture, gconstpointer user_data)
{
  GError *error = NULL;
  GDBusConnection *daemon_bus = connect_test_bus(fixture->address);
  GDBusConnection *polkit_bus = connect_test_bus(fixture->address);
  GDBusNodeInfo *node = g_dbus_node_info_new_for_xml(test_polkit_xml, &error);
  PolkitFixture polkit_fixture = { .hold_check = TRUE };
  RclDaemon *daemon = rcl_daemon_new();
  guint registration_id;
  guint name_result;
  const gchar *locale[] = { "LANG=en_US.UTF-8", NULL };
  g_autofree gchar *remote_error = NULL;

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
  iterate_until(&polkit_fixture, polkit_cancel_condition, 5000);

  g_assert_nonnull(polkit_fixture.client_error);
  remote_error = g_dbus_error_get_remote_error(polkit_fixture.client_error);
  g_assert_cmpstr(remote_error, ==, "org.freedesktop.DBus.Error.Timeout");
  g_assert_cmpstr(polkit_fixture.cancel_cancellation_id, ==,
                  polkit_fixture.check_cancellation_id);
  g_assert_false(g_file_test(RCL_LANG_SH_FILE, G_FILE_TEST_EXISTS));
  g_assert_false(g_file_test(RCL_LANG_CSH_FILE, G_FILE_TEST_EXISTS));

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

/* Compare inode and high-resolution mtime to detect an unnecessary rename. */
static void
assert_locale_file_unchanged(const gchar *path, const GStatBuf *before)
{
  GStatBuf after;
  g_assert_cmpint(g_stat(path, &after), ==, 0);
  g_assert_cmpuint(after.st_ino, ==, before->st_ino);
  g_assert_cmpint(after.st_mtim.tv_sec, ==, before->st_mtim.tv_sec);
  g_assert_cmpint(after.st_mtim.tv_nsec, ==, before->st_mtim.tv_nsec);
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
    "# Keep this comment\nexport LANG=\"en_AU.UTF-8\"\n"
    "export LC_COLLATE=C\nexport LC_TIME=en_GB.UTF-8\n"
    "export LANGUAGE=\"en_US:en\"\n";
  const gchar *changed_csh =
    "#!/bin/csh\nsetenv LANG en_AU.UTF-8\nsetenv LC_COLLATE C\n"
    "setenv LC_TIME en_GB.UTF-8\nsetenv LANGUAGE en_US:en\n";
  const gchar *unset_sh =
    "# Keep this comment\nexport LANG=\"en_AU.UTF-8\"\n"
    "export LC_TIME=en_GB.UTF-8\nexport LANGUAGE=\"en_US:en\"\n";
  const gchar *unset_csh =
    "#!/bin/csh\nsetenv LANG en_AU.UTF-8\nsetenv LC_TIME en_GB.UTF-8\n"
    "setenv LANGUAGE en_US:en\n";
  const gchar *lang[] = { "LANG=en_AU.UTF-8", NULL };
  const gchar *unset[] = { "LC_COLLATE=", NULL };
  const gchar *invalid[] = { "LC_TIME=C", "UNKNOWN=C", NULL };
  const gchar *duplicate[] = { "LC_TIME=C", "LC_TIME=POSIX", NULL };
  const gchar *empty[] = { NULL };
  const gchar *replace[] = { "LANG=en_US.UTF-8", NULL };
  const gchar *layout_update[] = { "LANG=en_AU.UTF-8", "LC_TIME=en_GB.UTF-8", NULL };
  /* Suppress SetLocale's existing LANGUAGE fallback for en_AU so both
   * requests can be compared against the same expected file contents. */
  const gchar *layout_replace[] = { "LANG=en_AU.UTF-8", "LC_COLLATE=C",
                                   "LC_TIME=en_GB.UTF-8", "LANGUAGE=", NULL };
  const gchar *layout_sh =
    "#!/bin/sh\n\n# Preserve documentation\n"
    "#export LANG=C\n\texport LANG='en_US.UTF-8'  # preferred locale\n"
    "export LC_COLLATE=C\n\n# End of unrelated section\n"
    "# End of /etc/profile.d/lang.sh\n# Preserve trailing comment\n";
  const gchar *layout_csh =
    "#!/bin/csh\n\n# Preserve documentation\n"
    "\tsetenv LANG en_US.UTF-8  # preferred locale\n"
    "setenv LC_COLLATE C\n\n# End of /etc/profile.d/lang.csh";
  const gchar *layout_changed_sh =
    "#!/bin/sh\n\n# Preserve documentation\n"
    "#export LANG=C\n\texport LANG=\"en_AU.UTF-8\"  # preferred locale\n"
    "export LC_COLLATE=C\n\n# End of unrelated section\n"
    "export LC_TIME=\"en_GB.UTF-8\"\n"
    "# End of /etc/profile.d/lang.sh\n# Preserve trailing comment\n";
  const gchar *layout_changed_csh =
    "#!/bin/csh\n\n# Preserve documentation\n"
    "\tsetenv LANG en_AU.UTF-8  # preferred locale\n"
    "setenv LC_COLLATE C\n\nsetenv LC_TIME en_GB.UTF-8\n"
    "# End of /etc/profile.d/lang.csh";
  g_autoptr(GError) error = NULL;
  GDBusConnection *daemon_bus = connect_test_bus(fixture->address);
  GDBusConnection *polkit_bus = connect_test_bus(fixture->address);
  GDBusNodeInfo *node = g_dbus_node_info_new_for_xml(test_polkit_xml, &error);
  PolkitFixture polkit = { .authorized = TRUE };
  RclDaemon *daemon = rcl_daemon_new();
  guint registration_id, name_result;
  GVariant *reply;
  g_autofree gchar *after = NULL;
  GStatBuf sh_stat, csh_stat;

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

  /* A repeated partial request must not rename either file. */
  g_assert_cmpint(g_stat(RCL_LANG_SH_FILE, &sh_stat), ==, 0);
  g_assert_cmpint(g_stat(RCL_LANG_CSH_FILE, &csh_stat), ==, 0);
  rcl_locale_test_fail_rename_to(RCL_LANG_CSH_FILE);
  call_locale_method(fixture, daemon_bus, &polkit, "UpdateLocale", lang);
  rcl_locale_test_fail_rename_to(NULL);
  g_assert_no_error(polkit.client_error);
  assert_locale_file_unchanged(RCL_LANG_SH_FILE, &sh_stat);
  assert_locale_file_unchanged(RCL_LANG_CSH_FILE, &csh_stat);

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

  /* Keep the standard systemd-compatible replacement method. */
  call_locale_method(fixture, daemon_bus, &polkit, "SetLocale", replace);
  g_assert_no_error(polkit.client_error);
  g_assert_true(g_file_get_contents(RCL_LANG_SH_FILE, &after, NULL, &error));
  g_assert_no_error(error);
  g_assert_null(strstr(after, "LC_TIME"));
  g_assert_nonnull(strstr(after, "export LANG=\"en_US.UTF-8\""));

  g_clear_pointer(&after, g_free);
  g_assert_true(g_file_get_contents(RCL_LANG_CSH_FILE, &after, NULL, &error));
  g_assert_no_error(error);
  g_assert_null(strstr(after, "LC_COLLATE"));
  g_assert_null(strstr(after, "LC_TIME"));

  /* Replacement requests are also idempotent.
   * No-op requests still go through authorization. */
  g_assert_cmpint(g_stat(RCL_LANG_SH_FILE, &sh_stat), ==, 0);
  g_assert_cmpint(g_stat(RCL_LANG_CSH_FILE, &csh_stat), ==, 0);
  rcl_locale_test_fail_rename_to(RCL_LANG_CSH_FILE);
  call_locale_method(fixture, daemon_bus, &polkit, "SetLocale", replace);
  rcl_locale_test_fail_rename_to(NULL);
  g_assert_no_error(polkit.client_error);
  assert_locale_file_unchanged(RCL_LANG_SH_FILE, &sh_stat);
  assert_locale_file_unchanged(RCL_LANG_CSH_FILE, &csh_stat);

  /* Only the companion needs repair. A failed C-shell write must not
   * restore (and thereby replace) the untouched Bourne-shell file. */
  g_assert_true(g_file_set_contents(RCL_LANG_CSH_FILE,
      "setenv LANG en_AU.UTF-8\nsetenv LC_COLLATE C\n", -1, &error));
  g_assert_no_error(error);
  g_assert_cmpint(g_stat(RCL_LANG_CSH_FILE, &csh_stat), ==, 0);
  rcl_locale_test_fail_rename_to(RCL_LANG_CSH_FILE);
  call_locale_method(fixture, daemon_bus, &polkit, "SetLocale", replace);
  rcl_locale_test_fail_rename_to(NULL);
  g_assert_nonnull(polkit.client_error);
  assert_locale_file_unchanged(RCL_LANG_SH_FILE, &sh_stat);
  assert_locale_file_unchanged(RCL_LANG_CSH_FILE, &csh_stat);

  call_locale_method(fixture, daemon_bus, &polkit, "SetLocale", replace);
  g_assert_no_error(polkit.client_error);
  assert_locale_file_unchanged(RCL_LANG_SH_FILE, &sh_stat);

  /* Both shell formats retain the stock footer and surrounding text.
   * The C-shell fixture intentionally has no final newline. */
  g_assert_true(g_file_set_contents(RCL_LANG_SH_FILE, layout_sh, -1, &error));
  g_assert_no_error(error);
  g_assert_true(g_file_set_contents(RCL_LANG_CSH_FILE, layout_csh, -1, &error));
  g_assert_no_error(error);
  call_locale_method(fixture, daemon_bus, &polkit, "UpdateLocale", layout_update);
  g_assert_no_error(polkit.client_error);
  assert_locale_files(layout_changed_sh, layout_changed_csh);

  g_assert_cmpint(g_stat(RCL_LANG_SH_FILE, &sh_stat), ==, 0);
  g_assert_cmpint(g_stat(RCL_LANG_CSH_FILE, &csh_stat), ==, 0);
  call_locale_method(fixture, daemon_bus, &polkit, "UpdateLocale", layout_update);
  g_assert_no_error(polkit.client_error);
  assert_locale_file_unchanged(RCL_LANG_SH_FILE, &sh_stat);
  assert_locale_file_unchanged(RCL_LANG_CSH_FILE, &csh_stat);

  /* Explicit replacement uses the same layout-preserving writer. */
  g_assert_true(g_file_set_contents(RCL_LANG_SH_FILE, layout_sh, -1, &error));
  g_assert_no_error(error);
  g_assert_true(g_file_set_contents(RCL_LANG_CSH_FILE, layout_csh, -1, &error));
  g_assert_no_error(error);
  call_locale_method(fixture, daemon_bus, &polkit, "SetLocale", layout_replace);
  g_assert_no_error(polkit.client_error);
  assert_locale_files(layout_changed_sh, layout_changed_csh);

  /* Reconcile a pre-existing mismatch on the next authorized partial update.
   * A Bourne-shell value wins conflicts, a C-shell-only override survives,
   * and explicit empties in lang.sh are not treated as missing values. */
  g_assert_true(g_file_set_contents(RCL_LANG_SH_FILE,
      "# Keep sh\nexport LANG=en_US.UTF-8\nexport LC_TIME=en_GB.UTF-8\n"
      "export LC_NUMERIC=\nexport LC_MESSAGES=C\n", -1, &error));
  g_assert_no_error(error);
  g_assert_true(g_file_set_contents(RCL_LANG_CSH_FILE,
      "# Keep csh\nsetenv LANG en_GB.UTF-8\nsetenv LC_TIME C\n"
      "setenv LC_COLLATE C\nsetenv LC_NUMERIC C\n", -1, &error));
  g_assert_no_error(error);

  /* Reject a denied request without modifying either file. */
  g_assert_cmpint(g_stat(RCL_LANG_SH_FILE, &sh_stat), ==, 0);
  g_assert_cmpint(g_stat(RCL_LANG_CSH_FILE, &csh_stat), ==, 0);
  polkit.authorized = FALSE;
  call_locale_method(fixture, daemon_bus, &polkit, "UpdateLocale", lang);
  g_assert_error(polkit.client_error, G_DBUS_ERROR, G_DBUS_ERROR_AUTH_FAILED);
  assert_locale_file_unchanged(RCL_LANG_SH_FILE, &sh_stat);
  assert_locale_file_unchanged(RCL_LANG_CSH_FILE, &csh_stat);
  polkit.authorized = TRUE;

  call_locale_method(fixture, daemon_bus, &polkit, "UpdateLocale", lang);
  g_assert_no_error(polkit.client_error);
  assert_locale_files(
      "# Keep sh\nexport LANG=\"en_AU.UTF-8\"\nexport LC_TIME=en_GB.UTF-8\n"
      "export LC_MESSAGES=C\nexport LC_COLLATE=\"C\"\n",
      "# Keep csh\nsetenv LANG en_AU.UTF-8\nsetenv LC_TIME en_GB.UTF-8\n"
      "setenv LC_COLLATE C\nsetenv LC_MESSAGES C\n");

  g_assert_cmpint(g_stat(RCL_LANG_SH_FILE, &sh_stat), ==, 0);
  g_assert_cmpint(g_stat(RCL_LANG_CSH_FILE, &csh_stat), ==, 0);
  call_locale_method(fixture, daemon_bus, &polkit, "UpdateLocale", lang);
  g_assert_no_error(polkit.client_error);
  assert_locale_file_unchanged(RCL_LANG_SH_FILE, &sh_stat);
  assert_locale_file_unchanged(RCL_LANG_CSH_FILE, &csh_stat);

  /* Explicit removals override both scripts and do not reintroduce defaults. */
  call_locale_method(fixture, daemon_bus, &polkit, "UpdateLocale", unset);
  g_assert_no_error(polkit.client_error);
  assert_locale_files(
      "# Keep sh\nexport LANG=\"en_AU.UTF-8\"\nexport LC_TIME=en_GB.UTF-8\n"
      "export LC_MESSAGES=C\n",
      "# Keep csh\nsetenv LANG en_AU.UTF-8\nsetenv LC_TIME en_GB.UTF-8\n"
      "setenv LC_MESSAGES C\n");

  /* A missing Bourne-shell file is recovered from the C-shell snapshot. */
  g_assert_cmpint(unlink(RCL_LANG_SH_FILE), ==, 0);
  call_locale_method(fixture, daemon_bus, &polkit, "UpdateLocale", lang);
  g_assert_no_error(polkit.client_error);
  g_clear_pointer(&after, g_free);
  g_assert_true(g_file_get_contents(RCL_LANG_SH_FILE, &after, NULL, &error));
  g_assert_no_error(error);
  g_assert_nonnull(strstr(after, "export LC_TIME=\"en_GB.UTF-8\""));
  g_assert_nonnull(strstr(after, "export LC_MESSAGES=\"C\""));
  g_assert_null(strstr(after, "LC_COLLATE"));

  /* Full replacement clears omitted overrides in both files. */
  call_locale_method(fixture, daemon_bus, &polkit, "SetLocale", replace);
  g_assert_no_error(polkit.client_error);
  g_clear_pointer(&after, g_free);
  g_assert_true(g_file_get_contents(RCL_LANG_SH_FILE, &after, NULL, &error));
  g_assert_no_error(error);
  g_assert_null(strstr(after, "LC_TIME"));
  g_assert_null(strstr(after, "LC_MESSAGES"));
  g_assert_null(strstr(after, "LC_COLLATE"));
  g_clear_pointer(&after, g_free);
  g_assert_true(g_file_get_contents(RCL_LANG_CSH_FILE, &after, NULL, &error));
  g_assert_no_error(error);
  g_assert_null(strstr(after, "LC_TIME"));
  g_assert_null(strstr(after, "LC_MESSAGES"));
  g_assert_null(strstr(after, "LC_COLLATE"));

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
  g_test_add("/dbus/locale-property-csh-fallback", Fixture, NULL,
             fixture_setup, test_locale_property_csh_fallback, fixture_teardown);

  g_test_add("/dbus/accounts-language-observation", Fixture, NULL,
             fixture_setup, test_accounts_language_observation, fixture_teardown);
  g_test_add("/dbus/accounts-name-lifecycle", Fixture, NULL,
             fixture_setup, test_accounts_name_lifecycle, fixture_teardown);
  g_test_add("/dbus/repeated-start-stop-cleanup", Fixture, NULL,
             fixture_setup, test_repeated_start_stop_cleanup, fixture_teardown);
  g_test_add("/dbus/system-bus-restart", Fixture, NULL,
             fixture_setup, test_system_bus_restart, fixture_teardown);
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
  g_test_add("/polkit/timeout-cancels-check", Fixture, NULL,
             fixture_setup, test_polkit_timeout, fixture_teardown);

  return g_test_run();
}
