#pragma once

#include <glib.h>

/* Only serialized snapshot lines may use the original stdout pipe. */
void rcl_input_sources_write_snapshot(const gchar *snapshot);
