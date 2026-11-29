/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "localectl-keymap.h"

#include <glib/gstdio.h>
#include <unistd.h>

static void
test_parse(void)
{
    const gchar *one[] = {"us", NULL};
    const gchar *two[] = {"us", "de", NULL};
    const gchar *reset[] = {"", "", NULL};
    const gchar *bad[] = {"../us", NULL};
    const gchar *option[] = {"-bad", NULL};
    const gchar *bad_toggle[] = {"us", "bad/name", NULL};
    const gchar *three[] = {"us", "de", "fr", NULL};
    const gchar *keymap = NULL, *toggle = NULL;
    g_autoptr(GError) error = NULL;

    g_assert_true(localectl_parse_keymap(1, one, &keymap, &toggle, &error));
    g_assert_cmpstr(keymap, ==, "us");
    g_assert_cmpstr(toggle, ==, "");
    g_assert_true(localectl_parse_keymap(2, two, &keymap, &toggle, &error));
    g_assert_cmpstr(toggle, ==, "de");
    g_assert_true(localectl_parse_keymap(2, reset, &keymap, &toggle, &error));
    g_assert_cmpstr(keymap, ==, "");
    g_assert_cmpstr(toggle, ==, "");
    g_assert_no_error(error);

    const gchar * const *invalid[] = {NULL, bad, option, bad_toggle, three};
    const gint counts[] = {0, 1, 1, 2, 3};
    for (guint i = 0; i < G_N_ELEMENTS(invalid); i++) {
        g_assert_false(localectl_parse_keymap(counts[i], invalid[i],
                                              &keymap, &toggle, &error));
        g_assert_error(error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT);
        g_clear_error(&error);
    }
}

static void
test_collect(void)
{
    g_autoptr(GError) error = NULL;
    g_autofree gchar *root = g_dir_make_tmp("localectl-keymaps-XXXXXX", &error);
    g_assert_no_error(error);
    g_assert_nonnull(root);

    g_autofree gchar *nested = g_build_filename(root, "nested", NULL);
    g_autofree gchar *us = g_build_filename(root, "us.map", NULL);
    g_autofree gchar *de = g_build_filename(nested, "de.map.gz", NULL);
    g_autofree gchar *duplicate = g_build_filename(nested, "us.map.gz", NULL);
    g_autofree gchar *alias = g_build_filename(root, "alias.map", NULL);
    g_autofree gchar *loop = g_build_filename(nested, "loop", NULL);
    g_autofree gchar *bad = g_build_filename(root, "-bad.map", NULL);
    g_autofree gchar *other = g_build_filename(root, "notes.txt", NULL);
    const gchar *dirs[] = {root, nested, NULL};

    g_assert_cmpint(g_mkdir(nested, 0700), ==, 0);
    const gchar *files[] = {us, de, duplicate, bad, other};
    for (guint i = 0; i < G_N_ELEMENTS(files); i++) {
        g_assert_true(g_file_set_contents(files[i], "", 0, &error));
        g_assert_no_error(error);
    }
    g_assert_cmpint(symlink(us, alias), ==, 0);
    g_assert_cmpint(symlink(root, loop), ==, 0);

    g_auto(GStrv) names = localectl_collect_keymaps(dirs, NULL, &error);
    g_assert_no_error(error);
    g_assert_nonnull(names);
    g_assert_cmpuint(g_strv_length(names), ==, 3);
    g_assert_cmpstr(names[0], ==, "alias");
    g_assert_cmpstr(names[1], ==, "de");
    g_assert_cmpstr(names[2], ==, "us");

    g_auto(GStrv) filtered = localectl_collect_keymaps(dirs, "DE", &error);
    g_assert_no_error(error);
    g_assert_nonnull(filtered);
    g_assert_cmpuint(g_strv_length(filtered), ==, 1);
    g_assert_cmpstr(filtered[0], ==, "de");

    g_auto(GStrv) no_match = localectl_collect_keymaps(dirs, "[", &error);
    g_assert_no_error(error);
    g_assert_nonnull(no_match);
    g_assert_null(no_match[0]);

    g_assert_cmpint(g_unlink(loop), ==, 0);
    g_assert_cmpint(g_unlink(alias), ==, 0);
    for (guint i = 0; i < G_N_ELEMENTS(files); i++)
        g_assert_cmpint(g_unlink(files[i]), ==, 0);
    g_assert_cmpint(g_rmdir(nested), ==, 0);
    g_assert_cmpint(g_rmdir(root), ==, 0);

    g_auto(GStrv) missing = localectl_collect_keymaps(dirs, NULL, &error);
    g_assert_null(missing);
    g_assert_error(error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND);
}

int
main(int argc, char **argv)
{
    g_test_init(&argc, &argv, NULL);
    g_test_add_func("/localectl/keymap/parse", test_parse);
    g_test_add_func("/localectl/keymap/collect", test_collect);
    return g_test_run();
}
