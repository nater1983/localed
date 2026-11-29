/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "rcl-defaults.h"
#include <glib/gstdio.h>

static void
test_defaults(void)
{
  g_autoptr(GError) error = NULL;
  g_autofree gchar *dir = g_dir_make_tmp("localed-defaults-XXXXXX", &error);
  g_assert_no_error(error);
  g_assert_nonnull(dir);
  g_autofree gchar *path = g_build_filename(dir, "localed", NULL);
  g_assert_cmpuint(rcl_defaults_idle_timeout(path, &error), ==, 30);
  g_assert_no_error(error);

  const struct { const gchar *text; guint timeout; gboolean invalid; } cases[] = {
    { "", 30, FALSE },
    { "# comment\nOTHER=1\n", 30, FALSE },
    { "IDLE_TIMEOUT=0\n", 0, FALSE },
    { " IDLE_TIMEOUT = 2 # comment\n", 2, FALSE },
    { "IDLE_TIMEOUT=\"12\"\n", 12, FALSE },
    { "IDLE_TIMEOUT='7'\n", 7, FALSE },
    { "IDLE_TIMEOUT=-1\n", 30, TRUE },
    { "IDLE_TIMEOUT=4294967296\n", 30, TRUE },
    { "IDLE_TIMEOUT=$(touch /tmp/never-run)\n", 30, TRUE },
    { "IDLE_TIMEOUT=1\nIDLE_TIMEOUT=0\n", 30, TRUE },
    { "IDLE_TIMEOUT=\n", 30, TRUE }
  };
  for (guint i = 0; i < G_N_ELEMENTS(cases); i++)
  {
    g_assert_true(g_file_set_contents(path, cases[i].text, -1, &error));
    g_assert_no_error(error);
    g_assert_cmpuint(rcl_defaults_idle_timeout(path, &error), ==, cases[i].timeout);
    if (cases[i].invalid)
      g_assert_error(error, G_KEY_FILE_ERROR, G_KEY_FILE_ERROR_INVALID_VALUE);
    else
      g_assert_no_error(error);
    g_clear_error(&error);
  }
  g_assert_cmpint(g_unlink(path), ==, 0);
  g_assert_cmpint(g_rmdir(dir), ==, 0);
}

int
main(int argc, char **argv)
{
  g_test_init(&argc, &argv, NULL);
  g_test_add_func("/defaults/idle-timeout", test_defaults);
  return g_test_run();
}
