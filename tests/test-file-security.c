/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "../src/rcl-locale.c"

static void
test_restore(void)
{
  g_autoptr(GError) error = NULL;
  g_autofree gchar *dir = g_dir_make_tmp("localed-rollback-XXXXXX", &error);
  g_assert_no_error(error);
  g_autofree gchar *path = g_build_filename(dir, "config", NULL);
  RclFileSnapshot snapshot = {0};
  GStatBuf before, after;
  g_autofree gchar *contents = NULL;
  g_assert_true(g_file_set_contents(path, "original", -1, &error));
  g_assert_no_error(error);
  if (geteuid() == 0)
    g_assert_cmpint(chown(path, 12345, 12346), ==, 0);
  g_assert_cmpint(g_chmod(path, 0640), ==, 0);
  g_assert_cmpint(g_stat(path, &before), ==, 0);
  g_assert_true(rcl_file_snapshot_take(&snapshot, path, &error));
  g_assert_no_error(error);
  g_assert_cmpuint(snapshot.uid, ==, before.st_uid);
  g_assert_cmpuint(snapshot.gid, ==, before.st_gid);
  g_assert_cmpint(g_unlink(path), ==, 0);
  g_assert_true(g_file_set_contents(path, "changed", -1, &error));
  g_assert_true(rcl_file_snapshot_restore(&snapshot, &error));
  g_assert_no_error(error);
  g_assert_cmpint(g_stat(path, &after), ==, 0);
  g_assert_cmpuint(after.st_uid, ==, before.st_uid);
  g_assert_cmpuint(after.st_gid, ==, before.st_gid);
  g_assert_cmpuint(after.st_mode & 07777, ==, before.st_mode & 07777);
  g_assert_true(g_file_get_contents(path, &contents, NULL, &error));
  g_assert_cmpstr(contents, ==, "original");
  rcl_file_snapshot_clear(&snapshot);
  g_assert_cmpint(g_unlink(path), ==, 0);
  g_assert_cmpint(g_rmdir(dir), ==, 0);
}

static void
test_absent(void)
{
  g_autoptr(GError) error = NULL;
  g_autofree gchar *dir = g_dir_make_tmp("localed-absent-XXXXXX", &error);
  g_assert_no_error(error);
  g_autofree gchar *path = g_build_filename(dir, "config", NULL);
  RclFileSnapshot snapshot = {0};
  g_assert_true(rcl_file_snapshot_take(&snapshot, path, &error));
  g_assert_no_error(error);
  g_assert_false(snapshot.existed);
  g_assert_true(g_file_set_contents(path, "new", -1, &error));
  g_assert_true(rcl_file_snapshot_restore(&snapshot, &error));
  g_assert_no_error(error);
  g_assert_false(g_file_test(path, G_FILE_TEST_EXISTS));
  rcl_file_snapshot_clear(&snapshot);
  g_assert_cmpint(g_rmdir(dir), ==, 0);
}

static void
test_nonregular(void)
{
  g_autoptr(GError) error = NULL;
  g_autofree gchar *dir = g_dir_make_tmp("localed-fifo-XXXXXX", &error);
  g_assert_no_error(error);
  g_autofree gchar *path = g_build_filename(dir, "fifo", NULL);
  RclFileSnapshot snapshot = {0};
  g_assert_cmpint(mkfifo(path, 0600), ==, 0);
  g_assert_false(rcl_file_snapshot_take(&snapshot, path, &error));
  g_assert_error(error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT);
  g_assert_null(snapshot.path);
  g_assert_cmpint(g_unlink(path), ==, 0);
  g_assert_cmpint(g_rmdir(dir), ==, 0);
}

static void
test_diagnostics(void)
{
  GError *primary = g_error_new_literal(G_IO_ERROR, G_IO_ERROR_PERMISSION_DENIED, "primary");
  rcl_report_rollback_failure(&primary, g_error_new_literal(G_IO_ERROR, G_IO_ERROR_FAILED, "rollback one"));
  rcl_report_rollback_failure(&primary, g_error_new_literal(G_IO_ERROR, G_IO_ERROR_FAILED, "rollback two"));
  g_assert_error(primary, G_IO_ERROR, G_IO_ERROR_PERMISSION_DENIED);
  g_test_expect_message(NULL, G_LOG_LEVEL_WARNING, "*primary*rollback one*rollback two*");
  rcl_report_write_failure(NULL, primary);
  g_test_assert_expected_messages();
  g_test_expect_message(NULL, G_LOG_LEVEL_WARNING, "*rollback alone*");
  rcl_report_rollback_failure(NULL, g_error_new_literal(G_IO_ERROR, G_IO_ERROR_FAILED, "rollback alone"));
  g_test_assert_expected_messages();
}

int
main(int argc, char **argv)
{
  g_test_init(&argc, &argv, NULL);
  g_test_add_func("/file-security/restore", test_restore);
  g_test_add_func("/file-security/absent", test_absent);
  g_test_add_func("/file-security/nonregular", test_nonregular);
  g_test_add_func("/file-security/diagnostics", test_diagnostics);
  return g_test_run();
}
