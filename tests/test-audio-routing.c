/*
 * Copyright (C) 2026 Pascal Garber <pascal@artandcode.studio>
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */

#include "cui-audio-routing.h"

#include <glib.h>
#include <string.h>

enum {
  HIFI = 0,
  OFF = 1,
  EARPIECE = 2,
  SPEAKER = 3,
  HEADSET = 4,
};

/* the profiles of the OnePlus 6T's card, with a headset profile */
static CuiAudioProfile profiles[] = {
  { HIFI,     "HiFi (Mic1, Mic2, Speaker)",          1000, TRUE  },
  { OFF,      "Off",                                    0, TRUE  },
  { EARPIECE, "Voice Call (Earpiece, Mic)",           500, TRUE  },
  { SPEAKER,  "Voice Call (Mic, Speaker)",            400, TRUE  },
  { HEADSET,  "Voice Call (Headphones, Headset Mic)", 600, FALSE },
};

#define N G_N_ELEMENTS (profiles)

static void
test_names (void)
{
  g_assert_true (cui_audio_profile_is_voice_call ("Voice Call (Earpiece, Mic)"));
  g_assert_true (cui_audio_profile_is_voice_call ("VoiceCall"));
  g_assert_false (cui_audio_profile_is_voice_call ("HiFi (Mic1, Mic2, Speaker)"));
  g_assert_false (cui_audio_profile_is_voice_call (NULL));

  g_assert_true (cui_audio_profile_is_speaker ("Voice Call (Mic, Speaker)"));
  g_assert_false (cui_audio_profile_is_speaker ("Voice Call (Earpiece, Mic)"));
  /* a speaker outside a call is not the call's speaker */
  g_assert_false (cui_audio_profile_is_speaker ("HiFi (Mic1, Mic2, Speaker)"));
}

static void
test_speaker_on (void)
{
  g_assert_cmpint (cui_audio_profile_choose (profiles, N, EARPIECE, -1, TRUE),
                   ==, SPEAKER);
}

static void
test_speaker_off (void)
{
  /* nothing remembered: the highest priority profile that is not the speaker */
  g_assert_cmpint (cui_audio_profile_choose (profiles, N, SPEAKER, -1, FALSE),
                   ==, EARPIECE);
}

static void
test_already_right (void)
{
  g_assert_cmpint (cui_audio_profile_choose (profiles, N, SPEAKER, -1, TRUE),
                   ==, SPEAKER);
  g_assert_cmpint (cui_audio_profile_choose (profiles, N, EARPIECE, -1, FALSE),
                   ==, EARPIECE);
}

static void
test_outside_voice_call (void)
{
  gint cur;

  /* not in a call: never pulled into a Voice Call profile */
  for (cur = HIFI; cur <= OFF; cur++) {
    g_assert_cmpint (cui_audio_profile_choose (profiles, N, cur, -1, TRUE), ==, -1);
    g_assert_cmpint (cui_audio_profile_choose (profiles, N, cur, -1, FALSE), ==, -1);
    g_assert_cmpint (cui_audio_profile_choose (profiles, N, cur, EARPIECE, FALSE), ==, -1);
  }
  /* the active profile is not in the list */
  g_assert_cmpint (cui_audio_profile_choose (profiles, N, 42, -1, TRUE), ==, -1);
  g_assert_cmpint (cui_audio_profile_choose (NULL, 0, 0, -1, TRUE), ==, -1);
}

static void
test_speaker_unavailable (void)
{
  CuiAudioProfile p[G_N_ELEMENTS (profiles)];

  memcpy (p, profiles, sizeof (p));
  p[SPEAKER].available = FALSE;
  g_assert_cmpint (cui_audio_profile_choose (p, N, EARPIECE, -1, TRUE), ==, -1);
}

static void
test_headset (void)
{
  CuiAudioProfile p[G_N_ELEMENTS (profiles)];

  memcpy (p, profiles, sizeof (p));
  p[HEADSET].available = TRUE;

  /* headset in the call, speaker on, and back to the headset */
  g_assert_cmpint (cui_audio_profile_choose (p, N, HEADSET, -1, TRUE), ==, SPEAKER);
  g_assert_cmpint (cui_audio_profile_choose (p, N, SPEAKER, HEADSET, FALSE), ==, HEADSET);
  /* the headset has the higher priority even if nothing was remembered */
  g_assert_cmpint (cui_audio_profile_choose (p, N, SPEAKER, -1, FALSE), ==, HEADSET);
  /* from the earpiece the earpiece is remembered, not the headset */
  g_assert_cmpint (cui_audio_profile_choose (p, N, SPEAKER, EARPIECE, FALSE), ==, EARPIECE);
  /* already on the headset, speaker off: nothing to do */
  g_assert_cmpint (cui_audio_profile_choose (p, N, HEADSET, -1, FALSE), ==, HEADSET);
}

static void
test_headset_unplugged (void)
{
  CuiAudioProfile p[G_N_ELEMENTS (profiles)];

  memcpy (p, profiles, sizeof (p));
  /* the headset was in when the speaker went on, and is out now */
  p[HEADSET].available = FALSE;
  g_assert_cmpint (cui_audio_profile_choose (p, N, SPEAKER, HEADSET, FALSE), ==, EARPIECE);
  g_assert_cmpint (cui_audio_profile_choose (p, N, SPEAKER, -1, FALSE), ==, EARPIECE);
}

static void
test_wireplumber_routes (void)
{
  g_assert_false (cui_audio_wireplumber_routes (NULL));
  g_assert_false (cui_audio_wireplumber_routes (""));
  g_assert_false (cui_audio_wireplumber_routes ("garbage"));
  g_assert_false (cui_audio_wireplumber_routes ("0.4.17"));
  g_assert_false (cui_audio_wireplumber_routes ("0.5.9"));
  g_assert_false (cui_audio_wireplumber_routes ("0.5.10"));
  g_assert_true (cui_audio_wireplumber_routes ("0.5.11"));
  g_assert_true (cui_audio_wireplumber_routes ("0.5.21"));
  g_assert_true (cui_audio_wireplumber_routes ("0.6.0"));
  g_assert_true (cui_audio_wireplumber_routes ("1.0.0"));
  /* 0.5.100 is newer than 0.5.10: numbers, not strings */
  g_assert_true (cui_audio_wireplumber_routes ("0.5.100"));
}

int
main (int argc, char *argv[])
{
  g_test_init (&argc, &argv, NULL);

  g_test_add_func ("/audio-routing/names", test_names);
  g_test_add_func ("/audio-routing/speaker-on", test_speaker_on);
  g_test_add_func ("/audio-routing/speaker-off", test_speaker_off);
  g_test_add_func ("/audio-routing/already-right", test_already_right);
  g_test_add_func ("/audio-routing/outside-voice-call", test_outside_voice_call);
  g_test_add_func ("/audio-routing/speaker-unavailable", test_speaker_unavailable);
  g_test_add_func ("/audio-routing/headset", test_headset);
  g_test_add_func ("/audio-routing/headset-unplugged", test_headset_unplugged);

  g_test_add_func ("/audio-routing/wireplumber-routes", test_wireplumber_routes);

  return g_test_run ();
}
