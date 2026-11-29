/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once
#include <glib.h>

#ifndef RCL_DEFAULTS_FILE
#define RCL_DEFAULTS_FILE "/etc/default/localed"
#endif
#define RCL_DEFAULT_IDLE_TIMEOUT 30u

/* Missing file/key selects the default. Invalid values report an error
 * and return the default. No shell expansion or execution. */
guint rcl_defaults_idle_timeout(const gchar *path, GError **error);
