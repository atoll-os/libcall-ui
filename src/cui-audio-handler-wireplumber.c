/*
 * Copyright (C) 2026 Bharadwaj Raju <bharadwaj.raju@machinesoul.in>
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 *
 * Author: Bharadwaj Raju <bharadwaj.raju@machinesoul.in>
 */

#include "cui-config.h"

#include "cui-audio-handler-wireplumber.h"
#include "cui-audio-handler.h"
#include "cui-enums.h"

#include <gio/gio.h>
#include <wireplumber-0.5/wp/wp.h>

struct _CuiAudioHandlerWireplumber
{
  GObject parent_instance;
};

typedef struct
{
  WpCore *wp_core;
  WpObjectManager *device_mgr;
  WpObjectManager *node_mgr;
  gboolean pending_speaker_switch;
  GCancellable *cancellable;
} CuiAudioHandlerWireplumberPrivate;

static void
cui_audio_handler_wireplumber_iface_init (CuiAudioHandlerInterface *iface);

G_DEFINE_TYPE_WITH_CODE (
    CuiAudioHandlerWireplumber, cui_audio_handler_wireplumber, G_TYPE_OBJECT,
    G_IMPLEMENT_INTERFACE (CUI_TYPE_AUDIO_HANDLER,
                           cui_audio_handler_wireplumber_iface_init)
        G_ADD_PRIVATE (CuiAudioHandlerWireplumber))

static void
on_mixer_api_loaded (GObject *source_object, GAsyncResult *res,
                     gpointer data)
{
  WpCore *core = WP_CORE (source_object);
  g_autoptr (GError) error = NULL;

  if (!wp_core_load_component_finish (core, res, &error)) {
    if (g_error_matches (error, G_IO_ERROR, G_IO_ERROR_CANCELLED)) {
      return;
    }
    g_warning ("Could not load mixer-api plugin for WirePlumber: %s",
               error->message);
  }
}

static void
on_default_nodes_api_loaded (GObject *source_object, GAsyncResult *res,
                             gpointer data)
{
  WpCore *core = WP_CORE (source_object);
  g_autoptr (GError) error = NULL;

  if (!wp_core_load_component_finish (core, res, &error)) {
    if (g_error_matches (error, G_IO_ERROR, G_IO_ERROR_CANCELLED)) {
      return;
    }
    g_warning ("Could not load default-nodes-api plugin for WirePlumber: %s",
               error->message);
  }
}

static gboolean
is_device_voice_call_capable (WpPipewireObject *device)
{
  g_autoptr (WpIterator) iter = NULL;
  g_auto (GValue) val = G_VALUE_INIT;

  iter = wp_pipewire_object_enum_params_sync (device, "EnumProfile", NULL);
  if (!iter) {
    return FALSE;
  }

  for (; wp_iterator_next (iter, &val); g_value_unset (&val)) {
    WpSpaPod *pod = g_value_get_boxed (&val);
    g_autoptr (WpSpaPodParser) parser = NULL;
    gint _index = 0;
    const char *name = NULL;

    parser = wp_spa_pod_parser_new_object (pod, NULL);
    if (wp_spa_pod_parser_get (parser, "index", "i", &_index, "name", "s",
                               &name, NULL)) {
      if (g_strstr_len (name, -1, "Voice Call") != NULL ||
          g_strstr_len (name, -1, "VoiceCall") != NULL) {
        return TRUE;
      }
    }
  }

  return FALSE;
}

static gboolean
set_node_as_default_sink (WpCore *core, const char *node_name)
{
  g_autoptr (WpPlugin) def_nodes_api = NULL;
  gboolean success = FALSE;

  if (!core) {
    return FALSE;
  }

  def_nodes_api = wp_plugin_find (core, "default-nodes-api");
  if (!def_nodes_api) {
    g_warning ("Could not load WirePlumber default nodes API");
    return FALSE;
  }

  g_signal_emit_by_name (def_nodes_api, "set-default-configured-node-name",
                         "Audio/Sink", node_name, &success);
  if (!success) {
    g_warning ("Could not set speaker node as default");
  }

  return success;
}

static inline gboolean
is_cancelled (CuiAudioHandlerWireplumberPrivate *priv)
{
  return priv->cancellable != NULL && g_cancellable_is_cancelled (priv->cancellable);
}

static gboolean
set_speaker_node_as_default (CuiAudioHandlerWireplumber *self,
                             WpPipewireObject *device)
{
  CuiAudioHandlerWireplumberPrivate *priv =
      cui_audio_handler_wireplumber_get_instance_private (self);
  g_autoptr (WpProperties) device_props = NULL;
  const char *device_id;
  g_autoptr (WpIterator) node_iter = NULL;
  g_auto (GValue) val = G_VALUE_INIT;
  gboolean found = FALSE;

  if (is_cancelled (priv) || !priv->wp_core || !priv->node_mgr) {
    return FALSE;
  }

  device_props = wp_pipewire_object_get_properties (device);
  device_id = wp_properties_get (device_props, "object.id");
  if (!device_id) {
    return FALSE;
  }

  node_iter = wp_object_manager_new_filtered_iterator (
      priv->node_mgr,
      WP_TYPE_NODE,
      WP_CONSTRAINT_TYPE_PW_PROPERTY, "device.id", "=s", device_id,
      WP_CONSTRAINT_TYPE_PW_PROPERTY, "media.class", "=s", "Audio/Sink",
      NULL);
  if (!node_iter) {
    return FALSE;
  }

  for (; wp_iterator_next (node_iter, &val); g_value_unset (&val)) {
    WpPipewireObject *node = g_value_get_object (&val);
    g_autoptr (WpProperties) props = wp_pipewire_object_get_properties (node);
    const char *node_name = wp_properties_get (props, "node.name");

    if (is_cancelled (priv)) {
      break;
    }

    if (node_name && g_strstr_len (node_name, -1, "Speaker") != NULL) {
      if (set_node_as_default_sink (priv->wp_core, node_name)) {
        found = TRUE;
      }
    }
  }

  return found;
}

static void
on_node_added (WpObjectManager *node_mgr,
               WpPipewireObject *node,
               gpointer data)
{
  CuiAudioHandlerWireplumber *self = CUI_AUDIO_HANDLER_WIREPLUMBER (data);
  CuiAudioHandlerWireplumberPrivate *priv =
      cui_audio_handler_wireplumber_get_instance_private (self);
  g_autoptr (WpProperties) props = NULL;
  const char *media_class;
  const char *node_name;
  const char *device_id;

  if (is_cancelled (priv) || !priv->pending_speaker_switch || !priv->wp_core) {
    return;
  }

  props = wp_pipewire_object_get_properties (node);
  if (!props) {
    return;
  }

  media_class = wp_properties_get (props, "media.class");
  if (g_strcmp0 (media_class, "Audio/Sink") != 0) {
    return;
  }

  node_name = wp_properties_get (props, "node.name");
  if (!node_name || g_strstr_len (node_name, -1, "Speaker") == NULL) {
    return;
  }

  device_id = wp_properties_get (props, "device.id");
  if (device_id && priv->device_mgr) {
    g_autoptr (WpPipewireObject) device = wp_object_manager_lookup (
        priv->device_mgr,
        WP_TYPE_DEVICE,
        WP_CONSTRAINT_TYPE_PW_PROPERTY, "object.id", "=s", device_id,
        NULL);
    if (device && !is_device_voice_call_capable (device)) {
      return;
    }
  }

  if (is_cancelled (priv)) {
    return;
  }

  if (set_node_as_default_sink (priv->wp_core, node_name)) {
    priv->pending_speaker_switch = FALSE;
  }
}

static void
cui_audio_handler_wireplumber_mute_mic (CuiAudioHandler *self,
                                        gboolean want_mute)
{
  CuiAudioHandlerWireplumberPrivate *priv;
  g_autoptr (WpPlugin) mixer = NULL;
  g_autoptr (WpIterator) dev_iter = NULL;
  g_auto (GValue) dev_val = G_VALUE_INIT;

  priv = cui_audio_handler_wireplumber_get_instance_private (
      CUI_AUDIO_HANDLER_WIREPLUMBER (self));

  if (is_cancelled (priv) || !priv->wp_core || !priv->device_mgr || !priv->node_mgr) {
    return;
  }

  mixer = wp_plugin_find (priv->wp_core, "mixer-api");
  if (!mixer) {
    g_warning ("Could not find mixer-api plugin for WirePlumber");
    return;
  }

  dev_iter = wp_object_manager_new_iterator (priv->device_mgr);
  if (!dev_iter) {
    return;
  }

  for (; wp_iterator_next (dev_iter, &dev_val); g_value_unset (&dev_val)) {
    WpPipewireObject *device = g_value_get_object (&dev_val);
    g_autoptr (WpProperties) dev_props = NULL;
    const char *device_id;
    g_autoptr (WpIterator) node_iter = NULL;
    g_auto (GValue) node_val = G_VALUE_INIT;

    if (is_cancelled (priv)) {
      break;
    }

    if (!is_device_voice_call_capable (device)) {
      continue;
    }

    dev_props = wp_pipewire_object_get_properties (device);
    device_id = wp_properties_get (dev_props, "object.id");
    if (!device_id) {
      continue;
    }

    node_iter = wp_object_manager_new_filtered_iterator (
        priv->node_mgr,
        WP_TYPE_NODE,
        WP_CONSTRAINT_TYPE_PW_PROPERTY, "device.id", "=s", device_id,
        WP_CONSTRAINT_TYPE_PW_PROPERTY, "media.class", "=s", "Audio/Source",
        NULL);
    if (!node_iter) {
      continue;
    }

    for (; wp_iterator_next (node_iter, &node_val); g_value_unset (&node_val)) {
      WpPipewireObject *node = g_value_get_object (&node_val);
      g_autoptr (WpProperties) props = wp_pipewire_object_get_properties (node);
      guint32 node_id = wp_proxy_get_bound_id (WP_PROXY (node));
      GVariantBuilder b;
      GVariant *volume_dict;
      gboolean success = FALSE;

      if (is_cancelled (priv)) {
        break;
      }

      g_variant_builder_init (&b, G_VARIANT_TYPE_VARDICT);
      g_variant_builder_add (&b, "{sv}", "mute",
                             g_variant_new_boolean (want_mute));
      volume_dict = g_variant_builder_end (&b);

      g_signal_emit_by_name (mixer, "set-volume", node_id, volume_dict, &success);
      if (!success) {
        g_warning ("Could not mute source %s\n",
                   wp_properties_get (props, "node.name"));
      }
    }
  }
}

static void
cui_audio_handler_wireplumber_enable_speaker (CuiAudioHandler *self,
                                              gboolean want_speaker)
{
  CuiAudioHandlerWireplumberPrivate *priv;
  g_autoptr (WpIterator) dev_iter = NULL;
  g_auto (GValue) val = G_VALUE_INIT;

  priv = cui_audio_handler_wireplumber_get_instance_private (
      CUI_AUDIO_HANDLER_WIREPLUMBER (self));

  if (is_cancelled (priv)) {
    return;
  }

  priv->pending_speaker_switch = want_speaker;

  if (!priv->wp_core || !priv->device_mgr) {
    return;
  }

  dev_iter = wp_object_manager_new_iterator (priv->device_mgr);
  if (!dev_iter) {
    return;
  }

  for (; wp_iterator_next (dev_iter, &val); g_value_unset (&val)) {
    WpPipewireObject *device = g_value_get_object (&val);
    g_autoptr (WpIterator) profiles_iter = NULL;
    g_auto (GValue) profile_val = G_VALUE_INIT;

    if (is_cancelled (priv)) {
      break;
    }

    profiles_iter =
        wp_pipewire_object_enum_params_sync (device, "EnumProfile", NULL);
    if (!profiles_iter) {
      continue;
    }

    for (; wp_iterator_next (profiles_iter, &profile_val);
         g_value_unset (&profile_val)) {
      WpSpaPod *pod = g_value_get_boxed (&profile_val);
      g_autoptr (WpSpaPodParser) parser = NULL;
      gint index = 0;
      const char *name = NULL;

      if (is_cancelled (priv)) {
        break;
      }

      parser = wp_spa_pod_parser_new_object (pod, NULL);
      if (!wp_spa_pod_parser_get (parser, "index", "i", &index, "name", "s",
                                  &name, NULL)) {
        continue;
      }

      if (g_strstr_len (name, -1, "Voice Call") == NULL &&
          g_strstr_len (name, -1, "VoiceCall") == NULL) {
        continue;
      }

      if ((g_strstr_len (name, -1, "Speaker") != NULL && want_speaker) ||
          (g_strstr_len (name, -1, "Earpiece") != NULL && !want_speaker)) {
        wp_pipewire_object_set_param (
            device, "Profile", 0,
            wp_spa_pod_new_object ("Spa:Pod:Object:Param:Profile", "Profile",
                                   "index", "i", index, "save", "b", FALSE,
                                   NULL));
      }
    }

    if (want_speaker && !is_cancelled (priv)) {
      if (set_speaker_node_as_default (CUI_AUDIO_HANDLER_WIREPLUMBER (self),
                                       device)) {
        priv->pending_speaker_switch = FALSE;
      }
    }
  }
}

static void
cui_audio_handler_wireplumber_enable_call_mode (CuiAudioHandler *self,
                                                gboolean want_call_mode)
{
  /* no-op: WirePlumber handles this automatically */
}

static void
cui_audio_handler_wireplumber_iface_init (CuiAudioHandlerInterface *iface)
{
  iface->mute_mic = cui_audio_handler_wireplumber_mute_mic;
  iface->enable_speaker = cui_audio_handler_wireplumber_enable_speaker;
  iface->enable_call_mode = cui_audio_handler_wireplumber_enable_call_mode;
}

static void
cui_audio_handler_wireplumber_dispose (GObject *object)
{
  CuiAudioHandlerWireplumber *self = CUI_AUDIO_HANDLER_WIREPLUMBER (object);
  CuiAudioHandlerWireplumberPrivate *priv =
      cui_audio_handler_wireplumber_get_instance_private (self);

  if (priv->cancellable) {
    g_cancellable_cancel (priv->cancellable);
  }

  priv->pending_speaker_switch = FALSE;

  g_clear_object (&priv->device_mgr);
  g_clear_object (&priv->node_mgr);

  if (priv->wp_core) {
    if (wp_core_is_connected (priv->wp_core)) {
      wp_core_disconnect (priv->wp_core);
    }
    g_clear_object (&priv->wp_core);
  }

  G_OBJECT_CLASS (cui_audio_handler_wireplumber_parent_class)->dispose (object);
}

static void
cui_audio_handler_wireplumber_finalize (GObject *object)
{
  CuiAudioHandlerWireplumber *self = CUI_AUDIO_HANDLER_WIREPLUMBER (object);
  CuiAudioHandlerWireplumberPrivate *priv =
      cui_audio_handler_wireplumber_get_instance_private (self);

  g_clear_object (&priv->cancellable);

  G_OBJECT_CLASS (cui_audio_handler_wireplumber_parent_class)->finalize (object);
}

static void
cui_audio_handler_wireplumber_class_init (
    CuiAudioHandlerWireplumberClass *klass)
{
  GObjectClass *object_class = G_OBJECT_CLASS (klass);

  object_class->dispose = cui_audio_handler_wireplumber_dispose;
  object_class->finalize = cui_audio_handler_wireplumber_finalize;

  // we shouldn't have WP_INIT_SET_GLIB_LOG as it would interfere with
  // consuming applications which set their own GLib log handlers
  // (eg GNOME Calls)
  wp_init (WP_INIT_PIPEWIRE | WP_INIT_SPA_TYPES | WP_INIT_SET_PW_LOG);
}

static void
cui_audio_handler_wireplumber_init (CuiAudioHandlerWireplumber *self)
{
  CuiAudioHandlerWireplumberPrivate *priv;

  priv = cui_audio_handler_wireplumber_get_instance_private (self);
  priv->cancellable = g_cancellable_new ();
  priv->wp_core = wp_core_new (NULL, NULL, NULL);
  wp_core_connect (priv->wp_core);

  g_info ("Connected to WirePlumber");

  wp_core_load_component (priv->wp_core, "libwireplumber-module-mixer-api",
                          "module", NULL, "mixer-api", priv->cancellable,
                          (GAsyncReadyCallback) on_mixer_api_loaded, NULL);
  wp_core_load_component (
      priv->wp_core, "libwireplumber-module-default-nodes-api", "module", NULL,
      "default-nodes-api", priv->cancellable,
      (GAsyncReadyCallback) on_default_nodes_api_loaded, NULL);

  priv->device_mgr = wp_object_manager_new ();
  wp_object_manager_add_interest (priv->device_mgr, WP_TYPE_DEVICE, NULL);
  wp_object_manager_request_object_features (priv->device_mgr, WP_TYPE_DEVICE,
                                             WP_OBJECT_FEATURES_ALL);
  wp_core_install_object_manager (priv->wp_core, priv->device_mgr);

  priv->node_mgr = wp_object_manager_new ();
  wp_object_manager_add_interest (priv->node_mgr, WP_TYPE_NODE, NULL);
  wp_object_manager_request_object_features (priv->node_mgr, WP_TYPE_NODE,
                                             WP_OBJECT_FEATURES_ALL);
  g_signal_connect_object (priv->node_mgr, "object-added",
                           G_CALLBACK (on_node_added), self, 0);
  wp_core_install_object_manager (priv->wp_core, priv->node_mgr);
}

CuiAudioHandlerWireplumber *
cui_audio_handler_wireplumber_new (void)
{
  return g_object_new (CUI_TYPE_AUDIO_HANDLER_WIREPLUMBER, NULL);
}
