/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "rcl-xkb-validation.h"
#include "rcl-xkb-config.h"
#include <xkbcommon/xkbcommon.h>

gboolean
rcl_xkb_validate(const gchar *layout, const gchar *model,
                 const gchar *variant, const gchar *options,
                 GError **error)
{
  if (!rcl_xkb_value_is_valid(RCL_XKB_VALUE_LAYOUT, layout) ||
      !rcl_xkb_value_is_valid(RCL_XKB_VALUE_MODEL, model) ||
      !rcl_xkb_value_is_valid(RCL_XKB_VALUE_VARIANT, variant) ||
      !rcl_xkb_value_is_valid(RCL_XKB_VALUE_OPTIONS, options))
  {
    g_set_error_literal(error, G_DBUS_ERROR, G_DBUS_ERROR_INVALID_ARGS,
                        _("Invalid X11 keyboard configuration value"));
    return FALSE;
  }
  const struct xkb_rule_names names = {
    .rules = NULL,
    .model = *model ? model : NULL,
    .layout = *layout ? layout : NULL,
    .variant = *variant ? variant : NULL,
    .options = options,
  };
  struct xkb_context *ctx = xkb_context_new(XKB_CONTEXT_NO_ENVIRONMENT_NAMES);
  if (!ctx)
  {
    g_set_error_literal(error, G_DBUS_ERROR, G_DBUS_ERROR_FAILED,
                        _("Cannot create XKB validation context"));
    return FALSE;
  }
  struct xkb_keymap *keymap =
    xkb_keymap_new_from_names(ctx, &names, XKB_KEYMAP_COMPILE_NO_FLAGS);
  if (!keymap)
  {
    xkb_context_unref(ctx);
    g_set_error_literal(error, G_DBUS_ERROR, G_DBUS_ERROR_INVALID_ARGS,
                        _("Specified XKB keymap cannot be compiled"));
    return FALSE;
  }
  xkb_keymap_unref(keymap);
  xkb_context_unref(ctx);
  return TRUE;
}
