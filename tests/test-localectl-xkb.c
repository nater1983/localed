/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "localectl-xkb.h"

static void
test_resolve(void)
{
    GVariantBuilder builder;
    g_variant_builder_init(&builder, G_VARIANT_TYPE_VARDICT);
    g_variant_builder_add(&builder, "{sv}", "X11Model", g_variant_new_string("pc105"));
    g_variant_builder_add(&builder, "{sv}", "X11Variant", g_variant_new_string(",dvorak"));
    g_variant_builder_add(&builder, "{sv}", "X11Options", g_variant_new_string("grp:alt_shift_toggle"));
    g_autoptr(GVariant) snapshot = g_variant_ref_sink(g_variant_builder_end(&builder));
    g_autoptr(GError) error = NULL;
    const gchar *partial[] = {"us,es", NULL};
    g_auto(GStrv) fields = localectl_resolve_xkb(1, partial, snapshot, &error);
    g_assert_no_error(error);
    g_assert_nonnull(fields);
    g_assert_cmpstr(fields[0], ==, "us,es");
    g_assert_cmpstr(fields[1], ==, "pc105");
    g_assert_cmpstr(fields[2], ==, ",dvorak");
    g_assert_cmpstr(fields[3], ==, "grp:alt_shift_toggle");

    const gchar *clear[] = {"us", "", "", "", NULL};
    g_auto(GStrv) cleared = localectl_resolve_xkb(4, clear, NULL, &error);
    g_assert_no_error(error);
    g_assert_nonnull(cleared);
    for (guint i = 1; i < 4; i++)
        g_assert_cmpstr(cleared[i], ==, "");

    const gchar *invalid[] = {"us,,es", NULL};
    g_assert_false(localectl_check_xkb_args(1, invalid, &error));
    g_assert_error(error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT);
    g_clear_error(&error);
    g_assert_false(localectl_check_xkb_args(0, NULL, &error));
    g_assert_error(error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT);
    g_clear_error(&error);

    g_auto(GStrv) missing = localectl_resolve_xkb(1, partial, NULL, &error);
    g_assert_null(missing);
    g_assert_error(error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA);
}

static void
test_list(void)
{
    const gchar *fixture =
        "! model\n  pc105  Generic\n  pc104  Generic\n"
        "! layout\n  us English\n  es Spanish\n"
        "! variant\n  dvorak us: Dvorak\n  dvorak es: Dvorak\n"
        "  intl us: International\n  nodeadkeys es: No dead keys\n"
        "! option\n  grp Group\n  grp:alt_shift_toggle Toggle\n"
        "  compose:ralt Compose\n";
    g_auto(GStrv) models = localectl_parse_xkb_list(fixture, LOCALECTL_XKB_MODELS, NULL, NULL);
    g_assert_cmpuint(g_strv_length(models), ==, 2);
    g_assert_cmpstr(models[0], ==, "pc104");
    g_auto(GStrv) layouts = localectl_parse_xkb_list(fixture, LOCALECTL_XKB_LAYOUTS, NULL, NULL);
    g_assert_cmpuint(g_strv_length(layouts), ==, 2);
    g_assert_cmpstr(layouts[0], ==, "es");
    g_auto(GStrv) variants = localectl_parse_xkb_list(fixture, LOCALECTL_XKB_VARIANTS, NULL, NULL);
    g_assert_cmpuint(g_strv_length(variants), ==, 3);
    g_auto(GStrv) us = localectl_parse_xkb_list(fixture, LOCALECTL_XKB_VARIANTS, "us", "INT");
    g_assert_cmpuint(g_strv_length(us), ==, 1);
    g_assert_cmpstr(us[0], ==, "intl");
    g_auto(GStrv) options = localectl_parse_xkb_list(fixture, LOCALECTL_XKB_OPTIONS, NULL, "grp");
    g_assert_cmpuint(g_strv_length(options), ==, 2);
    g_assert_cmpstr(options[1], ==, "grp:alt_shift_toggle");
    g_auto(GStrv) literal = localectl_parse_xkb_list(fixture, LOCALECTL_XKB_OPTIONS, NULL, "[");
    g_assert_null(literal[0]);
}

int
main(int argc, char **argv)
{
    g_test_init(&argc, &argv, NULL);
    g_test_add_func("/localectl/xkb/resolve", test_resolve);
    g_test_add_func("/localectl/xkb/list", test_list);
    return g_test_run();
}
