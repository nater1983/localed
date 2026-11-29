/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once
#include <gio/gio.h>
G_BEGIN_DECLS

typedef enum {
  RCL_CONSOLE_SKIPPED,
  RCL_CONSOLE_APPLIED,
  RCL_CONSOLE_FAILED
} RclConsoleResult;

/* Apply an already committed keyboard configuration to the Linux VT.
 * Empty primary maps are explicit resets and do not load a map. */
RclConsoleResult rcl_console_apply(const gchar *keymap, const gchar *toggle,
                                   GError **error);
#ifdef RCL_CONSOLE_RUNTIME_TESTING
/* Unit tests use a fixture executable, never the host console. */
RclConsoleResult rcl_console_test_run(const gchar *program, const gchar *tty,
                                      gboolean utf8, const gchar *keymap,
                                      const gchar *toggle, guint timeout_ms,
                                      GError **error);
#endif
G_END_DECLS
