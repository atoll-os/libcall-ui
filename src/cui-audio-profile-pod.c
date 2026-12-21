/*
 * Copyright (C) 2026 Pascal Garber <pascal@artandcode.studio>
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */

#include "cui-config.h"

#include "cui-audio-profile-pod.h"

/**
 * cui_audio_profile_from_pod:
 * @pod: An item of a device's "EnumProfile" params
 * @profile: (out): The profile's index, priority and availability
 * @name: (out) (transfer full): The profile's name; @profile->name is
 *   set to it, free it with g_free() when @profile is no longer used
 *
 * Reads a profile from the pod WirePlumber hands out. A profile without
 * "priority" has priority 0, one without "available" is usable: only an
 * availability of "no" rules a profile out.
 *
 * Returns: %FALSE if @pod has no index or no name
 */
gboolean
cui_audio_profile_from_pod (WpSpaPod        *pod,
                            CuiAudioProfile *profile,
                            char           **name)
{
  g_autoptr (WpSpaPodParser) parser = NULL;
  const char *pod_name = NULL;
  const char *available = NULL;

  profile->index = 0;
  profile->priority = 0;

  parser = wp_spa_pod_parser_new_object (pod, NULL);
  if (!wp_spa_pod_parser_get (parser,
                              "index", "i", &profile->index,
                              "name", "s", &pod_name,
                              "priority", "?i", &profile->priority,
                              "available", "?K", &available,
                              NULL))
    return FALSE;

  profile->available = g_strcmp0 (available, "no") != 0;
  *name = g_strdup (pod_name);
  profile->name = *name;

  return TRUE;
}
