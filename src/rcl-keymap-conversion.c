/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Matching policy adapted from systemd v262 src/shared/vconsole-util.c. */
#include "rcl-keymap-conversion.h"
#include "rcl-keymap-validation.h"
#include "rcl-xkb-validation.h"
#include <string.h>

#define DEFAULT_OPTIONS "terminate:ctrl_alt_bksp"

static const gchar *
undash(const gchar *s)
{
  return g_strcmp0(s, "-") == 0 ? "" : s;
}

/* The shipped table contains whitespace-separated literal fields, with
 * optional language tags after the five conversion columns. */
static GPtrArray *
read_mapping(const gchar *path)
{
  GPtrArray *rows = g_ptr_array_new_with_free_func((GDestroyNotify)g_strfreev);
  g_autofree gchar *contents = NULL;
  if (!g_file_get_contents(path, &contents, NULL, NULL))
    return rows;
  g_auto(GStrv) lines = g_strsplit(contents, "\n", -1);
  for (guint i = 0; lines[i]; i++)
  {
    gchar *line = g_strstrip(lines[i]);
    if (!*line || *line == '#')
      continue;
    g_auto(GStrv) words = g_strsplit_set(line, " \t\r", -1);
    GPtrArray *fields = g_ptr_array_new_with_free_func(g_free);
    for (guint j = 0; words[j]; j++)
      if (*words[j])
        g_ptr_array_add(fields, g_strdup(words[j]));
    if (fields->len >= 5 &&
        rcl_keymap_name_is_valid(g_ptr_array_index(fields, 0)))
    {
      g_ptr_array_add(fields, NULL);
      g_ptr_array_add(rows, g_ptr_array_free(fields, FALSE));
    }
    else
      g_ptr_array_unref(fields);
  }
  return rows;
}

static gchar *
converted(const gchar *layout, const gchar *variant, const gchar *const *dirs)
{
  if (!layout || !*layout)
    return NULL;
  g_autofree gchar *name = variant && *variant
    ? g_strconcat(layout, "-", variant, NULL) : g_strdup(layout);
  return rcl_keymap_is_converted(name, dirs) ? g_steal_pointer(&name) : NULL;
}

static gboolean
set_x11(const gchar *l, const gchar *m, const gchar *v, const gchar *o,
        gchar **layout, gchar **model, gchar **variant, gchar **options)
{
  if (!*l || !rcl_xkb_validate(l, m, v, o, NULL))
    return FALSE;
  *layout = g_strdup(l);
  *model = g_strdup(m);
  *variant = g_strdup(v);
  *options = g_strdup(o);
  return TRUE;
}

gboolean
rcl_keymap_to_x11(const gchar *map_path, const gchar *const *dirs,
                  const gchar *keymap, gchar **layout, gchar **model,
                  gchar **variant, gchar **options)
{
  *layout = *model = *variant = *options = NULL;
  if (!rcl_keymap_is_installed(keymap, dirs))
    return FALSE;
  g_autoptr(GPtrArray) rows = read_mapping(map_path);
  for (guint i = 0; i < rows->len; i++)
  {
    gchar **a = g_ptr_array_index(rows, i);
    if (g_str_equal(keymap, a[0]) &&
        set_x11(undash(a[1]), undash(a[2]), undash(a[3]), undash(a[4]),
                layout, model, variant, options))
      return TRUE;
  }

  /* An installed generated map can be decoded as layout[-variant].
   * Upstream falls back to the layout alone if necessary. */
  g_autofree gchar *l = g_strdup(keymap);
  gchar *v = strchr(l, '-');
  if (v)
    *v++ = '\0';
  g_autofree gchar *match = converted(l, v, dirs);
  if (!match && v)
  {
    v = NULL;
    match = converted(l, NULL, dirs);
  }
  return match && set_x11(l, "microsoftpro", v ? v : "", DEFAULT_OPTIONS,
                          layout, model, variant, options);
}

static gboolean
starts_layout(const gchar *s, const gchar *prefix)
{
  gsize n = strlen(prefix);
  return n > 0 && g_str_has_prefix(s, prefix) && (s[n] == '\0' || s[n] == ',');
}

static guint
layout_score(const gchar *layout, const gchar *candidate)
{
  if (g_str_equal(layout, candidate))
    return 10;
  g_auto(GStrv) parts = g_strsplit(candidate, ",", -1);
  guint n = g_strv_length(parts);
  for (guint i = 0; i < n / 2; i++)
  {
    gchar *tmp = parts[i];
    parts[i] = parts[n-i-1];
    parts[n-i-1] = tmp;
  }
  g_autofree gchar *reversed = g_strjoinv(",", parts);
  if (g_str_equal(layout, reversed))
    return 9;
  if (starts_layout(layout, candidate))
    return 5;
  g_autofree gchar *first = g_strndup(candidate, strcspn(candidate, ","));
  return starts_layout(layout, first) ? 1 : 0;
}

gchar *
rcl_x11_to_keymap(const gchar *map_path, const gchar *const *dirs,
                  const gchar *layout, const gchar *model,
                  const gchar *variant, const gchar *options)
{
  if (!layout || !*layout || !rcl_xkb_validate(layout, model, variant, options, NULL))
    return NULL;
  gchar *best = converted(layout, variant, dirs);
  if (best)
    return best;
  g_autoptr(GPtrArray) rows = read_mapping(map_path);
  guint score = 0;
  for (guint i = 0; i < rows->len; i++)
  {
    gchar **a = g_ptr_array_index(rows, i);
    guint s = layout_score(layout, undash(a[1]));
    if (!s)
      continue;
    if (!*model || g_str_equal(model, undash(a[2])))
    {
      s++;
      if (g_str_equal(variant, undash(a[3])) ||
          (!*undash(a[3]) && strspn(variant, ",") == strlen(variant)))
      {
        s++;
        if (g_str_equal(options, undash(a[4])))
          s++;
      }
    }
    /* Unlike upstream, never let an uninstalled legacy map win. */
    if (s > score && rcl_keymap_is_installed(a[0], dirs))
    {
      g_free(best);
      best = g_strdup(a[0]);
      score = s;
    }
  }
  if (score < 9)
  {
    g_autofree gchar *l = g_strndup(layout, strcspn(layout, ","));
    g_autofree gchar *v = g_strndup(variant, strcspn(variant, ","));
    gchar *first = converted(l, v, dirs);
    if (first)
    {
      g_free(best);
      best = first;
    }
  }
  if (!best && *variant)
    best = converted(layout, NULL, dirs);
  return best;
}
