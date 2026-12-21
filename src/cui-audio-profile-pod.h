/*
 * Copyright (C) 2026 Pascal Garber <pascal@artandcode.studio>
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */
#pragma once

#include "cui-audio-routing.h"

#include <wireplumber-0.5/wp/wp.h>

G_BEGIN_DECLS

gboolean cui_audio_profile_from_pod (WpSpaPod       *pod,
                                     CuiAudioProfile *profile,
                                     char           **name);

G_END_DECLS
