/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "config.h"

#include <gio/gio.h>
#include <locale.h>
#include <libintl.h>
#include <stdlib.h>

#include "localectl-dbus.h"

int
main(int argc, char **argv)
{
    gboolean version = FALSE;
    GOptionEntry options[] = {
        { "version", 0, 0, G_OPTION_ARG_NONE, &version,
          N_("Show program version"), NULL },
        { NULL }
    };
    g_autoptr(GOptionContext) context = NULL;
    g_autoptr(GError) error = NULL;
    g_autoptr(GDBusConnection) connection = NULL;

    setlocale(LC_ALL, "");
    bindtextdomain(GETTEXT_PACKAGE, LOCALEDIR);
    bind_textdomain_codeset(GETTEXT_PACKAGE, "UTF-8");
    textdomain(GETTEXT_PACKAGE);

    context = g_option_context_new("[status]");
    g_option_context_set_summary(context,
        _("Query system locale and keyboard settings (development client)."));
    g_option_context_add_main_entries(context, options, GETTEXT_PACKAGE);

    if (!g_option_context_parse(context, &argc, &argv, &error)) {
        g_printerr("localectl: %s\n", error->message);
        return EXIT_FAILURE;
    }

    if (version) {
        g_print("localectl %s\n", PACKAGE_VERSION);
        return EXIT_SUCCESS;
    }

    if (argc > 2) {
        g_printerr("localectl: %s\n", _("Unexpected command arguments"));
        return EXIT_FAILURE;
    }

    if (argc == 2 && !g_str_equal(argv[1], "status")) {
        g_printerr("localectl: %s: %s\n",
                   _("Unsupported command in development client"), argv[1]);
        return EXIT_FAILURE;
    }

    connection = localectl_connect(&error);
    if (connection == NULL || !localectl_show_status(connection, &error)) {
        g_printerr("localectl: %s\n", error->message);
        return EXIT_FAILURE;
    }

    return EXIT_SUCCESS;
}
