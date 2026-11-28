/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once
#include <glib.h>
G_BEGIN_DECLS

/* Outputs are newly allocated on success, NULL on failure. NULL dirs uses
 * the standard keymap directories. The caller supplies a trusted map path. */
gboolean rcl_keymap_to_x11(const gchar *map_path, const gchar *const *dirs,
                          const gchar *keymap, gchar **layout, gchar **model,
                          gchar **variant, gchar **options);
gchar *rcl_x11_to_keymap(const gchar *map_path, const gchar *const *dirs,
                        const gchar *layout, const gchar *model,
                        const gchar *variant, const gchar *options);
G_END_DECLS
