/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "rcl-xkb-validation.h"

static void
test_valid(void)
{
  g_autoptr(GError) error = NULL;
  g_assert_true(rcl_xkb_validate("us", "pc105", "", "", &error));
  g_assert_no_error(error);
  g_assert_true(rcl_xkb_validate("ch", "pc105", "fr", "", &error));
  g_assert_no_error(error);
  g_assert_true(rcl_xkb_validate("us,de", "pc105", ",nodeadkeys",
                                 "grp:alt_shift_toggle", &error));
  g_assert_no_error(error);
  g_assert_true(rcl_xkb_validate("", "", "", "", &error));
  g_assert_no_error(error);
}

static void
test_invalid(void)
{
  const struct { const gchar *layout, *variant, *options; } cases[] = {
    { "us;echo", "", "" },
    { "us", "", "grp:alt_shift_toggle;echo" },
    { "localed_nonexistent_987654321", "", "" },
    { "us", "localed_nonexistent_987654321", "" },
    { "us,localed_nonexistent_987654321", "", "" },
  };
  g_autoptr(GError) error = NULL;
  for (guint i = 0; i < G_N_ELEMENTS(cases); i++)
  {
    g_assert_false(rcl_xkb_validate(cases[i].layout, "pc105",
                                    cases[i].variant, cases[i].options, &error));
    g_assert_error(error, G_DBUS_ERROR, G_DBUS_ERROR_INVALID_ARGS);
    g_clear_error(&error);
  }
}

static void
test_environment_names(void)
{
  g_autofree gchar *saved = g_strdup(g_getenv("XKB_DEFAULT_LAYOUT"));
  g_setenv("XKB_DEFAULT_LAYOUT", "localed_nonexistent_987654321", TRUE);
  g_assert_true(rcl_xkb_validate("", "", "", "", NULL));
  if (saved)
    g_setenv("XKB_DEFAULT_LAYOUT", saved, TRUE);
  else
    g_unsetenv("XKB_DEFAULT_LAYOUT");
}

int
main(int argc, char **argv)
{
  g_test_init(&argc, &argv, NULL);
  g_test_add_func("/xkb-validation/valid", test_valid);
  g_test_add_func("/xkb-validation/invalid", test_invalid);
  g_test_add_func("/xkb-validation/environment-names", test_environment_names);
  return g_test_run();
}
