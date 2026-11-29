/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "localectl-dbus.h"

#define LOCALE1_NAME "org.freedesktop.locale1"
#define LOCALE1_PATH "/org/freedesktop/locale1"
#define LOCALE1_INTERFACE "org.freedesktop.locale1"
#define PROPERTIES_INTERFACE "org.freedesktop.DBus.Properties"

static GVariant *
read_properties(GError **error)
{
    g_autoptr(GDBusConnection) connection = NULL;
    g_autoptr(GVariant) reply = NULL;
    GVariant *properties = NULL;

    connection = g_bus_get_sync(G_BUS_TYPE_SYSTEM, NULL, error);
    if (connection == NULL)
        return NULL;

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
localectl_show_status(GError **error)
{
    g_autoptr(GVariant) properties = read_properties(error);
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
