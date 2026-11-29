/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "localectl-keymap.h"
#include "../rcl-keymap-validation.h"

#include <glib/gstdio.h>
#include <string.h>
#include <unistd.h>

gboolean
localectl_parse_keymap(gint argc, const gchar * const *argv,
                       const gchar **keymap, const gchar **toggle,
                       GError **error)
{
    if (argc < 1 || argc > 2) {
        g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
            _("set-keymap requires KEYMAP [TOGGLE]"));
        return FALSE;
    }

    for (gint i = 0; i < argc; i++) {
        if (*argv[i] && !rcl_keymap_name_is_valid(argv[i])) {
            g_set_error(error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
                        _("Invalid console keymap name: %s"), argv[i]);
            return FALSE;
        }
    }

    *keymap = argv[0];
    *toggle = argc == 2 ? argv[1] : "";
    return TRUE;
}

static void
collect_directory(const gchar *directory, GHashTable *names, guint depth)
{
    if (depth > 32)
        return;

    g_autoptr(GDir) dir = g_dir_open(directory, 0, NULL);
    const gchar *entry;

    if (!dir)
        return;

    while ((entry = g_dir_read_name(dir))) {
        if (entry[0] == '.')
            continue;

        g_autofree gchar *path = g_build_filename(directory, entry, NULL);
        if (!g_file_test(path, G_FILE_TEST_IS_SYMLINK) &&
            g_file_test(path, G_FILE_TEST_IS_DIR)) {
            collect_directory(path, names, depth + 1);
            continue;
        }

        gsize suffix_length;
        if (g_str_has_suffix(entry, ".map.gz"))
            suffix_length = strlen(".map.gz");
        else if (g_str_has_suffix(entry, ".map"))
            suffix_length = strlen(".map");
        else
            continue;

        if (!g_file_test(path, G_FILE_TEST_IS_REGULAR) ||
            g_access(path, R_OK) != 0)
            continue;

        g_autofree gchar *name = g_strndup(entry, strlen(entry) - suffix_length);
        if (rcl_keymap_name_is_valid(name))
            g_hash_table_add(names, g_steal_pointer(&name));
    }
}

static gint
compare_names(gconstpointer a, gconstpointer b)
{
    return g_strcmp0(a, b);
}

GStrv
localectl_collect_keymaps(const gchar * const *directories,
                          const gchar *filter, GError **error)
{
    g_autoptr(GHashTable) names = g_hash_table_new_full(
        g_str_hash, g_str_equal, g_free, NULL);
    g_autoptr(GPtrArray) result = g_ptr_array_new_with_free_func(g_free);
    g_autofree gchar *needle = NULL;
    g_autoptr(GList) keys = NULL;
    gboolean found = FALSE;

    if (directories == NULL)
        directories = rcl_keymap_default_directories();

    for (guint i = 0; directories[i]; i++) {
        if (!g_file_test(directories[i], G_FILE_TEST_IS_DIR) ||
            g_access(directories[i], R_OK | X_OK) != 0)
            continue;
        found = TRUE;
        collect_directory(directories[i], names, 0);
    }

    if (!found) {
        g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND,
                            _("No readable console keymap directory found"));
        return NULL;
    }

    if (filter && *filter)
        needle = g_ascii_strdown(filter, -1);

    keys = g_list_sort(g_hash_table_get_keys(names), compare_names);
    for (GList *item = keys; item; item = item->next) {
        const gchar *name = item->data;
        if (needle) {
            g_autofree gchar *lower = g_ascii_strdown(name, -1);
            if (!strstr(lower, needle))
                continue;
        }
        g_ptr_array_add(result, g_strdup(name));
    }

    g_ptr_array_add(result, NULL);
    return (GStrv) g_ptr_array_free(g_steal_pointer(&result), FALSE);
}

gboolean
localectl_list_keymaps(const gchar *filter, GError **error)
{
    g_auto(GStrv) names = localectl_collect_keymaps(NULL, filter, error);
    if (names == NULL)
        return FALSE;
    for (guint i = 0; names[i]; i++)
        g_print("%s\n", names[i]);
    return TRUE;
}
