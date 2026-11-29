/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "config.h"

#include <gio/gio.h>
#include <locale.h>
#include <libintl.h>
#include <stdlib.h>

#include "localectl-dbus.h"
#include "localectl-locale.h"
#include "localectl-keymap.h"

int
main(int argc, char **argv)
{
    gboolean version = FALSE;
    gboolean interactive = TRUE;
    gboolean no_pager = FALSE;
    gboolean convert = TRUE;
    gboolean update = FALSE;
    gboolean unset;
    const gchar *command;
    GOptionEntry options[] = {
        { "version", 0, 0, G_OPTION_ARG_NONE, &version,
          N_("Show program version"), NULL },
        { "no-ask-password", 0, G_OPTION_FLAG_REVERSE, G_OPTION_ARG_NONE,
          &interactive, N_("Do not ask for authentication"), NULL },
        { "no-convert", 0, G_OPTION_FLAG_REVERSE, G_OPTION_ARG_NONE,
          &convert, N_("Do not convert between console and X11 keymaps"), NULL },
        { "no-pager", 0, 0, G_OPTION_ARG_NONE, &no_pager,
          N_("Do not use a pager (development client prints directly)"), NULL },
        { NULL }
    };
    g_autoptr(GOptionContext) context = NULL;
    g_autoptr(GError) error = NULL;
    g_autoptr(GDBusConnection) connection = NULL;
    g_auto(GStrv) assignments = NULL;

    setlocale(LC_ALL, "");
    bindtextdomain(GETTEXT_PACKAGE, LOCALEDIR);
    bind_textdomain_codeset(GETTEXT_PACKAGE, "UTF-8");
    textdomain(GETTEXT_PACKAGE);

    context = g_option_context_new(_("COMMAND [ARGUMENT...]"));
    g_option_context_set_summary(context,
        _("Control system locale and keyboard settings (development client).\n\n"
          "Commands:\n"
          "  status                         Show current settings\n"
          "  list-locales [FILTER]          List available locales\n"
          "  set-locale LOCALE | KEY=value [...]  Set system locale variables\n"
          "  unset-locale KEY [...]         Remove named locale variables\n"
          "  list-keymaps [FILTER]          List available console keymaps\n"
          "  set-keymap KEYMAP [TOGGLE]     Set the console keymap"));
    g_option_context_add_main_entries(context, options, GETTEXT_PACKAGE);

    if (!g_option_context_parse(context, &argc, &argv, &error))
        goto fail;

    if (version) {
        g_print("localectl %s\n", PACKAGE_VERSION);
        return EXIT_SUCCESS;
    }

    command = argc > 1 ? argv[1] : "status";
    if (g_str_equal(command, "list-locales")) {
        if (argc > 3)
            goto unexpected;
        if (!localectl_list_locales(argc == 3 ? argv[2] : NULL, &error))
            goto fail;
        return EXIT_SUCCESS;
    }

    if (g_str_equal(command, "list-keymaps")) {
        if (argc > 3)
            goto unexpected;
        if (!localectl_list_keymaps(argc == 3 ? argv[2] : NULL, &error))
            goto fail;
        return EXIT_SUCCESS;
    }

    if (g_str_equal(command, "set-keymap")) {
        const gchar *keymap = NULL, *toggle = NULL;
        if (!localectl_parse_keymap(argc - 2,
                (const gchar * const *) (argv + 2), &keymap, &toggle, &error))
            goto fail;
        connection = localectl_connect(&error);
        if (connection == NULL ||
            !localectl_set_keymap(connection, keymap, toggle,
                                  convert, interactive, &error))
            goto fail;
        return EXIT_SUCCESS;
    }

    if (g_str_equal(command, "status")) {
        if (argc > 2)
            goto unexpected;
        connection = localectl_connect(&error);
        if (connection == NULL || !localectl_show_status(connection, &error))
            goto fail;
        return EXIT_SUCCESS;
    }

    unset = g_str_equal(command, "unset-locale");
    if (unset || g_str_equal(command, "set-locale")) {
        assignments = localectl_parse_locale(argc - 2,
                        (const gchar * const *) (argv + 2), unset, &update, &error);
        if (assignments == NULL)
            goto fail;

        connection = localectl_connect(&error);
        if (connection == NULL ||
            !localectl_set_locale(connection, (const gchar * const *) assignments,
                                 update, interactive, &error))
            goto fail;
        return EXIT_SUCCESS;
    }

    g_printerr("localectl: %s: %s\n",
               _("Unsupported command in development client"), command);
    return EXIT_FAILURE;

unexpected:
    g_printerr("localectl: %s\n", _("Unexpected command arguments"));
    return EXIT_FAILURE;

fail:
    g_printerr("localectl: %s\n", error->message);
    return EXIT_FAILURE;
}
