/*
 * Copyright (C) 2026 Nathaniel Russell <naterussell83@gmail.com>
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * Generic entry point for the single localed input-sources helper process.
 * Desktop-specific readers are linked into this executable at build time.
 */

#include "config.h"

#include <glib.h>
#include <locale.h>
#include <stdio.h>
#include <unistd.h>
#include <fcntl.h>

#include "input-sources-protocol.h"

#if HAVE_GNOME_BACKEND
#include "gnome/gnome-input-sources-helper.h"
#elif HAVE_PLASMA6_BACKEND
#include "plasma6/plasma6-input-sources-helper.h"
#endif

/* Keep the original stdout exclusively for snapshots. Redirect ordinary
 * stdout (including GLib/GIO debug output) to stderr before backend startup. */
static FILE *snapshot_stream;

void
rcl_input_sources_write_snapshot(const gchar *snapshot)
{
  if (fprintf(snapshot_stream, "%s\n", snapshot) < 0 ||
      fflush(snapshot_stream) == EOF)
    g_printerr("%s\n", _("could not write input-sources snapshot"));
}

static gboolean
open_snapshot_stream(void)
{
  int fd = fcntl(STDOUT_FILENO, F_DUPFD_CLOEXEC, 3);

  if (fd < 0)
    return FALSE;
  snapshot_stream = fdopen(fd, "w");
  if (!snapshot_stream)
  {
    close(fd);
    return FALSE;
  }
  if (dup2(STDERR_FILENO, STDOUT_FILENO) < 0)
  {
    fclose(snapshot_stream);
    snapshot_stream = NULL;
    return FALSE;
  }
  return TRUE;
}

int
main(int argc, char **argv)
{
  int result;

  (void) argc;
  (void) argv;

  setlocale(LC_ALL, "");
  bindtextdomain(GETTEXT_PACKAGE, LOCALEDIR);
  bind_textdomain_codeset(GETTEXT_PACKAGE, "UTF-8");
  textdomain(GETTEXT_PACKAGE);

  if (!open_snapshot_stream())
  {
    g_printerr("%s\n", _("could not isolate input-sources snapshot stream"));
    return 1;
  }

#if HAVE_GNOME_BACKEND
  result = rcl_gnome_input_sources_helper_run();
#elif HAVE_PLASMA6_BACKEND
  result = rcl_plasma6_input_sources_helper_run();
#else
  g_printerr("%s\n", _("localed-input-sources-helper: no desktop input-source backend was selected"));
  result = 1;
#endif

  fclose(snapshot_stream);
  return result;
}
