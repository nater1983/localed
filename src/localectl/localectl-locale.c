/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "localectl-locale.h"

#include <string.h>

static const gchar * const locale_keys[] = {
    "LANG", "LANGUAGE", "LC_CTYPE", "LC_NUMERIC", "LC_TIME",
    "LC_COLLATE", "LC_MONETARY", "LC_MESSAGES", "LC_PAPER",
    "LC_NAME", "LC_ADDRESS", "LC_TELEPHONE", "LC_MEASUREMENT",
    "LC_IDENTIFICATION"
};

static gint
key_index(const gchar *key)
{
    for (guint i = 0; i < G_N_ELEMENTS(locale_keys); i++)
        if (g_str_equal(key, locale_keys[i]))
            return (gint) i;
    return -1;
}

GStrv
localectl_parse_locale(gint argc, const gchar * const *argv,
                       gboolean unset, gboolean *update, GError **error)
{
    g_autoptr(GPtrArray) assignments = g_ptr_array_new_with_free_func(g_free);
    guint seen = 0;
    gboolean extension = unset;

    if (argc < 1) {
        g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
            unset ? _("unset-locale requires at least one locale variable")
                  : _("set-locale requires a locale or KEY=value arguments"));
        return NULL;
    }

    for (gint i = 0; i < argc; i++) {
        g_autofree gchar *key = NULL;
        const gchar *value;
        const gchar *separator = strchr(argv[i], '=');
        gint index;

        if (unset) {
            key = g_strdup(argv[i]);
            value = "";
        } else if (separator != NULL) {
            key = g_strndup(argv[i], separator - argv[i]);
            value = separator + 1;
        } else if (argc == 1) {
            key = g_strdup("LANG");
            value = argv[i];
            if (*value == '\0') {
                g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
                                    _("A bare locale must not be empty"));
                return NULL;
            }
        } else {
            g_set_error(error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
                        _("Expected KEY=value: %s"), argv[i]);
            return NULL;
        }

        index = key_index(key);
        if (index < 0) {
            g_set_error(error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
                        _("Unknown locale variable: %s"), key);
            return NULL;
        }
        if (seen & (1u << index)) {
            g_set_error(error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
                        _("Duplicate locale variable: %s"), key);
            return NULL;
        }
        seen |= 1u << index;

        /* Match the existing Bash client's literal syntax check. */
        if (strspn(value, "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_.@:,-")
            != strlen(value)) {
            g_set_error(error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
                        _("Invalid value for %s"), key);
            return NULL;
        }

        if (*value == '\0' || g_str_equal(key, "LANGUAGE"))
            extension = TRUE;

        g_ptr_array_add(assignments, g_strdup_printf("%s=%s", key, value));
    }

    g_ptr_array_add(assignments, NULL);
    *update = extension;
    return (GStrv) g_ptr_array_free(g_steal_pointer(&assignments), FALSE);
}

GStrv
localectl_collect_locales(const gchar *filter, GError **error)
{
    g_autoptr(GSubprocess) process = NULL;
    g_autofree gchar *output = NULL;
    g_autofree gchar *needle = NULL;
    g_auto(GStrv) lines = NULL;
    g_autoptr(GPtrArray) result = g_ptr_array_new_with_free_func(g_free);

    /* glibc's locale utility knows the archive and directory formats.
     * No shell or PATH lookup is needed on Slackware. */
    process = g_subprocess_new(G_SUBPROCESS_FLAGS_STDOUT_PIPE, error,
                               "/usr/bin/locale", "-a", NULL);
    if (process == NULL)
        return NULL;
    if (!g_subprocess_communicate_utf8(process, NULL, NULL, &output, NULL, error))
        return NULL;
    if (!g_subprocess_wait_check(process, NULL, error))
        return NULL;

    if (filter != NULL && *filter)
        needle = g_ascii_strdown(filter, -1);

    lines = g_strsplit(output, "\n", -1);
    for (guint i = 0; lines[i]; i++) {
        g_autofree gchar *lower = NULL;
        if (!*lines[i])
            continue;
        if (needle != NULL) {
            lower = g_ascii_strdown(lines[i], -1);
            if (strstr(lower, needle) == NULL)
                continue;
        }
        g_ptr_array_add(result, g_strdup(lines[i]));
    }
    g_ptr_array_add(result, NULL);
    return (GStrv) g_ptr_array_free(g_steal_pointer(&result), FALSE);
}
