/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef LOCALECTL_PAGER_H
#define LOCALECTL_PAGER_H

#include <gio/gio.h>

/* Pure policy helpers used by the pager and its tests. */
gboolean localectl_should_page(gboolean no_pager, gboolean terminal,
                               const gchar *term);
GStrv localectl_pager_environment(const gchar *term);
/* Print a NULL-terminated list; paging is restricted to terminal output. */
gboolean localectl_output_lines(const gchar * const *lines,
                                 gboolean no_pager, GError **error);

#endif
