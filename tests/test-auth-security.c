/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "../src/rcl-locale.c"

/* Register only the actual locale1 method handler, without configuration I/O.
 * Every request is deliberately invalid even if a regression authorizes it. */
typedef struct {
  GDBusMethodInvocation *pending;
  gchar *id;
  gchar *previous_id;
  gchar *subject;
  gchar *sender;
  gchar *action;
  guint flags;
  gboolean hold;
  gboolean challenge;
  gboolean cancelled;
  gboolean done;
  GError *error;
} Fixture;

static const gchar mock_xml[] =
  "<node><interface name='org.freedesktop.PolicyKit1.Authority'>"
  "<method name='CheckAuthorization'>"
  "<arg type='(sa{sv})' direction='in'/><arg type='s' direction='in'/>"
  "<arg type='a{ss}' direction='in'/><arg type='u' direction='in'/>"
  "<arg type='s' direction='in'/><arg type='(bba{ss})' direction='out'/>"
  "</method><method name='CancelCheckAuthorization'>"
  "<arg type='s' direction='in'/></method></interface></node>";

static void
mock_call(GDBusConnection *connection, const gchar *sender,
          const gchar *path, const gchar *interface, const gchar *method,
          GVariant *parameters, GDBusMethodInvocation *invocation, gpointer data)
{
  Fixture *f = data;
  if (g_str_equal(method, "CheckAuthorization"))
  {
    const gchar *kind, *action, *id, *name;
    g_autoptr(GVariant) subject = NULL;
    g_autoptr(GVariant) details = NULL;
    g_variant_get(parameters, "((&s@a{sv})&s@a{ss}u&s)",
                  &kind, &subject, &action, &details, &f->flags, &id);
    g_assert_cmpstr(kind, ==, "system-bus-name");
    g_assert_true(g_variant_lookup(subject, "name", "&s", &name));
    g_assert_true(g_dbus_is_unique_name(name));
    g_assert_true(g_uuid_string_is_valid(id));
    g_free(f->previous_id);
    f->previous_id = f->id;
    f->id = g_strdup(id);
    if (f->previous_id)
      g_assert_cmpstr(f->previous_id, !=, f->id);
    g_free(f->subject);
    f->subject = g_strdup(name);
    g_free(f->sender);
    f->sender = g_strdup(sender);
    g_free(f->action);
    f->action = g_strdup(action);
    if (f->hold)
    {
      f->pending = invocation;
      return;
    }
    g_dbus_method_invocation_return_value(invocation,
      g_variant_new("((bb@a{ss}))", FALSE, f->challenge,
                    g_variant_new_array(G_VARIANT_TYPE("{ss}"), NULL, 0)));
  }
  else
  {
    const gchar *id;
    g_assert_cmpstr(method, ==, "CancelCheckAuthorization");
    g_variant_get(parameters, "(&s)", &id);
    g_assert_cmpstr(id, ==, f->id);
    g_assert_cmpstr(sender, ==, f->sender);
    f->cancelled = TRUE;
    if (f->pending)
    {
      /* Deliberately return success after cancellation; it must not be used. */
      g_dbus_method_invocation_return_value(f->pending,
        g_variant_new("((bb@a{ss}))", TRUE, FALSE,
                      g_variant_new_array(G_VARIANT_TYPE("{ss}"), NULL, 0)));
      f->pending = NULL;
    }
    g_dbus_method_invocation_return_value(invocation, NULL);
  }
}

static const GDBusInterfaceVTable mock_vtable = { mock_call, NULL, NULL, {0} };

static GDBusConnection *
connect_bus(GTestDBus *bus)
{
  g_autoptr(GError) error = NULL;
  GDBusConnection *c = g_dbus_connection_new_for_address_sync(
    g_test_dbus_get_bus_address(bus),
    G_DBUS_CONNECTION_FLAGS_AUTHENTICATION_CLIENT |
    G_DBUS_CONNECTION_FLAGS_MESSAGE_BUS_CONNECTION, NULL, NULL, &error);
  g_assert_no_error(error);
  g_assert_nonnull(c);
  g_dbus_connection_set_exit_on_close(c, FALSE);
  return c;
}

static void
done(GObject *object, GAsyncResult *result, gpointer data)
{
  Fixture *f = data;
  g_autoptr(GVariant) reply = g_dbus_connection_call_finish(
    G_DBUS_CONNECTION(object), result, &f->error);
  g_assert_null(reply);
  f->done = TRUE;
}

static void
wait_for(Fixture *f, gboolean pending)
{
  gint64 end = g_get_monotonic_time() + 5 * G_TIME_SPAN_SECOND;
  while (!(pending ? f->pending != NULL : f->done && (!f->hold || f->cancelled))
         && g_get_monotonic_time() < end)
  {
    while (g_main_context_iteration(NULL, FALSE)) {}
    g_usleep(1000);
  }
  g_assert_true(pending ? f->pending != NULL : f->done && (!f->hold || f->cancelled));
}

static void
call_locale(Fixture *f, GDBusConnection *client, GDBusConnection *server,
            const gchar *method, GVariant *parameters)
{
  f->done = FALSE;
  g_clear_error(&f->error);
  g_dbus_connection_call(client, g_dbus_connection_get_unique_name(server),
    "/org/freedesktop/locale1", "org.freedesktop.locale1", method, parameters,
    G_VARIANT_TYPE("()"), G_DBUS_CALL_FLAGS_NONE, 5000, NULL, done, f);
}

static void
test_authorization(void)
{
  g_autoptr(GTestDBus) bus = g_test_dbus_new(G_TEST_DBUS_NONE);
  g_test_dbus_up(bus);
  g_autoptr(GDBusConnection) server = connect_bus(bus);
  g_autoptr(GDBusConnection) client = connect_bus(bus);
  g_autoptr(GDBusConnection) authority = connect_bus(bus);
  g_autoptr(GError) error = NULL;
  g_autoptr(GVariant) name_reply = g_dbus_connection_call_sync(authority,
    "org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus",
    "RequestName", g_variant_new("(su)", "org.freedesktop.PolicyKit1", 0u),
    G_VARIANT_TYPE("(u)"), G_DBUS_CALL_FLAGS_NONE, 5000, NULL, &error);
  g_assert_no_error(error);
  guint result;
  g_variant_get(name_reply, "(u)", &result);
  g_assert_cmpuint(result, ==, 1);
  Fixture f = {0};
  g_autoptr(GDBusNodeInfo) node = g_dbus_node_info_new_for_xml(mock_xml, &error);
  g_assert_no_error(error);
  guint registration = g_dbus_connection_register_object(authority,
    "/org/freedesktop/PolicyKit1/Authority", node->interfaces[0],
    &mock_vtable, &f, NULL, &error);
  g_assert_no_error(error);
  g_assert_cmpuint(registration, >, 0);

  RclLocaleDaemon *daemon = g_object_new(RCL_TYPE_LOCALE_DAEMON, NULL);
  daemon->priv->connection = g_object_ref(server);
  daemon->priv->auth_cancellable = g_cancellable_new();
  daemon->priv->introspection = g_dbus_node_info_new_for_xml(locale1_introspection_xml, &error);
  g_assert_no_error(error);
  daemon->priv->registration_id = g_dbus_connection_register_object(server,
    "/org/freedesktop/locale1", daemon->priv->introspection->interfaces[0],
    &interface_vtable, daemon, NULL, &error);
  g_assert_no_error(error);
  g_assert_cmpuint(daemon->priv->registration_id, >, 0);

  const gchar *invalid[] = {"INVALID=bad", NULL};
  call_locale(&f, client, server, "SetLocale", g_variant_new("(^asb)", invalid, FALSE));
  wait_for(&f, FALSE);
  g_assert_error(f.error, G_DBUS_ERROR, G_DBUS_ERROR_AUTH_FAILED);
  g_assert_cmpuint(f.flags, ==, 0);
  g_assert_cmpstr(f.subject, ==, g_dbus_connection_get_unique_name(client));
  g_assert_cmpstr(f.sender, ==, g_dbus_connection_get_unique_name(server));
  g_assert_cmpstr(f.action, ==, RCL_LOCALE_POLKIT_SET_LOCALE);

  f.challenge = TRUE;
  call_locale(&f, client, server, "SetVConsoleKeyboard",
              g_variant_new("(ssbb)", "invalid keymap!", "", FALSE, TRUE));
  wait_for(&f, FALSE);
  g_autofree gchar *remote = g_dbus_error_get_remote_error(f.error);
  g_assert_cmpstr(remote, ==, "org.freedesktop.DBus.Error.InteractiveAuthorizationRequired");
  g_assert_cmpuint(f.flags, ==, 1);
  g_assert_cmpstr(f.action, ==, RCL_LOCALE_POLKIT_SET_KEYBOARD);

  f.challenge = FALSE;
  f.hold = TRUE;
  call_locale(&f, client, server, "SetX11Keyboard",
              g_variant_new("(ssssbb)", "invalid layout!", "", "", "", FALSE, TRUE));
  wait_for(&f, TRUE);
  g_assert_cmpstr(f.action, ==, RCL_LOCALE_POLKIT_SET_KEYBOARD);
  rcl_daemon_shutdown(RCL_DAEMON(daemon));
  wait_for(&f, FALSE);
  g_assert_error(f.error, G_DBUS_ERROR, G_DBUS_ERROR_DISCONNECTED);
  g_assert_true(f.cancelled);

  g_clear_error(&f.error);
  g_free(f.id); g_free(f.previous_id); g_free(f.subject);
  g_free(f.sender); g_free(f.action);
  g_object_unref(daemon);
  g_dbus_connection_unregister_object(authority, registration);
  g_dbus_connection_close_sync(client, NULL, NULL);
  g_dbus_connection_close_sync(server, NULL, NULL);
  g_dbus_connection_close_sync(authority, NULL, NULL);
  while (g_main_context_iteration(NULL, FALSE)) {}
  g_test_dbus_down(bus);
}

int main(int argc, char **argv)
{
  g_test_init(&argc, &argv, NULL);
  g_test_add_func("/auth/managed-connection", test_authorization);
  return g_test_run();
}
