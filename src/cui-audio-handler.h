/*
 * Copyright (C) 2025 Bharadwaj Raju <bharadwaj.raju@machinesoul.in>
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */
#pragma once

#include <glib-object.h>

G_BEGIN_DECLS

#define CUI_TYPE_AUDIO_HANDLER (cui_audio_handler_get_type ())
G_DECLARE_INTERFACE (CuiAudioHandler, cui_audio_handler, CUI, AUDIO_HANDLER, GObject)

/* Where the sound of a call can come out */
typedef enum {
  CUI_AUDIO_OUTPUT_EARPIECE,
  CUI_AUDIO_OUTPUT_SPEAKER,
  CUI_AUDIO_OUTPUT_HEADSET,
} CuiAudioOutputKind;

typedef struct {
  /* what select_output() takes */
  char              *id;
  CuiAudioOutputKind kind;
  gboolean           active;
} CuiAudioOutput;

CuiAudioOutput *cui_audio_output_new  (const char *id, CuiAudioOutputKind kind, gboolean active);
void            cui_audio_output_free (CuiAudioOutput *output);

/**
 * CuiAudioHandlerInterface:
 * @parent_iface: The parent interface
 * @mute_mic: Mute or unmute the microphone
 * @enable_speaker: Enable or disable the speaker
 * @enable_call_mode: Enable or disable the "call" audio mode
 *
 * Interface for handling audio management during a call.
 *
 * All interface methods are required to be implemented, but for those marked optional.
 */
struct _CuiAudioHandlerInterface {
  GTypeInterface parent_iface;

  void           (*mute_mic)             (CuiAudioHandler *self, gboolean want_mute);
  void           (*enable_speaker)       (CuiAudioHandler *self, gboolean want_speaker);
  void           (*enable_call_mode)     (CuiAudioHandler *self, gboolean want_call_mode);

  /* Optional, for handlers that know the outputs: an array of CuiAudioOutput. The handler calls
   * cui_audio_handler_outputs_changed () when it would be another one */
  GPtrArray     *(*get_outputs)          (CuiAudioHandler *self);
  void           (*select_output)        (CuiAudioHandler *self, const char *id);
};

void cui_audio_handler_mute_mic (CuiAudioHandler *self, gboolean want_mute);
void cui_audio_handler_enable_speaker (CuiAudioHandler *self, gboolean want_speaker);
void cui_audio_handler_enable_call_mode (CuiAudioHandler *self, gboolean want_call_mode);

void       cui_audio_handler_add_call        (CuiAudioHandler *self, gboolean call_mode);
void       cui_audio_handler_remove_call     (CuiAudioHandler *self, gboolean call_mode);
gboolean   cui_audio_handler_get_mic_muted   (CuiAudioHandler *self);
gboolean   cui_audio_handler_get_speaker     (CuiAudioHandler *self);
GPtrArray *cui_audio_handler_get_outputs     (CuiAudioHandler *self);
void       cui_audio_handler_select_output   (CuiAudioHandler *self, const char *id);
void       cui_audio_handler_outputs_changed (CuiAudioHandler *self);

G_END_DECLS
