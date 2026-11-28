/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once
#include <gio/gio.h>
G_BEGIN_DECLS
/* Validate syntax and compile against installed XKB rules. */
gboolean rcl_xkb_validate(const gchar *layout, const gchar *model,
                          const gchar *variant, const gchar *options,
                          GError **error);
G_END_DECLS
