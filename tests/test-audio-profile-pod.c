/*
 * Copyright (C) 2026 Pascal Garber <pascal@artandcode.studio>
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */

#include "cui-config.h"

#include "cui-audio-profile-pod.h"

#include <glib.h>

/*
 * This test is only built where WirePlumber is: cui-config.h has to say so,
 * or cui_init () is compiled without the WirePlumber handler and never takes
 * it (the template lists the macros it defines; a missing one is silent).
 */
#ifndef HAVE_WIREPLUMBER
# error "built with WirePlumber, but cui-config.h does not define HAVE_WIREPLUMBER"
#endif

static WpSpaPod *
new_profile (gint index, const char *name, const char *available, gint priority)
{
  /* what PipeWire sends for an "EnumProfile" param: optional parts are left out */
  if (available && priority)
    return wp_spa_pod_new_object ("Spa:Pod:Object:Param:Profile", "Profile",
                                  "index", "i", index, "name", "s", name,
                                  "priority", "i", priority,
                                  "available", "K", available, NULL);
  return wp_spa_pod_new_object ("Spa:Pod:Object:Param:Profile", "Profile",
                                "index", "i", index, "name", "s", name, NULL);
}

static void
test_full (void)
{
  g_autoptr (WpSpaPod) pod = new_profile (3, "Voice Call (Mic, Speaker)", "no", 400);
  CuiAudioProfile p;
  g_autofree char *name = NULL;

  g_assert_true (cui_audio_profile_from_pod (pod, &p, &name));
  g_assert_cmpint (p.index, ==, 3);
  g_assert_cmpstr (p.name, ==, "Voice Call (Mic, Speaker)");
  g_assert_cmpint (p.priority, ==, 400);
  g_assert_false (p.available);
}

static void
test_available (void)
{
  g_autoptr (WpSpaPod) pod = new_profile (2, "Voice Call (Earpiece, Mic)", "yes", 500);
  CuiAudioProfile p;
  g_autofree char *name = NULL;

  g_assert_true (cui_audio_profile_from_pod (pod, &p, &name));
  g_assert_true (p.available);
  g_assert_cmpint (p.priority, ==, 500);
}

static void
test_optional_parts_left_out (void)
{
  g_autoptr (WpSpaPod) pod = new_profile (2, "Voice Call (Earpiece, Mic)", NULL, 0);
  CuiAudioProfile p;
  g_autofree char *name = NULL;

  g_assert_true (cui_audio_profile_from_pod (pod, &p, &name));
  g_assert_cmpint (p.index, ==, 2);
  g_assert_cmpint (p.priority, ==, 0);
  /* no availability given: usable */
  g_assert_true (p.available);
}

int
main (int argc, char *argv[])
{
  g_test_init (&argc, &argv, NULL);
  wp_init (WP_INIT_SPA_TYPES);

  g_test_add_func ("/audio-profile-pod/full", test_full);
  g_test_add_func ("/audio-profile-pod/available", test_available);
  g_test_add_func ("/audio-profile-pod/optional-parts-left-out", test_optional_parts_left_out);

  return g_test_run ();
}
