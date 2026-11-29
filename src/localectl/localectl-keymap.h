/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef LOCALECTL_KEYMAP_H
#define LOCALECTL_KEYMAP_H

#include <gio/gio.h>

/* Empty strings are explicit resets; omitted toggle clears it. */
gboolean localectl_parse_keymap(gint argc, const gchar * const *argv,
                                const gchar **keymap, const gchar **toggle,
                                GError **error);
/* NULL directories selects the daemon's standard keymap locations. */
GStrv localectl_collect_keymaps(const gchar * const *directories,
                                const gchar *filter, GError **error);
gboolean localectl_list_keymaps(const gchar *filter, GError **error);

#endif
