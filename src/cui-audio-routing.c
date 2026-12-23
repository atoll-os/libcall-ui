/*
 * Copyright (C) 2026 Pascal Garber <pascal@artandcode.studio>
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */

#include "cui-config.h"

#include "cui-audio-routing.h"

#include <stdio.h>
#include <string.h>

/*
 * Voice call profiles are named after the verb and the devices of the
 * ALSA UCM configuration, "Voice Call (Earpiece, Mic)" and
 * "Voice Call (Mic, Speaker)" on a phone with both on one PCM.
 */

gboolean
cui_audio_profile_is_voice_call (const char *name)
{
  return name != NULL &&
         (strstr (name, "Voice Call") != NULL ||
          strstr (name, "VoiceCall") != NULL);
}

gboolean
cui_audio_profile_is_speaker (const char *name)
{
  return cui_audio_profile_is_voice_call (name) &&
         strstr (name, "Speaker") != NULL;
}

gboolean
cui_audio_profile_is_earpiece (const char *name)
{
  return cui_audio_profile_is_voice_call (name) &&
         (strstr (name, "Earpiece") != NULL ||
          strstr (name, "Handset") != NULL);
}

static gboolean
is_usable (const CuiAudioProfile *p, gboolean speaker)
{
  return p->available &&
         cui_audio_profile_is_voice_call (p->name) &&
         cui_audio_profile_is_speaker (p->name) == speaker;
}

/**
 * cui_audio_profile_choose:
 * @profiles: The device's profiles
 * @n_profiles: How many there are
 * @current: The index of the active profile
 * @restore: The index of the profile that was active before the speaker
 *   was switched on, or -1 if there is none
 * @want_speaker: Whether the loudspeaker is wanted
 *
 * Chooses the voice call profile for the loudspeaker (@want_speaker) or
 * for the way it was before (the earpiece, or a headset if one is in).
 *
 * Nothing outside a voice call profile is ever chosen: if the active
 * profile is not one, the device is not in a call and is left alone.
 *
 * Returns: The index to switch to, @current if it already is the right
 *   one, or -1 if nothing should be switched.
 */
gint
cui_audio_profile_choose (const CuiAudioProfile *profiles,
                          gsize                  n_profiles,
                          gint                   current,
                          gint                   restore,
                          gboolean               want_speaker)
{
  const CuiAudioProfile *best = NULL;
  const CuiAudioProfile *cur = NULL;
  gsize i;

  for (i = 0; i < n_profiles; i++) {
    if (profiles[i].index == current)
      cur = &profiles[i];
  }

  if (cur == NULL || !cui_audio_profile_is_voice_call (cur->name))
    return -1;

  if (cui_audio_profile_is_speaker (cur->name) == want_speaker)
    return current;

  /* going back: the profile from before, if it still can be used */
  if (!want_speaker && restore >= 0) {
    for (i = 0; i < n_profiles; i++) {
      if (profiles[i].index == restore && is_usable (&profiles[i], FALSE))
        return restore;
    }
  }

  /* else the one WirePlumber would have picked: highest priority wins */
  for (i = 0; i < n_profiles; i++) {
    if (!is_usable (&profiles[i], want_speaker))
      continue;
    if (best == NULL || profiles[i].priority > best->priority)
      best = &profiles[i];
  }

  return best ? best->index : -1;
}

/**
 * cui_audio_wireplumber_routes:
 * @version: The version of WirePlumber, as wp_get_library_version() returns it
 *
 * WirePlumber routes the audio of a call (it switches the card profile
 * when a call starts) from 0.5.11 on; 0.5.10 was the last release
 * without it. This is the check callaudiod makes to leave the routing to
 * WirePlumber, with the same limit.
 *
 * Returns: %TRUE if @version is newer than 0.5.10
 */
gboolean
cui_audio_wireplumber_routes (const char *version)
{
  guint major = 0, minor = 0, micro = 0;

  if (version == NULL || sscanf (version, "%u.%u.%u", &major, &minor, &micro) < 1)
    return FALSE;

  if (major != 0)
    return TRUE;
  if (minor != 5)
    return minor > 5;

  return micro > 10;
}
