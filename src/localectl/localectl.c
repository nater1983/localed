/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "config.h"

#include <gio/gio.h>
#include <locale.h>
#include <libintl.h>
#include <stdlib.h>

#include "localectl-dbus.h"
#include "localectl-locale.h"
#include "localectl-keymap.h"
#include "localectl-xkb.h"
#include "localectl-pager.h"

int
main(int argc, char **argv)
{
    gboolean version = FALSE;
    gboolean interactive = TRUE;
    gboolean no_pager = FALSE;
    gboolean full = FALSE;
    g_autofree gchar *host = NULL;
    g_autofree gchar *machine = NULL;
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
        { "full", 'l', 0, G_OPTION_ARG_NONE, &full,
          N_("Show full values (the default; never truncated)"), NULL },
        { "host", 'H', 0, G_OPTION_ARG_STRING, &host,
          N_("Remote host (not supported)"), N_("HOST") },
        { "machine", 'M', 0, G_OPTION_ARG_STRING, &machine,
          N_("Local container (not supported)"), N_("MACHINE") },
        { "no-pager", 0, 0, G_OPTION_ARG_NONE, &no_pager,
          N_("Do not use a pager"), NULL },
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
          "  set-keymap KEYMAP [TOGGLE]     Set the console keymap\n"
          "  set-x11-keymap LAYOUT [MODEL [VARIANT [OPTIONS]]]\n"
          "                                 Set the X11 keyboard layout\n"
          "  list-x11-keymap-models [FILTER]\n"
          "  list-x11-keymap-layouts [FILTER]\n"
          "  list-x11-keymap-variants [LAYOUT] [FILTER]\n"
          "  list-x11-keymap-options [FILTER]"));
    g_option_context_add_main_entries(context, options, GETTEXT_PACKAGE);

    if (!g_option_context_parse(context, &argc, &argv, &error))
        goto fail;

    /* Fail closed: never silently run a remote request on this host. */
    if (host != NULL || machine != NULL) {
        g_printerr("localectl: %s\n",
                   _("Remote hosts and container machines are not supported"));
        return EXIT_FAILURE;
    }

    /* Status and lists already emit complete values regardless of width. */
    if (version) {
        g_print("localectl %s\n", PACKAGE_VERSION);
        return EXIT_SUCCESS;
    }

    command = argc > 1 ? argv[1] : "status";
    if (g_str_equal(command, "list-locales")) {
        if (argc > 3)
            goto unexpected;
        g_auto(GStrv) names = localectl_collect_locales(argc == 3 ? argv[2] : NULL, &error);
        if (!names || !localectl_output_lines((const gchar * const *) names, no_pager, &error))
            goto fail;
        return EXIT_SUCCESS;
    }

    if (g_str_equal(command, "list-keymaps")) {
        if (argc > 3)
            goto unexpected;
        g_auto(GStrv) names = localectl_collect_keymaps(NULL, argc == 3 ? argv[2] : NULL, &error);
        if (!names || !localectl_output_lines((const gchar * const *) names, no_pager, &error))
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

    static const gchar * const xkb_commands[] = {
        "list-x11-keymap-models", "list-x11-keymap-layouts",
        "list-x11-keymap-variants", "list-x11-keymap-options"
    };
    for (guint i = 0; i < G_N_ELEMENTS(xkb_commands); i++) {
        if (!g_str_equal(command, xkb_commands[i]))
            continue;
        gboolean variants = i == LOCALECTL_XKB_VARIANTS;
        if (argc > (variants ? 4 : 3))
            goto unexpected;
        const gchar *layout = variants && argc >= 3 ? argv[2] : NULL;
        const gchar *filter = variants ? (argc == 4 ? argv[3] : NULL)
                                        : (argc == 3 ? argv[2] : NULL);
        g_auto(GStrv) names = localectl_collect_xkb((LocalectlXkbSection) i, layout, filter, &error);
        if (!names || !localectl_output_lines((const gchar * const *) names, no_pager, &error))
            goto fail;
        return EXIT_SUCCESS;
    }

    if (g_str_equal(command, "set-x11-keymap")) {
        g_autoptr(GVariant) properties = NULL;
        g_auto(GStrv) fields = NULL;
        gint count = argc - 2;
        const gchar * const *args = (const gchar * const *) (argv + 2);

        if (!localectl_check_xkb_args(count, args, &error))
            goto fail;
        connection = localectl_connect(&error);
        if (!connection)
            goto fail;
        if (count < 4) {
            properties = localectl_read_properties(connection, &error);
            if (!properties)
                goto fail;
        }
        fields = localectl_resolve_xkb(count, args, properties, &error);
        if (!fields ||
            !localectl_set_x11_keymap(connection, fields[0], fields[1],
                                      fields[2], fields[3], convert,
                                      interactive, &error))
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
