/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "localectl-locale.h"

static void
check_parse(const gchar * const *args, gint argc, gboolean unset,
            gboolean expected_update, const gchar * const *expected)
{
    g_autoptr(GError) error = NULL;
    gboolean update = !expected_update;
    g_auto(GStrv) actual = localectl_parse_locale(argc, args, unset, &update, &error);

    g_assert_no_error(error);
    g_assert_nonnull(actual);
    g_assert_cmpint(update, ==, expected_update);
    for (guint i = 0; expected[i]; i++)
        g_assert_cmpstr(actual[i], ==, expected[i]);
    g_assert_null(actual[g_strv_length((GStrv) expected)]);
}

static void
test_standard(void)
{
    const gchar *bare[] = {"en_US.UTF-8", NULL};
    const gchar *bare_expected[] = {"LANG=en_US.UTF-8", NULL};
    const gchar *multiple[] = {"LANG=C", "LC_TIME=de_DE.UTF-8", NULL};

    check_parse(bare, 1, FALSE, FALSE, bare_expected);
    check_parse(multiple, 2, FALSE, FALSE, multiple);
}

static void
test_extension(void)
{
    const gchar *empty[] = {"LANG=C", "LC_TIME=", NULL};
    const gchar *language[] = {"LANG=C", "LANGUAGE=es:en", NULL};
    const gchar *unset[] = {"LC_TIME", "LANGUAGE", NULL};
    const gchar *unset_expected[] = {"LC_TIME=", "LANGUAGE=", NULL};

    check_parse(empty, 2, FALSE, TRUE, empty);
    check_parse(language, 2, FALSE, TRUE, language);
    check_parse(unset, 2, TRUE, TRUE, unset_expected);
}

static void
check_invalid(const gchar * const *args, gint argc, gboolean unset)
{
    g_autoptr(GError) error = NULL;
    gboolean update = FALSE;
    g_auto(GStrv) actual = localectl_parse_locale(argc, args, unset, &update, &error);

    g_assert_null(actual);
    g_assert_error(error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT);
}

static void
test_invalid(void)
{
    const gchar *unknown[] = {"LC_ALL=C", NULL};
    const gchar *duplicate[] = {"LANG=C", "LANG=POSIX", NULL};
    const gchar *malformed[] = {"LANG=C", "de_DE", NULL};
    const gchar *unsafe[] = {"LANG=$(id)", NULL};
    const gchar *unset_assignment[] = {"LANG=C", NULL};
    const gchar *duplicate_unset[] = {"LANG", "LANG", NULL};
    const gchar *empty_bare[] = {"", NULL};

    check_invalid(NULL, 0, FALSE);
    check_invalid(NULL, 0, TRUE);
    check_invalid(unknown, 1, FALSE);
    check_invalid(duplicate, 2, FALSE);
    check_invalid(malformed, 2, FALSE);
    check_invalid(unsafe, 1, FALSE);
    check_invalid(unset_assignment, 1, TRUE);
    check_invalid(duplicate_unset, 2, TRUE);
    check_invalid(empty_bare, 1, FALSE);
}

int
main(int argc, char **argv)
{
    g_test_init(&argc, &argv, NULL);
    g_test_add_func("/localectl/locale/standard", test_standard);
    g_test_add_func("/localectl/locale/extension", test_extension);
    g_test_add_func("/localectl/locale/invalid", test_invalid);
    return g_test_run();
}
