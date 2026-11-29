/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "rcl-test-config.h"
#include "rcl-keymap-conversion.h"
#include <glib/gstdio.h>
#include <string.h>

static void
test_conversion(void)
{
  g_autoptr(GError) error = NULL;
  g_autofree gchar *root = g_dir_make_tmp("localed-conversion-XXXXXX", &error);
  g_assert_no_error(error);
  g_assert_nonnull(root);
  const gchar *dirs[] = { root, NULL };
  g_autofree gchar *xkb = g_build_filename(root, "xkb", NULL);
  g_assert_cmpint(g_mkdir(xkb, 0700), ==, 0);
  const gchar *names[] = { "uk.map", "ch.map", "ch-fr.map", "ru.map",
                           "de-latin1.map.gz", "xkb/us-dvorak.map.gz",
                           "xkb/us.map", "us.map", "fr-latin1.map" };
  for (guint i = 0; i < G_N_ELEMENTS(names); i++)
  {
    g_autofree gchar *path = g_build_filename(root, names[i], NULL);
    g_assert_true(g_file_set_contents(path, "", 0, &error));
    g_assert_no_error(error);
  }
  gchar *l = NULL, *m = NULL, *v = NULL, *o = NULL;
  g_assert_true(rcl_keymap_to_x11(RCL_TEST_CONVERSION_MAP, dirs, "uk", &l, &m, &v, &o));
  g_assert_cmpstr(l, ==, "gb");
  g_assert_cmpstr(m, ==, "pc105");
  g_assert_cmpstr(v, ==, "");
  g_assert_cmpstr(o, ==, "terminate:ctrl_alt_bksp");
  g_free(l); g_free(m); g_free(v); g_free(o);

  g_assert_true(rcl_keymap_to_x11(RCL_TEST_CONVERSION_MAP, dirs, "ru", &l, &m, &v, &o));
  g_assert_cmpstr(l, ==, "ru,us");
  g_assert_nonnull(strstr(o, "grp:shifts_toggle"));
  g_free(l); g_free(m); g_free(v); g_free(o);

  g_assert_true(rcl_keymap_to_x11(RCL_TEST_CONVERSION_MAP, dirs, "us-dvorak", &l, &m, &v, &o));
  g_assert_cmpstr(l, ==, "us");
  g_assert_cmpstr(v, ==, "dvorak");
  g_assert_cmpstr(m, ==, "microsoftpro");
  g_free(l); g_free(m); g_free(v); g_free(o);

  g_assert_false(rcl_keymap_to_x11(RCL_TEST_CONVERSION_MAP, dirs, "../uk", &l, &m, &v, &o));
  g_assert_null(l); g_assert_null(m); g_assert_null(v); g_assert_null(o);

  const struct { const gchar *layout, *model, *variant, *options, *want; } cases[] = {
    { "gb", "pc105", "", "", "uk" },
    { "ch", "pc105", "fr", "", "ch-fr" },
    { "ch", "pc105", "de_nodeadkeys", "", "ch" },
    { "de", "pc105", "", "", "de-latin1" },
    { "fr", "pc105", "", "", "fr-latin1" },
    { "us", "pc105", "dvorak", "", "us-dvorak" },
    { "ru,us", "pc105", "", "", "ru" },
    { "us,ru", "pc105", "", "", "ru" },
    { "us,de", "pc105", "dvorak,", "", "us-dvorak" },
    { "jp", "jp106", "", "", NULL },
    { "", "", "", "", NULL }
  };
  for (guint i = 0; i < G_N_ELEMENTS(cases); i++)
  {
    g_autofree gchar *result = rcl_x11_to_keymap(RCL_TEST_CONVERSION_MAP, dirs,
      cases[i].layout, cases[i].model, cases[i].variant, cases[i].options);
    g_assert_cmpstr(result, ==, cases[i].want);
  }
  for (guint i = 0; i < G_N_ELEMENTS(names); i++)
  {
    g_autofree gchar *path = g_build_filename(root, names[i], NULL);
    g_assert_cmpint(g_remove(path), ==, 0);
  }
  g_assert_cmpint(g_rmdir(xkb), ==, 0);
  g_assert_cmpint(g_rmdir(root), ==, 0);
}

int
main(int argc, char **argv)
{
  g_test_init(&argc, &argv, NULL);
  g_test_add_func("/keymap-conversion/upstream", test_conversion);
  return g_test_run();
}
