/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef LOCALECTL_DBUS_H
#define LOCALECTL_DBUS_H

#include <gio/gio.h>

/* Connections and returned property dictionaries are owned by the caller. */
GDBusConnection *localectl_connect(GError **error);
GVariant *localectl_read_properties(GDBusConnection *connection, GError **error);
gboolean localectl_show_status(GDBusConnection *connection, GError **error);

gboolean localectl_set_locale(GDBusConnection *connection,
                              const gchar * const *locales,
                              gboolean update, gboolean interactive,
                              GError **error);
gboolean localectl_set_keymap(GDBusConnection *connection,
                              const gchar *keymap, const gchar *toggle,
                              gboolean convert, gboolean interactive,
                              GError **error);
gboolean localectl_set_x11_keymap(GDBusConnection *connection,
                                  const gchar *layout, const gchar *model,
                                  const gchar *variant, const gchar *options,
                                  gboolean convert, gboolean interactive,
                                  GError **error);

#endif
