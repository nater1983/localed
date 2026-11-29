/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <gio/gio.h>
#include "localectl-dbus.h"

#define NAME "org.freedesktop.locale1"
#define PATH "/org/freedesktop/locale1"

static const gchar xml[] =
    "<node><interface name='" NAME "'>"
    "<method name='SetLocale'><arg type='as' direction='in'/>"
    "<arg type='b' direction='in'/></method>"
    "<method name='UpdateLocale'><arg type='as' direction='in'/>"
    "<arg type='b' direction='in'/></method>"
    "<method name='SetVConsoleKeyboard'><arg type='s' direction='in'/>"
    "<arg type='s' direction='in'/><arg type='b' direction='in'/>"
    "<arg type='b' direction='in'/></method>"
    "<method name='SetX11Keyboard'><arg type='s' direction='in'/>"
    "<arg type='s' direction='in'/><arg type='s' direction='in'/>"
    "<arg type='s' direction='in'/><arg type='b' direction='in'/>"
    "<arg type='b' direction='in'/></method>"
    "<property name='Locale' type='as' access='read'/>"
    "<property name='VConsoleKeymap' type='s' access='read'/>"
    "<property name='VConsoleKeymapToggle' type='s' access='read'/>"
    "<property name='X11Layout' type='s' access='read'/>"
    "<property name='X11Model' type='s' access='read'/>"
    "<property name='X11Variant' type='s' access='read'/>"
    "<property name='X11Options' type='s' access='read'/>"
    "</interface></node>";

typedef struct {
    guint calls;
    GMainLoop *loop;
    const gchar *address;
} Fixture;

static GVariant *
get_property(GDBusConnection *connection, const gchar *sender,
             const gchar *object_path, const gchar *interface_name,
             const gchar *property, GError **error, gpointer data)
{
    if (g_str_equal(property, "Locale")) {
        const gchar *values[] = {"LANG=C", "LC_TIME=de_DE.UTF-8", NULL};
        return g_variant_new_strv(values, -1);
    }

    if (g_str_equal(property, "VConsoleKeymap") ||
        g_str_equal(property, "X11Layout"))
        return g_variant_new_string("us");

    return g_variant_new_string("");
}

static void
handle_method(GDBusConnection *connection, const gchar *sender,
              const gchar *object_path, const gchar *interface_name,
              const gchar *method, GVariant *parameters,
              GDBusMethodInvocation *invocation, gpointer data)
{
    Fixture *fixture = data;
    GDBusMessage *message = g_dbus_method_invocation_get_message(invocation);
    gboolean interactive = (g_dbus_message_get_flags(message) &
                            G_DBUS_MESSAGE_FLAGS_ALLOW_INTERACTIVE_AUTHORIZATION) != 0;
    gboolean expected_interactive = FALSE;
    g_autoptr(GVariant) expected = NULL;
    const gchar *name = NULL;
    const gchar *locale[] = {"LANG=C", NULL};
    const gchar *update[] = {"LC_TIME=", NULL};

    switch (fixture->calls++) {
    case 0:
        name = "SetLocale";
        expected_interactive = TRUE;
        expected = g_variant_ref_sink(g_variant_new("(^asb)", locale, TRUE));
        break;
    case 1:
        name = "UpdateLocale";
        expected = g_variant_ref_sink(g_variant_new("(^asb)", update, FALSE));
        break;
    case 2:
        name = "SetVConsoleKeyboard";
        expected = g_variant_ref_sink(g_variant_new("(ssbb)", "us", "de",
                                                     FALSE, FALSE));
        break;
    case 3:
        name = "SetX11Keyboard";
        expected_interactive = TRUE;
        expected = g_variant_ref_sink(g_variant_new("(ssssbb)", "us,de",
                                                     "pc105", ",nodeadkeys",
                                                     "grp:alt_shift_toggle",
                                                     TRUE, TRUE));
        break;
    case 4:
        name = "SetLocale";
        expected = g_variant_ref_sink(g_variant_new("(^asb)", locale, FALSE));
        break;
    case 5:
    case 6:
        name = "SetVConsoleKeyboard";
        expected = g_variant_ref_sink(g_variant_new("(ssbb)", "us", "de",
                                                     FALSE, FALSE));
        break;
    case 7:
        name = "SetLocale";
        expected_interactive = TRUE;
        expected = g_variant_ref_sink(g_variant_new("(^asb)", locale, TRUE));
        break;
    case 8:
        name = "UpdateLocale";
        expected = g_variant_ref_sink(g_variant_new("(^asb)", update, FALSE));
        break;
    case 9:
        name = "SetX11Keyboard";
        expected = g_variant_ref_sink(g_variant_new("(ssssbb)", "us", "", "",
                                                     "", FALSE, FALSE));
        break;
    default:
        g_assert_not_reached();
    }

    g_assert_cmpstr(method, ==, name);
    g_assert_true(g_variant_equal(parameters, expected));
    g_assert_cmpint(interactive, ==, expected_interactive);

    if (fixture->calls == 5)
        g_dbus_method_invocation_return_dbus_error(invocation,
            "org.freedesktop.DBus.Error.AccessDenied", "Test denial");
    else
        g_dbus_method_invocation_return_value(invocation, g_variant_new("()"));
}

static const GDBusInterfaceVTable vtable = {
    .method_call = handle_method,
    .get_property = get_property
};

/* Execute the actual staged CLI against the private bus, not the host.
 * The child environment is set through the launcher, never process-wide. */
static void
run_cli(const gchar *address, const gchar * const *arguments,
        gboolean success, const gchar *expected_output,
        const gchar *expected_error)
{
    const gchar *binary = g_getenv("RCL_TEST_LOCALECTL");
    g_autoptr(GSubprocessLauncher) launcher = g_subprocess_launcher_new(
        G_SUBPROCESS_FLAGS_STDOUT_PIPE | G_SUBPROCESS_FLAGS_STDERR_PIPE);
    g_autoptr(GPtrArray) argv = g_ptr_array_new();
    g_autoptr(GError) error = NULL;
    g_autoptr(GSubprocess) process = NULL;
    g_autofree gchar *out = NULL;
    g_autofree gchar *err = NULL;

    g_assert_nonnull(binary);
    g_assert_true(g_path_is_absolute(binary));
    g_subprocess_launcher_setenv(launcher, "DBUS_SYSTEM_BUS_ADDRESS", address, TRUE);
    g_subprocess_launcher_setenv(launcher, "LC_ALL", "C", TRUE);
    g_ptr_array_add(argv, (gpointer) binary);
    for (guint i = 0; arguments[i]; i++)
        g_ptr_array_add(argv, (gpointer) arguments[i]);
    g_ptr_array_add(argv, NULL);
    process = g_subprocess_launcher_spawnv(launcher,
        (const gchar * const *) argv->pdata, &error);
    g_assert_no_error(error);
    g_assert_nonnull(process);
    g_assert_true(g_subprocess_communicate_utf8(process, NULL, NULL,
                                               &out, &err, &error));
    g_assert_no_error(error);
    g_assert_true(g_subprocess_get_if_exited(process));
    if (g_subprocess_get_exit_status(process) != (success ? 0 : 1))
        g_test_message("CLI stdout: %s; stderr: %s", out, err);
    g_assert_cmpint(g_subprocess_get_exit_status(process), ==, success ? 0 : 1);
    if (expected_output)
        g_assert_nonnull(g_strstr_len(out, -1, expected_output));
    if (expected_error)
        g_assert_nonnull(g_strstr_len(err, -1, expected_error));
}

/* The service dispatches on the main context. Synchronous client requests
 * run in a worker so they cannot block the service's dispatch thread. */
static void
client_worker(GTask *task, gpointer source, gpointer task_data,
              GCancellable *cancellable)
{
    GDBusConnection *client = G_DBUS_CONNECTION(source);
    g_autoptr(GError) error = NULL;
    g_autoptr(GVariant) properties = localectl_read_properties(client, &error);
    g_auto(GStrv) locales = NULL;
    const gchar *layout = NULL;
    const gchar *set[] = {"LANG=C", NULL};
    const gchar *update[] = {"LC_TIME=", NULL};

    g_assert_no_error(error);
    g_assert_nonnull(properties);
    g_assert_true(g_variant_lookup(properties, "Locale", "^as", &locales));
    g_assert_cmpstr(locales[0], ==, "LANG=C");
    g_assert_cmpstr(locales[1], ==, "LC_TIME=de_DE.UTF-8");
    g_assert_null(locales[2]);
    g_assert_true(g_variant_lookup(properties, "X11Layout", "&s", &layout));
    g_assert_cmpstr(layout, ==, "us");
    g_assert_true(localectl_show_status(client, &error));
    g_assert_no_error(error);

    g_assert_true(localectl_set_locale(client, set, FALSE, TRUE, &error));
    g_assert_no_error(error);
    g_assert_true(localectl_set_locale(client, update, TRUE, FALSE, &error));
    g_assert_no_error(error);
    g_assert_true(localectl_set_keymap(client, "us", "de", FALSE, FALSE, &error));
    g_assert_no_error(error);
    g_assert_true(localectl_set_x11_keymap(client, "us,de", "pc105",
                                          ",nodeadkeys", "grp:alt_shift_toggle",
                                          TRUE, TRUE, &error));
    g_assert_no_error(error);

    g_assert_false(localectl_set_locale(client, set, FALSE, FALSE, &error));
    g_assert_error(error, G_DBUS_ERROR, G_DBUS_ERROR_ACCESS_DENIED);
    Fixture *fixture = task_data;
    const gchar *before[] = {"--no-ask-password", "--no-convert",
                             "set-keymap", "us", "de", NULL};
    const gchar *after[] = {"set-keymap", "--no-convert", "us", "de",
                            "--no-ask-password", NULL};
    const gchar *locale_cli[] = {"set-locale", "C", NULL};
    const gchar *unset_cli[] = {"unset-locale", "LC_TIME", "--no-ask-password", NULL};
    const gchar *xkb_cli[] = {"--no-convert", "--no-ask-password",
                              "set-x11-keymap", "us", "", "", "", NULL};
    const gchar *full[] = {"--full", "--no-pager", "status", NULL};
    const gchar *short_full[] = {"status", "-l", NULL};
    const gchar *remote[] = {"-H", "example.invalid", "set-locale", "C", NULL};
    const gchar *machine[] = {"--machine=test", "set-keymap", "us", NULL};
    const gchar *unknown[] = {"--bogus-option", "status", NULL};
    const gchar *extra_args[] = {"status", "extra", NULL};

    run_cli(fixture->address, before, TRUE, NULL, NULL);
    run_cli(fixture->address, after, TRUE, NULL, NULL);
    run_cli(fixture->address, locale_cli, TRUE, NULL, NULL);
    run_cli(fixture->address, unset_cli, TRUE, NULL, NULL);
    run_cli(fixture->address, xkb_cli, TRUE, NULL, NULL);
    run_cli(fixture->address, full, TRUE, "LANG=C, LC_TIME=de_DE.UTF-8", NULL);
    run_cli(fixture->address, short_full, TRUE, "LANG=C, LC_TIME=de_DE.UTF-8", NULL);
    run_cli(fixture->address, remote, FALSE, NULL, "not supported");
    run_cli(fixture->address, machine, FALSE, NULL, "not supported");
    run_cli(fixture->address, unknown, FALSE, NULL, "Unknown option");
    run_cli(fixture->address, extra_args, FALSE, NULL, "Unexpected command arguments");

    g_task_return_boolean(task, TRUE);
}

static void
client_finished(GObject *source, GAsyncResult *result, gpointer data)
{
    Fixture *fixture = data;
    g_autoptr(GError) error = NULL;

    g_assert_true(g_task_propagate_boolean(G_TASK(result), &error));
    g_assert_no_error(error);
    g_main_loop_quit(fixture->loop);
}

static GDBusConnection *
open_private_connection(const gchar *address)
{
    g_autoptr(GError) error = NULL;
    GDBusConnection *connection = g_dbus_connection_new_for_address_sync(
        address, G_DBUS_CONNECTION_FLAGS_AUTHENTICATION_CLIENT |
                 G_DBUS_CONNECTION_FLAGS_MESSAGE_BUS_CONNECTION,
        NULL, NULL, &error);
    g_assert_no_error(error);
    g_assert_nonnull(connection);
    g_dbus_connection_set_exit_on_close(connection, FALSE);
    return connection;
}

static void
test_private_bus(void)
{
    g_autoptr(GTestDBus) bus = g_test_dbus_new(G_TEST_DBUS_NONE);
    g_autoptr(GDBusConnection) server = NULL;
    g_autoptr(GDBusConnection) client = NULL;
    g_autoptr(GDBusNodeInfo) info = NULL;
    g_autoptr(GError) error = NULL;
    g_autoptr(GVariant) name_reply = NULL;
    g_autoptr(GTask) task = NULL;
    g_autoptr(GMainLoop) loop = g_main_loop_new(NULL, FALSE);
    Fixture fixture = { .loop = loop };
    guint registration, name_result;

    g_test_dbus_up(bus);
    server = open_private_connection(g_test_dbus_get_bus_address(bus));
    client = open_private_connection(g_test_dbus_get_bus_address(bus));

    info = g_dbus_node_info_new_for_xml(xml, &error);
    g_assert_no_error(error);
    registration = g_dbus_connection_register_object(server, PATH,
        info->interfaces[0], &vtable, &fixture, NULL, &error);
    g_assert_no_error(error);
    g_assert_cmpuint(registration, >, 0);

    name_reply = g_dbus_connection_call_sync(server, "org.freedesktop.DBus",
        "/org/freedesktop/DBus", "org.freedesktop.DBus", "RequestName",
        g_variant_new("(su)", NAME, 0u), G_VARIANT_TYPE("(u)"),
        G_DBUS_CALL_FLAGS_NONE, -1, NULL, &error);
    g_assert_no_error(error);
    g_assert_nonnull(name_reply);
    g_variant_get(name_reply, "(u)", &name_result);
    g_assert_cmpuint(name_result, ==, 1u);

    fixture.address = g_test_dbus_get_bus_address(bus);
    task = g_task_new(client, NULL, client_finished, &fixture);
    g_task_set_task_data(task, &fixture, NULL);
    g_task_run_in_thread(task, client_worker);
    g_main_loop_run(loop);
    g_assert_cmpuint(fixture.calls, ==, 10);

    g_clear_object(&task);
    g_assert_true(g_dbus_connection_unregister_object(server, registration));
    g_assert_true(g_dbus_connection_close_sync(client, NULL, &error));
    g_assert_no_error(error);
    g_assert_true(g_dbus_connection_close_sync(server, NULL, &error));
    g_assert_no_error(error);
    g_clear_object(&client);
    g_clear_object(&server);
    g_test_dbus_down(bus);
}

int
main(int argc, char **argv)
{
    g_test_init(&argc, &argv, NULL);
    g_test_add_func("/localectl/dbus/private-bus", test_private_bus);
    return g_test_run();
}
