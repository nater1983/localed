/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "rcl-console-runtime.h"
#include <glib/gstdio.h>

static void
test_run(void)
{
  g_autoptr(GError) error = NULL;
  g_autofree gchar *dir = g_dir_make_tmp("localed-loadkeys-XXXXXX", &error);
  g_assert_no_error(error);
  g_assert_nonnull(dir);
  g_autofree gchar *program = g_build_filename(dir, "loadkeys-fixture", NULL);
  g_autofree gchar *output = g_build_filename(dir, "args", NULL);
  g_autofree gchar *quoted = g_shell_quote(output);
  g_autofree gchar *script = g_strdup_printf(
    "#!/bin/sh\nprintf '%%s\\n' \"$@\" > %s\n", quoted);
  g_assert_true(g_file_set_contents(program, script, -1, &error));
  g_assert_no_error(error);
  g_assert_cmpint(g_chmod(program, 0700), ==, 0);

  g_assert_cmpint(rcl_console_test_run(program, "/dev/test-vt", TRUE,
     "us", "de", 5000, &error), ==, RCL_CONSOLE_APPLIED);
  g_assert_no_error(error);
  g_autofree gchar *contents = NULL;
  g_assert_true(g_file_get_contents(output, &contents, NULL, &error));
  g_assert_no_error(error);
  g_assert_cmpstr(contents, ==, "-q\n-C\n/dev/test-vt\n-u\nus\nde\n");
  g_clear_pointer(&contents, g_free);

  g_assert_cmpint(rcl_console_test_run(program, "/dev/test-vt", FALSE,
     "uk", "", 5000, &error), ==, RCL_CONSOLE_APPLIED);
  g_assert_no_error(error);
  g_assert_true(g_file_get_contents(output, &contents, NULL, &error));
  g_assert_no_error(error);
  g_assert_cmpstr(contents, ==, "-q\n-C\n/dev/test-vt\nuk\n");
  g_assert_cmpint(g_unlink(output), ==, 0);

  g_assert_cmpint(rcl_console_test_run(program, "/dev/test-vt", FALSE,
     "", "", 5000, &error), ==, RCL_CONSOLE_SKIPPED);
  g_assert_no_error(error);
  g_assert_cmpint(rcl_console_test_run(program, "/dev/test-vt", FALSE,
     "-C", "", 5000, &error), ==, RCL_CONSOLE_FAILED);
  g_assert_error(error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT);
  g_clear_error(&error);
  g_assert_cmpint(rcl_console_test_run(program, "/dev/test-vt", FALSE,
     "us", "../unsafe", 5000, &error), ==, RCL_CONSOLE_FAILED);
  g_assert_error(error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT);
  g_clear_error(&error);
  g_assert_false(g_file_test(output, G_FILE_TEST_EXISTS));

  g_assert_true(g_file_set_contents(program, "#!/bin/sh\nexit 7\n", -1, &error));
  g_assert_no_error(error);
  g_assert_cmpint(g_chmod(program, 0700), ==, 0);
  g_assert_cmpint(rcl_console_test_run(program, "/dev/test-vt", FALSE,
     "us", "", 5000, &error), ==, RCL_CONSOLE_FAILED);
  g_assert_error(error, G_SPAWN_EXIT_ERROR, 7);
  g_clear_error(&error);

  g_assert_true(g_file_set_contents(program, "#!/bin/sh\nexec /bin/sleep 30\n", -1, &error));
  g_assert_no_error(error);
  g_assert_cmpint(g_chmod(program, 0700), ==, 0);
  gint64 started = g_get_monotonic_time();
  g_assert_cmpint(rcl_console_test_run(program, "/dev/test-vt", FALSE,
     "us", "", 100, &error), ==, RCL_CONSOLE_FAILED);
  g_assert_error(error, G_IO_ERROR, G_IO_ERROR_TIMED_OUT);
  g_clear_error(&error);
  g_assert_cmpint(g_get_monotonic_time() - started, <, 5 * G_TIME_SPAN_SECOND);
  g_assert_cmpint(g_unlink(program), ==, 0);
  g_assert_cmpint(rcl_console_test_run(program, "/dev/test-vt", FALSE,
     "us", "", 5000, &error), ==, RCL_CONSOLE_FAILED);
  g_assert_nonnull(error);
  g_clear_error(&error);
  g_assert_cmpint(g_rmdir(dir), ==, 0);
}

int
main(int argc, char **argv)
{
  g_test_init(&argc, &argv, NULL);
  g_test_add_func("/console-runtime/fixture", test_run);
  return g_test_run();
}
