#include <glib.h>
#include <stdio.h>

#include "input-sources-protocol.h"
#include "gnome/gnome-input-sources-helper.h"
#include "plasma6/plasma6-input-sources-helper.h"

static int
emit_test_output(void)
{
  g_debug("legacy debug diagnostic");
  g_log_structured("localed-test", G_LOG_LEVEL_MESSAGE,
                   "MESSAGE", "structured diagnostic");
  g_print("ordinary GLib stdout\n");
  puts("ordinary stdio stdout");
  rcl_input_sources_write_snapshot("(['us'], [''], @as [], 'us', '')");
  return 0;
}

int
rcl_gnome_input_sources_helper_run(void)
{
  return emit_test_output();
}

int
rcl_plasma6_input_sources_helper_run(void)
{
  return emit_test_output();
}
