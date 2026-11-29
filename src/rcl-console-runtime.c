/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "config.h"
#include "rcl-console-runtime.h"
#include "rcl-keymap-validation.h"
#include <errno.h>
#include <fcntl.h>
#include <linux/kd.h>
#include <sys/ioctl.h>
#include <unistd.h>

#define LOADKEYS "/usr/bin/loadkeys"
#define CONSOLE "/dev/tty0"
#define LOADKEYS_TIMEOUT_MS 5000

typedef struct {
  GMainLoop *loop;
  GSubprocess *child;
  gboolean timed_out;
  gboolean success;
  GError *error;
} RunState;

static void
on_wait(GObject *source, GAsyncResult *result, gpointer data)
{
  RunState *state = data;
  state->success = g_subprocess_wait_check_finish(G_SUBPROCESS(source),
                                                 result, &state->error);
  g_main_loop_quit(state->loop);
}

static gboolean
on_timeout(gpointer data)
{
  RunState *state = data;
  state->timed_out = TRUE;
  g_subprocess_force_exit(state->child);
  return G_SOURCE_REMOVE;
}

/* A private context prevents re-entering the daemon's D-Bus handlers while
 * the committed console change is being applied. Reap even on timeout. */
static RclConsoleResult
run_loadkeys(const gchar *program, const gchar *tty, gboolean utf8,
             const gchar *keymap, const gchar *toggle, guint timeout_ms,
             GError **error)
{
  if (!keymap || !*keymap)
    return RCL_CONSOLE_SKIPPED;
  if (!rcl_keymap_name_is_valid(keymap) ||
      (toggle && *toggle && !rcl_keymap_name_is_valid(toggle)))
  {
    g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
                        "Invalid console keymap for runtime application");
    return RCL_CONSOLE_FAILED;
  }

  const gchar *argv[9];
  guint i = 0;
  argv[i++] = program;
  argv[i++] = "-q";
  argv[i++] = "-C";
  argv[i++] = tty;
  if (utf8)
    argv[i++] = "-u";
  argv[i++] = keymap;
  if (toggle && *toggle)
    argv[i++] = toggle;
  argv[i] = NULL;

  gchar *env[] = { "PATH=/usr/bin:/bin", "LANG=C", NULL };
  g_autoptr(GSubprocessLauncher) launcher =
    g_subprocess_launcher_new(G_SUBPROCESS_FLAGS_STDOUT_SILENCE);
  g_subprocess_launcher_set_environ(launcher, env);
  /* Never inherit an arbitrary working directory for loadkeys lookup. */
  g_subprocess_launcher_set_cwd(launcher, "/");
  g_autoptr(GSubprocess) child = g_subprocess_launcher_spawnv(launcher, argv, error);
  if (!child)
    return RCL_CONSOLE_FAILED;

  g_autoptr(GMainContext) context = g_main_context_new();
  g_autoptr(GMainLoop) loop = g_main_loop_new(context, FALSE);
  RunState state = { .loop = loop, .child = child };
  GSource *timeout = g_timeout_source_new(timeout_ms);
  g_source_set_callback(timeout, on_timeout, &state, NULL);
  g_source_attach(timeout, context);
  g_main_context_push_thread_default(context);
  g_subprocess_wait_check_async(child, NULL, on_wait, &state);
  g_main_loop_run(loop);
  g_main_context_pop_thread_default(context);
  g_source_destroy(timeout);
  g_source_unref(timeout);
  if (state.timed_out)
  {
    g_clear_error(&state.error);
    g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_TIMED_OUT,
                        "loadkeys timed out");
    return RCL_CONSOLE_FAILED;
  }
  if (!state.success)
  {
    g_propagate_error(error, state.error);
    return RCL_CONSOLE_FAILED;
  }
  return RCL_CONSOLE_APPLIED;
}

RclConsoleResult
rcl_console_apply(const gchar *keymap, const gchar *toggle, GError **error)
{
  if (!RCL_CONSOLE_RUNTIME_ENABLED || !keymap || !*keymap)
    return RCL_CONSOLE_SKIPPED;

  /* Do not run loadkeys against a PTY, serial terminal or absent VT. */
  int fd = open(CONSOLE, O_RDONLY | O_NONBLOCK | O_NOCTTY | O_CLOEXEC);
  if (fd < 0)
  {
    int saved = errno;
    if (saved == ENOENT || saved == ENODEV || saved == ENXIO || saved == ENOTTY)
      return RCL_CONSOLE_SKIPPED;
    g_set_error(error, G_IO_ERROR, g_io_error_from_errno(saved),
                "Cannot open %s: %s", CONSOLE, g_strerror(saved));
    return RCL_CONSOLE_FAILED;
  }
  unsigned char type;
  int mode;
  if (ioctl(fd, KDGKBTYPE, &type) < 0 || ioctl(fd, KDGKBMODE, &mode) < 0)
  {
    int saved = errno;
    close(fd);
    if (saved == ENOTTY || saved == EINVAL || saved == ENODEV)
      return RCL_CONSOLE_SKIPPED;
    g_set_error(error, G_IO_ERROR, g_io_error_from_errno(saved),
                "Cannot inspect %s: %s", CONSOLE, g_strerror(saved));
    return RCL_CONSOLE_FAILED;
  }
  close(fd);
  return run_loadkeys(LOADKEYS, CONSOLE, mode == K_UNICODE, keymap, toggle,
                      LOADKEYS_TIMEOUT_MS, error);
}

#ifdef RCL_CONSOLE_RUNTIME_TESTING
RclConsoleResult
rcl_console_test_run(const gchar *program, const gchar *tty, gboolean utf8,
                     const gchar *keymap, const gchar *toggle, guint timeout_ms,
                     GError **error)
{
  return run_loadkeys(program, tty, utf8, keymap, toggle, timeout_ms, error);
}
#endif
