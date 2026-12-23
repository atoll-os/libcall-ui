/*
 * Copyright (C) 2026 Pascal Garber <pascal@artandcode.studio>
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */
#pragma once

#include <glib.h>

G_BEGIN_DECLS

/**
 * CuiAudioProfile:
 * @index: The profile's index on its device (card)
 * @name: The profile's name, for example "Voice Call (Earpiece, Mic)"
 * @priority: The profile's priority, higher wins
 * @available: %FALSE if the profile is known to be unusable right now,
 *   for example a headset profile while no headset is plugged in
 *
 * One entry of a device's profile list, as WirePlumber reports it.
 * This is plain data so the choice below does not need WirePlumber.
 */
typedef struct {
  gint         index;
  const char  *name;
  gint         priority;
  gboolean     available;
} CuiAudioProfile;

gboolean cui_audio_profile_is_voice_call (const char *name);
gboolean cui_audio_profile_is_speaker    (const char *name);
gboolean cui_audio_profile_is_earpiece   (const char *name);
gint     cui_audio_profile_choose        (const CuiAudioProfile *profiles,
                                          gsize                  n_profiles,
                                          gint                   current,
                                          gint                   restore,
                                          gboolean               want_speaker);

gboolean cui_audio_wireplumber_routes     (const char            *version);

G_END_DECLS
