/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef LOCALECTL_XKB_H
#define LOCALECTL_XKB_H

#include <gio/gio.h>

typedef enum {
    LOCALECTL_XKB_MODELS,
    LOCALECTL_XKB_LAYOUTS,
    LOCALECTL_XKB_VARIANTS,
    LOCALECTL_XKB_OPTIONS
} LocalectlXkbSection;

gboolean localectl_check_xkb_args(gint argc, const gchar * const *argv,
                                  GError **error);
/* Return four owned fields; omitted fields are copied from the snapshot. */
GStrv localectl_resolve_xkb(gint argc, const gchar * const *argv,
                            GVariant *properties, GError **error);
GStrv localectl_parse_xkb_list(const gchar *contents, LocalectlXkbSection section,
                               const gchar *layout, const gchar *filter);
gboolean localectl_list_xkb(LocalectlXkbSection section, const gchar *layout,
                             const gchar *filter, GError **error);

#endif
