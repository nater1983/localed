/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "rcl-defaults.h"
#include <string.h>

guint
rcl_defaults_idle_timeout(const gchar *path, GError **error)
{
  g_autofree gchar *contents = NULL;
  gsize length = 0;
  g_autoptr(GError) local_error = NULL;
  if (!g_file_get_contents(path, &contents, &length, &local_error))
  {
    if (!g_error_matches(local_error, G_FILE_ERROR, G_FILE_ERROR_NOENT))
      g_propagate_error(error, g_steal_pointer(&local_error));
    return RCL_DEFAULT_IDLE_TIMEOUT;
  }
  if (memchr(contents, '\0', length))
  {
    g_set_error(error, G_KEY_FILE_ERROR, G_KEY_FILE_ERROR_INVALID_VALUE,
                "Embedded NUL in %s", path);
    return RCL_DEFAULT_IDLE_TIMEOUT;
  }

  g_auto(GStrv) lines = g_strsplit(contents, "\n", -1);
  guint timeout = RCL_DEFAULT_IDLE_TIMEOUT;
  gboolean seen = FALSE;
  for (guint i = 0; lines[i]; i++)
  {
    gchar *line = g_strstrip(lines[i]);
    if (!*line || *line == '#')
      continue;
    gchar *eq = strchr(line, '=');
    if (!eq)
    {
      if (g_str_equal(line, "IDLE_TIMEOUT"))
        goto invalid_value;
      continue;
    }
    *eq++ = '\0';
    if (!g_str_equal(g_strstrip(line), "IDLE_TIMEOUT"))
      continue;
    if (seen)
      goto invalid_value;
    seen = TRUE;

    gchar *comment = strchr(eq, '#');
    if (comment)
      *comment = '\0';
    gchar *value = g_strstrip(eq);
    gsize n = strlen(value);
    if (n >= 2 && (*value == '"' || *value == '\'') && value[n-1] == *value)
    {
      value[n-1] = '\0';
      value++;
    }
    if (!*value || strspn(value, "0123456789") != strlen(value))
      goto invalid_value;
    guint64 parsed;
    if (!g_ascii_string_to_unsigned(value, 10, 0, G_MAXUINT, &parsed, NULL))
      goto invalid_value;
    timeout = (guint)parsed;
  }
  return timeout;

invalid_value:
  g_set_error(error, G_KEY_FILE_ERROR, G_KEY_FILE_ERROR_INVALID_VALUE,
              "Invalid or duplicate IDLE_TIMEOUT in %s", path);
  return RCL_DEFAULT_IDLE_TIMEOUT;
}
