/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "localectl-pager.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#define PAGER_PATH "/usr/bin/less"

static gboolean
term_is_safe(const gchar *term)
{
    return term && *term && strlen(term) <= 128 &&
        strspn(term, "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_.+-")
            == strlen(term) && g_ascii_isalnum(term[0]);
}

gboolean
localectl_should_page(gboolean no_pager, gboolean terminal, const gchar *term)
{
    return !no_pager && terminal && term_is_safe(term) &&
           !g_str_equal(term, "dumb");
}

GStrv
localectl_pager_environment(const gchar *term)
{
    /* Build a fresh environment: no PAGER, LESS, LESSOPEN, LESSCLOSE,
     * LESSSECURE_ALLOW, shell settings, loader variables or user terminfo. */
    gchar **env = g_new0(gchar *, 8);
    env[0] = g_strdup("PATH=/usr/bin:/bin");
    env[1] = g_strdup("LESSSECURE=1");
    env[2] = g_strdup("LESSHISTFILE=-");
    env[3] = g_strdup("HOME=/nonexistent");
    env[4] = g_strdup("XDG_CONFIG_HOME=/nonexistent");
    env[5] = g_strdup("LC_ALL=C");
    env[6] = g_strdup_printf("TERM=%s", term_is_safe(term) ? term : "dumb");
    return env;
}

static gboolean
write_direct(const gchar *text, gsize length, GError **error)
{
    if (fwrite(text, 1, length, stdout) != length || fflush(stdout) == EOF) {
        gint saved_errno = errno ? errno : EIO;
        g_set_error(error, G_IO_ERROR, g_io_error_from_errno(saved_errno),
                    _("Cannot write output: %s"), g_strerror(saved_errno));
        return FALSE;
    }
    return TRUE;
}

gboolean
localectl_output_lines(const gchar * const *lines, gboolean no_pager,
                        GError **error)
{
    g_autoptr(GString) text = g_string_new(NULL);
    const gchar *term = g_getenv("TERM");

    for (guint i = 0; lines[i]; i++) {
        g_string_append(text, lines[i]);
        g_string_append_c(text, '\n');
    }

    if (text->len == 0)
        return TRUE;
    if (!localectl_should_page(no_pager, isatty(STDOUT_FILENO), term))
        return write_direct(text->str, text->len, error);

    g_autoptr(GSubprocessLauncher) launcher =
        g_subprocess_launcher_new(G_SUBPROCESS_FLAGS_STDIN_PIPE);
    g_auto(GStrv) environment = localectl_pager_environment(term);
    g_subprocess_launcher_set_environ(launcher, environment);

    /* Use a fixed executable and arguments, with no shell evaluation. */
    g_autoptr(GError) spawn_error = NULL;
    g_autoptr(GSubprocess) process =
        g_subprocess_launcher_spawn(launcher, &spawn_error, PAGER_PATH, "-FX", NULL);
    if (process == NULL) {
        if (g_error_matches(spawn_error, G_SPAWN_ERROR, G_SPAWN_ERROR_NOENT) ||
            g_error_matches(spawn_error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND))
            return write_direct(text->str, text->len, error);
        g_propagate_error(error, g_steal_pointer(&spawn_error));
        return FALSE;
    }

    g_autoptr(GBytes) input = g_bytes_new_static(text->str, text->len);
    g_autoptr(GError) io_error = NULL;
    if (!g_subprocess_communicate(process, input, NULL, NULL, NULL, &io_error)) {
        /* A user may quit less before it consumes all input. */
        if (!g_error_matches(io_error, G_IO_ERROR, G_IO_ERROR_BROKEN_PIPE)) {
            g_subprocess_force_exit(process);
            (void) g_subprocess_wait(process, NULL, NULL);
            g_propagate_error(error, g_steal_pointer(&io_error));
            return FALSE;
        }
    }

    return g_subprocess_wait_check(process, NULL, error);
}
