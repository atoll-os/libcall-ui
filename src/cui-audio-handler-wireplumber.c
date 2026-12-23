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
#include "cui-audio-profile-pod.h"
#include "cui-audio-routing.h"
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
  /* the device list is known, profiles can be read and set */
  gboolean devices_ready;
  /* the node list is known and the mixer plugin is loaded: sources can be muted */
  gboolean nodes_ready;
  gboolean mixer_ready;
  /* the speaker was asked for before the device list was known */
  gboolean pending_speaker_switch;
  gboolean pending_want_speaker;
  /* the loudspeaker is on in this call, by this handler */
  gboolean speaker_on;
  /* the microphone is muted in this call, by this handler */
  gboolean mic_muted;
  /* the default sink as it was before the loudspeaker took it */
  gboolean default_sink_saved;
  char *saved_default_sink;
  /* the loudspeaker's sink this handler made the default one */
  char *own_default_sink;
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
replay_mic_mute (CuiAudioHandlerWireplumber *self);

static void
on_mixer_api_loaded (GObject *source_object, GAsyncResult *res,
                     gpointer data)
{
  WpCore *core = WP_CORE (source_object);
  /* the reference taken for this call */
  g_autoptr (CuiAudioHandlerWireplumber) self = data;
  CuiAudioHandlerWireplumberPrivate *priv =
      cui_audio_handler_wireplumber_get_instance_private (self);
  g_autoptr (GError) error = NULL;

  if (!wp_core_load_component_finish (core, res, &error)) {
    if (g_error_matches (error, G_IO_ERROR, G_IO_ERROR_CANCELLED))
      return;
    g_warning ("Could not load mixer-api plugin for WirePlumber: %s",
               error->message);
    return;
  }

  if (priv->cancellable == NULL || g_cancellable_is_cancelled (priv->cancellable))
    return;

  priv->mixer_ready = TRUE;
  replay_mic_mute (self);
}

static void
on_default_nodes_api_loaded (GObject *source_object, GAsyncResult *res,
                             gpointer data)
{
  WpCore *core = WP_CORE (source_object);
  g_autoptr (GError) error = NULL;

  if (!wp_core_load_component_finish (core, res, &error)) {
    if (g_error_matches (error, G_IO_ERROR, G_IO_ERROR_CANCELLED))
      return;
    g_warning ("Could not load default-nodes-api plugin for WirePlumber: %s",
               error->message);
  }
}

#define RESTORE_PROFILE_KEY "cui-restore-profile"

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
      if (cui_audio_profile_is_voice_call (name))
        return TRUE;
    }
  }

  return FALSE;
}

/*
 * The profiles of @device as the routing choice wants them. The names are
 * owned by @names, which has to stay alive as long as the array is used.
 */
static GArray *
get_profiles (WpPipewireObject *device, GPtrArray **names)
{
  g_autoptr (WpIterator) iter = NULL;
  g_auto (GValue) val = G_VALUE_INIT;
  GArray *profiles = g_array_new (FALSE, FALSE, sizeof (CuiAudioProfile));

  *names = g_ptr_array_new_with_free_func (g_free);

  iter = wp_pipewire_object_enum_params_sync (device, "EnumProfile", NULL);
  if (!iter)
    return profiles;

  for (; wp_iterator_next (iter, &val); g_value_unset (&val)) {
    CuiAudioProfile profile;
    char *name = NULL;

    if (!cui_audio_profile_from_pod (g_value_get_boxed (&val), &profile, &name))
      continue;

    /* the array owns the name now */
    g_ptr_array_add (*names, name);
    g_array_append_val (profiles, profile);
  }

  return profiles;
}

/* The index of the profile that is active on @device, or -1 */
static gint
get_current_profile (WpPipewireObject *device)
{
  g_autoptr (WpIterator) iter = NULL;
  g_auto (GValue) val = G_VALUE_INIT;

  iter = wp_pipewire_object_enum_params_sync (device, "Profile", NULL);
  if (!iter)
    return -1;

  if (wp_iterator_next (iter, &val)) {
    WpSpaPod *pod = g_value_get_boxed (&val);
    g_autoptr (WpSpaPodParser) parser = NULL;
    gint index = -1;

    parser = wp_spa_pod_parser_new_object (pod, NULL);
    if (wp_spa_pod_parser_get (parser, "index", "i", &index, NULL))
      return index;
  }

  return -1;
}

/* Whether the active profile of @device is the loudspeaker of a call */
static gboolean
device_is_on_speaker (WpPipewireObject *device)
{
  g_autoptr (GPtrArray) names = NULL;
  g_autoptr (GArray) profiles = get_profiles (device, &names);
  gint current = get_current_profile (device);
  guint i;

  for (i = 0; i < profiles->len; i++) {
    const CuiAudioProfile *p = &g_array_index (profiles, CuiAudioProfile, i);

    if (p->index == current)
      return cui_audio_profile_is_speaker (p->name);
  }

  return FALSE;
}

/*
 * Moves @device to the loudspeaker or back, but only if it is in a Voice
 * Call profile already: outside a call the card is not ours to switch.
 * Returns whether @device was switched to the loudspeaker (or is on it).
 */
static gboolean
switch_device_profile (WpPipewireObject *device, gboolean want_speaker)
{
  g_autoptr (GPtrArray) names = NULL;
  g_autoptr (GArray) profiles = get_profiles (device, &names);
  gint current = get_current_profile (device);
  gint restore = GPOINTER_TO_INT (g_object_get_data (G_OBJECT (device),
                                                     RESTORE_PROFILE_KEY)) - 1;
  gint target;

  target = cui_audio_profile_choose ((const CuiAudioProfile *) profiles->data,
                                     profiles->len, current, restore,
                                     want_speaker);
  if (target < 0) {
    g_debug ("No voice call profile to switch to (speaker: %d)", want_speaker);
    return FALSE;
  }

  if (target != current) {
    if (want_speaker) {
      /* remember where to go back to: the earpiece or a headset */
      g_object_set_data (G_OBJECT (device), RESTORE_PROFILE_KEY,
                         GINT_TO_POINTER (current + 1));
    }

    wp_pipewire_object_set_param (
        device, "Profile", 0,
        wp_spa_pod_new_object ("Spa:Pod:Object:Param:Profile", "Profile",
                               "index", "i", target, "save", "b", FALSE,
                               NULL));
  }

  if (!want_speaker)
    g_object_set_data (G_OBJECT (device), RESTORE_PROFILE_KEY, NULL);

  return want_speaker;
}

static char *
get_configured_default_sink (WpPlugin *def_nodes_api)
{
  char *name = NULL;

  g_signal_emit_by_name (def_nodes_api, "get-default-configured-node-name",
                         "Audio/Sink", &name);
  return name;
}

/*
 * Sets the configured default sink; @node_name %NULL clears it. WirePlumber
 * keeps this setting, so the one that somebody else set before is saved and
 * put back by restore_default_sink().
 */
static gboolean
set_configured_default_sink (CuiAudioHandlerWireplumber *self,
                             const char *node_name)
{
  CuiAudioHandlerWireplumberPrivate *priv =
      cui_audio_handler_wireplumber_get_instance_private (self);
  g_autoptr (WpPlugin) def_nodes_api = NULL;
  gboolean success = FALSE;

  if (!priv->wp_core)
    return FALSE;

  def_nodes_api = wp_plugin_find (priv->wp_core, "default-nodes-api");
  if (!def_nodes_api) {
    g_warning ("Could not load WirePlumber default nodes API");
    return FALSE;
  }

  if (node_name) {
    g_autofree char *current = get_configured_default_sink (def_nodes_api);

    if (!priv->default_sink_saved ||
        g_strcmp0 (current, priv->own_default_sink) != 0)
      g_set_str (&priv->saved_default_sink, current);
    priv->default_sink_saved = TRUE;
    g_set_str (&priv->own_default_sink, node_name);
  }

  g_signal_emit_by_name (def_nodes_api, "set-default-configured-node-name",
                         "Audio/Sink", node_name, &success);
  if (!success) {
    g_warning ("Could not set the default sink");
  }

  return success;
}

/*
 * Whether the configured default sink is still the one this handler left. If
 * not, a headset that connected in the call or the user chose another one.
 */
static gboolean
is_default_sink_ours (CuiAudioHandlerWireplumber *self)
{
  CuiAudioHandlerWireplumberPrivate *priv =
      cui_audio_handler_wireplumber_get_instance_private (self);
  g_autoptr (WpPlugin) def_nodes_api = NULL;
  g_autofree char *current = NULL;

  if (!priv->wp_core)
    return FALSE;

  def_nodes_api = wp_plugin_find (priv->wp_core, "default-nodes-api");
  if (!def_nodes_api)
    return FALSE;

  current = get_configured_default_sink (def_nodes_api);
  /* the saved one: the daemon has not told about ours yet */
  return g_strcmp0 (current, priv->own_default_sink) == 0 ||
         g_strcmp0 (current, priv->saved_default_sink) == 0;
}

static void
restore_default_sink (CuiAudioHandlerWireplumber *self)
{
  CuiAudioHandlerWireplumberPrivate *priv =
      cui_audio_handler_wireplumber_get_instance_private (self);

  if (!priv->default_sink_saved)
    return;

  if (is_default_sink_ours (self)) {
    g_autofree char *saved = g_steal_pointer (&priv->saved_default_sink);

    /* nothing saved means it was not set: clear it again */
    set_configured_default_sink (self, saved);
  }
  priv->default_sink_saved = FALSE;
  g_clear_pointer (&priv->saved_default_sink, g_free);
  g_clear_pointer (&priv->own_default_sink, g_free);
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

    if (node_name && g_strstr_len (node_name, -1, "Speaker") != NULL) {
      if (set_configured_default_sink (self, node_name)) {
        found = TRUE;
      }
    }
  }

  return found;
}

static void
set_source_mute (CuiAudioHandlerWireplumber *self,
                 WpPipewireObject *node,
                 gboolean want_mute)
{
  CuiAudioHandlerWireplumberPrivate *priv =
      cui_audio_handler_wireplumber_get_instance_private (self);
  g_autoptr (WpPlugin) mixer = NULL;
  GVariantBuilder b;
  gboolean success = FALSE;

  if (!priv->mixer_ready) {
    /* replay_mic_mute () does it when the plugin is loaded */
    g_debug ("The mixer-api plugin is not loaded yet");
    return;
  }

  mixer = wp_plugin_find (priv->wp_core, "mixer-api");
  if (!mixer) {
    g_warning ("Could not find mixer-api plugin for WirePlumber");
    return;
  }

  g_variant_builder_init (&b, G_VARIANT_TYPE_VARDICT);
  g_variant_builder_add (&b, "{sv}", "mute", g_variant_new_boolean (want_mute));

  g_signal_emit_by_name (mixer, "set-volume",
                         wp_proxy_get_bound_id (WP_PROXY (node)),
                         g_variant_builder_end (&b), &success);
  if (!success) {
    g_autoptr (WpProperties) props = wp_pipewire_object_get_properties (node);

    g_warning ("Could not mute source %s", wp_properties_get (props, "node.name"));
  }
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

  if (g_cancellable_is_cancelled (priv->cancellable) || !priv->wp_core)
    return;

  props = wp_pipewire_object_get_properties (node);
  if (!props) {
    return;
  }

  media_class = wp_properties_get (props, "media.class");

  /* a profile switch makes new sources: they do not know the call was muted */
  if (priv->mic_muted && g_strcmp0 (media_class, "Audio/Source") == 0) {
    device_id = wp_properties_get (props, "device.id");
    if (device_id && priv->device_mgr) {
      g_autoptr (WpPipewireObject) device = wp_object_manager_lookup (
          priv->device_mgr,
          WP_TYPE_DEVICE,
          WP_CONSTRAINT_TYPE_PW_PROPERTY, "object.id", "=s", device_id,
          NULL);
      if (device && is_device_voice_call_capable (device))
        set_source_mute (self, node, TRUE);
    }
    return;
  }

  if (!priv->speaker_on || g_strcmp0 (media_class, "Audio/Sink") != 0) {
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
    /* only the loudspeaker of a call, not any sink with Speaker in its name */
    if (device && !device_is_on_speaker (device)) {
      return;
    }
  }

  if (g_cancellable_is_cancelled (priv->cancellable))
    return;

  set_configured_default_sink (self, node_name);
}

/* Mutes or unmutes the sources of every device that is in a call */
static void
apply_mic_mute (CuiAudioHandlerWireplumber *self, gboolean want_mute)
{
  CuiAudioHandlerWireplumberPrivate *priv =
      cui_audio_handler_wireplumber_get_instance_private (self);
  g_autoptr (WpIterator) dev_iter = NULL;
  g_auto (GValue) dev_val = G_VALUE_INIT;

  if (g_cancellable_is_cancelled (priv->cancellable) || !priv->wp_core || !priv->device_mgr || !priv->node_mgr)
    return;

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

    if (g_cancellable_is_cancelled (priv->cancellable))
      break;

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
      if (g_cancellable_is_cancelled (priv->cancellable))
        break;

      set_source_mute (self, g_value_get_object (&node_val), want_mute);
    }
  }
}

/*
 * A mute asked for before WirePlumber was ready (devices, nodes and the mixer
 * plugin arrive one after the other) is done when the last of them is there.
 */
static void
replay_mic_mute (CuiAudioHandlerWireplumber *self)
{
  CuiAudioHandlerWireplumberPrivate *priv =
      cui_audio_handler_wireplumber_get_instance_private (self);

  if (priv->mic_muted && priv->devices_ready && priv->nodes_ready &&
      priv->mixer_ready)
    apply_mic_mute (self, TRUE);
}

static void
cui_audio_handler_wireplumber_mute_mic (CuiAudioHandler *self,
                                        gboolean want_mute)
{
  CuiAudioHandlerWireplumber *wp_self = CUI_AUDIO_HANDLER_WIREPLUMBER (self);
  CuiAudioHandlerWireplumberPrivate *priv =
      cui_audio_handler_wireplumber_get_instance_private (wp_self);

  /* kept, so on_node_added can mute the sources a profile switch creates */
  priv->mic_muted = want_mute;
  apply_mic_mute (wp_self, want_mute);
}

/* Moves every device that is in a call to the loudspeaker, or back */
static void
apply_speaker (CuiAudioHandlerWireplumber *self, gboolean want_speaker)
{
  CuiAudioHandlerWireplumberPrivate *priv =
      cui_audio_handler_wireplumber_get_instance_private (self);
  g_autoptr (WpIterator) dev_iter = NULL;
  g_auto (GValue) val = G_VALUE_INIT;
  gboolean on_speaker = FALSE;

  dev_iter = wp_object_manager_new_iterator (priv->device_mgr);
  if (!dev_iter) {
    return;
  }

  for (; wp_iterator_next (dev_iter, &val); g_value_unset (&val)) {
    WpPipewireObject *device = g_value_get_object (&val);

    if (g_cancellable_is_cancelled (priv->cancellable))
      break;

    if (switch_device_profile (device, want_speaker)) {
      on_speaker = TRUE;
      /* the loudspeaker's sink may not exist yet: on_node_added gets it */
      set_speaker_node_as_default (self, device);
    }
  }

  priv->speaker_on = on_speaker;
  if (!on_speaker)
    restore_default_sink (self);
}

static void
cui_audio_handler_wireplumber_enable_speaker (CuiAudioHandler *self,
                                              gboolean want_speaker)
{
  CuiAudioHandlerWireplumberPrivate *priv;

  priv = cui_audio_handler_wireplumber_get_instance_private (
      CUI_AUDIO_HANDLER_WIREPLUMBER (self));

  if (g_cancellable_is_cancelled (priv->cancellable))
    return;

  if (!priv->wp_core || !priv->devices_ready) {
    /* connecting is asynchronous: do it as soon as the devices are known */
    priv->pending_speaker_switch = TRUE;
    priv->pending_want_speaker = want_speaker;
    return;
  }

  priv->pending_speaker_switch = FALSE;
  apply_speaker (CUI_AUDIO_HANDLER_WIREPLUMBER (self), want_speaker);
}

static void
on_devices_installed (WpObjectManager *device_mgr, gpointer data)
{
  CuiAudioHandlerWireplumber *self = CUI_AUDIO_HANDLER_WIREPLUMBER (data);
  CuiAudioHandlerWireplumberPrivate *priv =
      cui_audio_handler_wireplumber_get_instance_private (self);

  priv->devices_ready = TRUE;
  replay_mic_mute (self);
  cui_audio_handler_outputs_changed (CUI_AUDIO_HANDLER (self));

  if (priv->pending_speaker_switch && !g_cancellable_is_cancelled (priv->cancellable)) {
    priv->pending_speaker_switch = FALSE;
    apply_speaker (self, priv->pending_want_speaker);
  }
}

static void
on_nodes_installed (WpObjectManager *node_mgr, gpointer data)
{
  CuiAudioHandlerWireplumber *self = CUI_AUDIO_HANDLER_WIREPLUMBER (data);
  CuiAudioHandlerWireplumberPrivate *priv =
      cui_audio_handler_wireplumber_get_instance_private (self);

  priv->nodes_ready = TRUE;
  replay_mic_mute (self);
}

static void
cui_audio_handler_wireplumber_enable_call_mode (CuiAudioHandler *self,
                                                gboolean want_call_mode)
{
  CuiAudioHandlerWireplumber *wp_self = CUI_AUDIO_HANDLER_WIREPLUMBER (self);
  CuiAudioHandlerWireplumberPrivate *priv =
      cui_audio_handler_wireplumber_get_instance_private (wp_self);

  /*
   * WirePlumber enters and leaves the call profile by itself. What the call
   * left behind is ours to clean up: the loudspeaker is not wanted for the
   * next call, and the default sink is the user's again.
   */
  if (want_call_mode || g_cancellable_is_cancelled (priv->cancellable))
    return;

  priv->pending_speaker_switch = FALSE;
  priv->speaker_on = FALSE;
  restore_default_sink (wp_self);

  if (priv->mic_muted) {
    priv->mic_muted = FALSE;
    apply_mic_mute (wp_self, FALSE);
  }

  if (priv->device_mgr) {
    g_autoptr (WpIterator) dev_iter = wp_object_manager_new_iterator (priv->device_mgr);
    g_auto (GValue) val = G_VALUE_INIT;

    for (; dev_iter && wp_iterator_next (dev_iter, &val); g_value_unset (&val))
      g_object_set_data (g_value_get_object (&val), RESTORE_PROFILE_KEY, NULL);
  }
}

/* The device that is in a call, or NULL */
static WpPipewireObject *
get_call_device (CuiAudioHandlerWireplumber *self)
{
  CuiAudioHandlerWireplumberPrivate *priv =
      cui_audio_handler_wireplumber_get_instance_private (self);
  g_autoptr (WpIterator) dev_iter = NULL;
  g_auto (GValue) val = G_VALUE_INIT;

  if (!priv->device_mgr || !priv->devices_ready)
    return NULL;

  dev_iter = wp_object_manager_new_iterator (priv->device_mgr);
  for (; dev_iter && wp_iterator_next (dev_iter, &val); g_value_unset (&val)) {
    WpPipewireObject *device = g_value_get_object (&val);
    g_autoptr (GPtrArray) names = NULL;
    g_autoptr (GArray) profiles = get_profiles (device, &names);
    gint current = get_current_profile (device);

    for (guint i = 0; i < profiles->len; i++) {
      const CuiAudioProfile *p = &g_array_index (profiles, CuiAudioProfile, i);

      if (p->index == current && cui_audio_profile_is_voice_call (p->name))
        return g_object_ref (device);
    }
  }

  return NULL;
}

/* The Voice Call profiles that can be used now: one per output of the card */
static GPtrArray *
cui_audio_handler_wireplumber_get_outputs (CuiAudioHandler *self)
{
  GPtrArray *outputs =
      g_ptr_array_new_with_free_func ((GDestroyNotify) cui_audio_output_free);
  g_autoptr (WpPipewireObject) device =
      get_call_device (CUI_AUDIO_HANDLER_WIREPLUMBER (self));
  g_autoptr (GPtrArray) names = NULL;
  g_autoptr (GArray) profiles = NULL;
  gint current;

  if (!device)
    return outputs;

  profiles = get_profiles (device, &names);
  current = get_current_profile (device);

  for (guint i = 0; i < profiles->len; i++) {
    const CuiAudioProfile *p = &g_array_index (profiles, CuiAudioProfile, i);
    CuiAudioOutputKind kind = CUI_AUDIO_OUTPUT_HEADSET;
    g_autofree char *id = NULL;

    if (!cui_audio_profile_is_voice_call (p->name) ||
        (!p->available && p->index != current))
      continue;

    if (cui_audio_profile_is_speaker (p->name))
      kind = CUI_AUDIO_OUTPUT_SPEAKER;
    else if (cui_audio_profile_is_earpiece (p->name))
      kind = CUI_AUDIO_OUTPUT_EARPIECE;

    id = g_strdup_printf ("%d", p->index);
    g_ptr_array_add (outputs, cui_audio_output_new (id, kind, p->index == current));
  }

  return outputs;
}

static void
cui_audio_handler_wireplumber_select_output (CuiAudioHandler *self,
                                             const char *id)
{
  CuiAudioHandlerWireplumber *wp_self = CUI_AUDIO_HANDLER_WIREPLUMBER (self);
  CuiAudioHandlerWireplumberPrivate *priv =
      cui_audio_handler_wireplumber_get_instance_private (wp_self);
  g_autoptr (WpPipewireObject) device = get_call_device (wp_self);
  g_autoptr (GPtrArray) names = NULL;
  g_autoptr (GArray) profiles = NULL;
  gint target = atoi (id);

  if (!device)
    return;

  profiles = get_profiles (device, &names);
  for (guint i = 0; i < profiles->len; i++) {
    const CuiAudioProfile *p = &g_array_index (profiles, CuiAudioProfile, i);

    /* never out of the call's profiles */
    if (p->index != target || !cui_audio_profile_is_voice_call (p->name))
      continue;

    if (cui_audio_profile_is_speaker (p->name)) {
      cui_audio_handler_wireplumber_enable_speaker (self, TRUE);
      return;
    }

    wp_pipewire_object_set_param (
        device, "Profile", 0,
        wp_spa_pod_new_object ("Spa:Pod:Object:Param:Profile", "Profile",
                               "index", "i", target, "save", "b", FALSE,
                               NULL));
    g_object_set_data (G_OBJECT (device), RESTORE_PROFILE_KEY, NULL);
    priv->pending_speaker_switch = FALSE;
    priv->speaker_on = FALSE;
    restore_default_sink (wp_self);
    return;
  }
}

static void
on_device_params_changed (WpPipewireObject *device, const char *param,
                          gpointer data)
{
  /* a headset came or went, or another profile is active */
  if (g_strcmp0 (param, "Profile") == 0 || g_strcmp0 (param, "EnumProfile") == 0)
    cui_audio_handler_outputs_changed (CUI_AUDIO_HANDLER (data));
}

static void
on_device_added (WpObjectManager *device_mgr, WpPipewireObject *device,
                 gpointer data)
{
  g_signal_connect_object (device, "params-changed",
                           G_CALLBACK (on_device_params_changed), data, 0);
}

static void
cui_audio_handler_wireplumber_iface_init (CuiAudioHandlerInterface *iface)
{
  iface->get_outputs = cui_audio_handler_wireplumber_get_outputs;
  iface->select_output = cui_audio_handler_wireplumber_select_output;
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

  restore_default_sink (self);

  g_cancellable_cancel (priv->cancellable);
  g_clear_object (&priv->cancellable);

  priv->pending_speaker_switch = FALSE;
  priv->speaker_on = FALSE;
  priv->mic_muted = FALSE;
  g_clear_pointer (&priv->saved_default_sink, g_free);
  g_clear_pointer (&priv->own_default_sink, g_free);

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
cui_audio_handler_wireplumber_class_init (
    CuiAudioHandlerWireplumberClass *klass)
{
  GObjectClass *object_class = G_OBJECT_CLASS (klass);

  object_class->dispose = cui_audio_handler_wireplumber_dispose;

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
                          (GAsyncReadyCallback) on_mixer_api_loaded,
                          g_object_ref (self));
  wp_core_load_component (
      priv->wp_core, "libwireplumber-module-default-nodes-api", "module", NULL,
      "default-nodes-api", priv->cancellable,
      (GAsyncReadyCallback) on_default_nodes_api_loaded, NULL);

  priv->device_mgr = wp_object_manager_new ();
  wp_object_manager_add_interest (priv->device_mgr, WP_TYPE_DEVICE, NULL);
  wp_object_manager_request_object_features (priv->device_mgr, WP_TYPE_DEVICE,
                                             WP_OBJECT_FEATURES_ALL);
  g_signal_connect_object (priv->device_mgr, "installed",
                           G_CALLBACK (on_devices_installed), self, 0);
  g_signal_connect_object (priv->device_mgr, "object-added",
                           G_CALLBACK (on_device_added), self, 0);
  wp_core_install_object_manager (priv->wp_core, priv->device_mgr);

  priv->node_mgr = wp_object_manager_new ();
  wp_object_manager_add_interest (priv->node_mgr, WP_TYPE_NODE, NULL);
  wp_object_manager_request_object_features (priv->node_mgr, WP_TYPE_NODE,
                                             WP_OBJECT_FEATURES_ALL);
  g_signal_connect_object (priv->node_mgr, "installed",
                           G_CALLBACK (on_nodes_installed), self, 0);
  g_signal_connect_object (priv->node_mgr, "object-added",
                           G_CALLBACK (on_node_added), self, 0);
  wp_core_install_object_manager (priv->wp_core, priv->node_mgr);
}

CuiAudioHandlerWireplumber *
cui_audio_handler_wireplumber_new (void)
{
  return g_object_new (CUI_TYPE_AUDIO_HANDLER_WIREPLUMBER, NULL);
}
