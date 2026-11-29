/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "localectl-xkb.h"
#include "../rcl-xkb-config.h"

#include <string.h>

static const gchar * const properties_names[] = {
    "X11Layout", "X11Model", "X11Variant", "X11Options"
};
static const RclXkbValueType value_types[] = {
    RCL_XKB_VALUE_LAYOUT, RCL_XKB_VALUE_MODEL,
    RCL_XKB_VALUE_VARIANT, RCL_XKB_VALUE_OPTIONS
};

gboolean
localectl_check_xkb_args(gint argc, const gchar * const *argv, GError **error)
{
    if (argc < 1 || argc > 4) {
        g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
            _("set-x11-keymap requires LAYOUT [MODEL [VARIANT [OPTIONS]]]"));
        return FALSE;
    }
    for (gint i = 0; i < argc; i++) {
        if (!rcl_xkb_value_is_valid(value_types[i], argv[i])) {
            g_set_error(error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
                        _("Invalid X11 keyboard value for %s"), properties_names[i]);
            return FALSE;
        }
    }
    return TRUE;
}

GStrv
localectl_resolve_xkb(gint argc, const gchar * const *argv,
                      GVariant *properties, GError **error)
{
    if (!localectl_check_xkb_args(argc, argv, error))
        return NULL;

    g_auto(GStrv) fields = g_new0(gchar *, 5);
    for (gint i = 0; i < 4; i++) {
        const gchar *value = NULL;
        if (i < argc)
            value = argv[i];
        else if (!properties ||
                 !g_variant_lookup(properties, properties_names[i], "&s", &value)) {
            g_set_error(error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA,
                        _("Missing or invalid locale1 property: %s"), properties_names[i]);
            return NULL;
        }
        if (!rcl_xkb_value_is_valid(value_types[i], value)) {
            g_set_error(error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
                        _("Invalid X11 keyboard value for %s"), properties_names[i]);
            return NULL;
        }
        fields[i] = g_strdup(value);
    }
    return g_steal_pointer(&fields);
}

static gint
compare_names(gconstpointer a, gconstpointer b)
{
    return g_strcmp0(a, b);
}

GStrv
localectl_parse_xkb_list(const gchar *contents, LocalectlXkbSection section,
                         const gchar *layout, const gchar *filter)
{
    static const gchar * const sections[] = {"model", "layout", "variant", "option"};
    g_auto(GStrv) lines = g_strsplit(contents, "\n", -1);
    g_autoptr(GHashTable) names = g_hash_table_new_full(g_str_hash, g_str_equal,
                                                       g_free, NULL);
    g_autoptr(GPtrArray) result = g_ptr_array_new_with_free_func(g_free);
    g_autofree gchar *needle = filter && *filter ? g_ascii_strdown(filter, -1) : NULL;
    g_autofree gchar *prefix = layout && *layout ? g_strconcat(layout, ":", NULL) : NULL;
    g_autoptr(GList) sorted = NULL;
    gboolean in_section = FALSE;

    for (guint i = 0; lines[i]; i++) {
        gchar *line = g_strstrip(lines[i]);
        if (!*line || *line == '#')
            continue;
        if (*line == '!') {
            line++;
            while (g_ascii_isspace(*line))
                line++;
            gchar *end = line;
            while (*end && !g_ascii_isspace(*end))
                end++;
            g_autofree gchar *name = g_strndup(line, end - line);
            in_section = g_str_equal(name, sections[section]);
            continue;
        }
        if (!in_section)
            continue;

        gchar *end = line;
        while (*end && !g_ascii_isspace(*end))
            end++;
        g_autofree gchar *name = g_strndup(line, end - line);
        while (g_ascii_isspace(*end))
            end++;

        if (section == LOCALECTL_XKB_VARIANTS && prefix &&
            !g_str_has_prefix(end, prefix))
            continue;
        if (needle) {
            g_autofree gchar *lower = g_ascii_strdown(name, -1);
            if (!strstr(lower, needle))
                continue;
        }
        g_hash_table_add(names, g_steal_pointer(&name));
    }

    sorted = g_list_sort(g_hash_table_get_keys(names), compare_names);
    for (GList *item = sorted; item; item = item->next)
        g_ptr_array_add(result, g_strdup(item->data));
    g_ptr_array_add(result, NULL);
    return (GStrv) g_ptr_array_free(g_steal_pointer(&result), FALSE);
}

gboolean
localectl_list_xkb(LocalectlXkbSection section, const gchar *layout,
                    const gchar *filter, GError **error)
{
    static const gchar * const paths[] = {
        "/usr/share/X11/xkb/rules/base.lst",
        "/usr/share/xkeyboard-config-2/rules/base.lst",
        "/usr/share/xkeyboard-config/rules/base.lst"
    };
    g_autofree gchar *contents = NULL;
    g_auto(GStrv) names = NULL;

    for (guint i = 0; i < G_N_ELEMENTS(paths); i++) {
        g_autoptr(GError) read_error = NULL;
        if (g_file_get_contents(paths[i], &contents, NULL, &read_error))
            break;
        if (!g_error_matches(read_error, G_FILE_ERROR, G_FILE_ERROR_NOENT) &&
            !g_error_matches(read_error, G_FILE_ERROR, G_FILE_ERROR_NOTDIR)) {
            g_propagate_error(error, g_steal_pointer(&read_error));
            return FALSE;
        }
    }
    if (!contents) {
        g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND,
                            _("Cannot find XKB base.lst; is xkeyboard-config installed?"));
        return FALSE;
    }
    names = localectl_parse_xkb_list(contents, section, layout, filter);
    for (guint i = 0; names[i]; i++)
        g_print("%s\n", names[i]);
    return TRUE;
}
