/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef LOCALECTL_LOCALE_H
#define LOCALECTL_LOCALE_H

#include <gio/gio.h>

/* Return a newly allocated NULL-terminated assignment vector.
 * The daemon remains responsible for authoritative validation. */
GStrv localectl_parse_locale(gint argc, const gchar * const *argv,
                             gboolean unset, gboolean *update,
                             GError **error);
gboolean localectl_list_locales(const gchar *filter, GError **error);

#endif
