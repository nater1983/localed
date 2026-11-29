/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "localectl-pager.h"

static void
test_policy(void)
{
    g_assert_true(localectl_should_page(FALSE, TRUE, "xterm-256color"));
    g_assert_false(localectl_should_page(TRUE, TRUE, "xterm"));
    g_assert_false(localectl_should_page(FALSE, FALSE, "xterm"));
    g_assert_false(localectl_should_page(FALSE, TRUE, "dumb"));
    g_assert_false(localectl_should_page(FALSE, TRUE, NULL));
    g_assert_false(localectl_should_page(FALSE, TRUE, ""));
    g_assert_false(localectl_should_page(FALSE, TRUE, "../xterm"));
    g_assert_false(localectl_should_page(FALSE, TRUE, "xterm;evil"));
}

static void
test_environment(void)
{
    g_auto(GStrv) env = localectl_pager_environment("xterm");
    g_assert_cmpstr(g_environ_getenv(env, "TERM"), ==, "xterm");
    g_assert_cmpstr(g_environ_getenv(env, "LESSSECURE"), ==, "1");
    g_assert_cmpstr(g_environ_getenv(env, "LESSHISTFILE"), ==, "-");
    g_assert_cmpstr(g_environ_getenv(env, "PATH"), ==, "/usr/bin:/bin");
    const gchar *blocked[] = {
        "PAGER", "SYSTEMD_PAGER", "LESS", "LESSOPEN", "LESSCLOSE",
        "LESSSECURE_ALLOW", "LESSKEY", "LESSKEYIN", "SHELL", "LD_PRELOAD",
        "LD_LIBRARY_PATH", "TERMINFO", "TERMINFO_DIRS", NULL
    };
    for (guint i = 0; blocked[i]; i++)
        g_assert_null(g_environ_getenv(env, blocked[i]));
    g_auto(GStrv) unsafe = localectl_pager_environment("../bad");
    g_assert_cmpstr(g_environ_getenv(unsafe, "TERM"), ==, "dumb");
}

static void
test_output(void)
{
    const gchar *lines[] = {"alpha", "beta", NULL};
    g_autoptr(GError) error = NULL;
    g_assert_true(localectl_output_lines(lines, TRUE, &error));
    g_assert_no_error(error);
}

int
main(int argc, char **argv)
{
    g_test_init(&argc, &argv, NULL);
    g_test_add_func("/localectl/pager/policy", test_policy);
    g_test_add_func("/localectl/pager/environment", test_environment);
    g_test_add_func("/localectl/pager/direct-output", test_output);
    return g_test_run();
}
