/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "localectl-dbus.h"

#define LOCALE1_NAME "org.freedesktop.locale1"
#define LOCALE1_PATH "/org/freedesktop/locale1"
#define LOCALE1_INTERFACE "org.freedesktop.locale1"
#define PROPERTIES_INTERFACE "org.freedesktop.DBus.Properties"

GDBusConnection *
localectl_connect(GError **error)
{
    return g_bus_get_sync(G_BUS_TYPE_SYSTEM, NULL, error);
}

GVariant *
localectl_read_properties(GDBusConnection *connection, GError **error)
{
    g_autoptr(GVariant) reply = NULL;
    GVariant *properties = NULL;

    reply = g_dbus_connection_call_sync(connection,
                                        LOCALE1_NAME,
                                        LOCALE1_PATH,
                                        PROPERTIES_INTERFACE,
                                        "GetAll",
                                        g_variant_new("(s)", LOCALE1_INTERFACE),
                                        G_VARIANT_TYPE("(a{sv})"),
                                        G_DBUS_CALL_FLAGS_NONE,
                                        -1, NULL, error);
    if (reply == NULL)
        return NULL;

    g_variant_get(reply, "(@a{sv})", &properties);
    return properties;
}

static gboolean
call_setter(GDBusConnection *connection, const gchar *method,
            GVariant *parameters, gboolean interactive, GError **error)
{
    g_autoptr(GVariant) reply = NULL;
    GDBusCallFlags flags = interactive
        ? G_DBUS_CALL_FLAGS_ALLOW_INTERACTIVE_AUTHORIZATION
        : G_DBUS_CALL_FLAGS_NONE;

    /* Allow time for an existing Polkit agent to complete a prompt.
     * Do not retry failed writes: a timeout does not prove no change occurred. */
    reply = g_dbus_connection_call_sync(connection, LOCALE1_NAME,
                                        LOCALE1_PATH, LOCALE1_INTERFACE,
                                        method, parameters,
                                        G_VARIANT_TYPE_UNIT, flags,
                                        interactive ? 120000 : -1,
                                        NULL, error);
    return reply != NULL;
}

gboolean
localectl_set_locale(GDBusConnection *connection,
                     const gchar * const *locales,
                     gboolean update, gboolean interactive,
                     GError **error)
{
    return call_setter(connection, update ? "UpdateLocale" : "SetLocale",
                       g_variant_new("(^asb)", locales, interactive),
                       interactive, error);
}

gboolean
localectl_set_keymap(GDBusConnection *connection,
                     const gchar *keymap, const gchar *toggle,
                     gboolean convert, gboolean interactive,
                     GError **error)
{
    return call_setter(connection, "SetVConsoleKeyboard",
                       g_variant_new("(ssbb)", keymap, toggle,
                                     convert, interactive),
                       interactive, error);
}

gboolean
localectl_set_x11_keymap(GDBusConnection *connection,
                         const gchar *layout, const gchar *model,
                         const gchar *variant, const gchar *options,
                         gboolean convert, gboolean interactive,
                         GError **error)
{
    return call_setter(connection, "SetX11Keyboard",
                       g_variant_new("(ssssbb)", layout, model, variant,
                                     options, convert, interactive),
                       interactive, error);
}

static gboolean
missing_property(GError **error, const gchar *name)
{
    g_set_error(error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA,
                _("Missing or invalid locale1 property: %s"), name);
    return FALSE;
}

static void
status_line(const gchar *label, const gchar *value)
{
    g_print("%16s: %s\n", label, value);
}

gboolean
localectl_show_status(GDBusConnection *connection, GError **error)
{
    g_autoptr(GVariant) properties = localectl_read_properties(connection, error);
    g_auto(GStrv) locales = NULL;
    g_autofree gchar *locale = NULL;
    const gchar *keymap, *toggle, *layout, *model, *variant, *options;
    const gchar *names[] = {
        "VConsoleKeymap", "VConsoleKeymapToggle", "X11Layout",
        "X11Model", "X11Variant", "X11Options"
    };
    const gchar **values[] = {
        &keymap, &toggle, &layout, &model, &variant, &options
    };

    if (properties == NULL)
        return FALSE;

    if (!g_variant_lookup(properties, "Locale", "^as", &locales))
        return missing_property(error, "Locale");

    for (guint i = 0; i < G_N_ELEMENTS(names); i++) {
        if (!g_variant_lookup(properties, names[i], "&s", values[i]))
            return missing_property(error, names[i]);
    }

    locale = g_strjoinv(", ", locales);

    status_line(_("System Locale"), *locale ? locale : _("n/a"));
    status_line(_("VC Keymap"), *keymap ? keymap : _("(unset)"));
    if (*toggle)
        status_line(_("VC Keymap Tgl"), toggle);

    status_line(_("X11 Layout"), *layout ? layout : _("(unset)"));
    if (*layout) {
        status_line(_("X11 Model"), *model ? model : "-");
        status_line(_("X11 Variant"), *variant ? variant : "-");
        status_line(_("X11 Options"), *options ? options : "-");
    }

    return TRUE;
}
