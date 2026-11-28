/*
 * Copyright (C) 2026 Nathaniel Russell <naterussell83@gmail.com>
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

int rcl_plasma6_input_sources_helper_run(void);

#ifdef RCL_BACKEND_TESTING
#include <glib.h>
gboolean rcl_plasma6_helper_test_snapshot_changed(GVariant **previous,
                                                 GVariant *snapshot);
#endif
