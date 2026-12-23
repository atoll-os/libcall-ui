/*
 * Copyright (C) 2026 Bharadwaj Raju <bharadwaj.raju@machinesoul.in>
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 *
 * Author: Bharadwaj Raju <bharadwaj.raju@machinesoul.in>
 */

#include "cui-config.h"

#include "cui-audio-handler.h"
#include "cui-enums.h"

#include <gio/gio.h>

/**
 * CuiAudioHandler:
 *
 * An interface for managing audio during calls.
 *
 * Objects implementing the `CuiAudioHandler` interface allow managing audio
 * outputs during a call, such as muting the microphone, switching to speaker,
 * or switching audio modes.
 */

G_DEFINE_INTERFACE (CuiAudioHandler, cui_audio_handler, G_TYPE_OBJECT)


enum {
  CHANGED,
  N_SIGNALS
};
static guint signals[N_SIGNALS];

/* What the calls asked the handler for. It is one microphone and one output for all calls, so it is
 * kept here and not in the display of one of them */
typedef struct {
  gboolean mic_muted;
  gboolean speaker;
  guint    n_calls;       /* of any kind */
  guint    n_modem_calls; /* the ones that need the call mode */
} State;

static State *
get_state (CuiAudioHandler *self)
{
  static GQuark quark = 0;
  State *state;

  if (!quark)
    quark = g_quark_from_static_string ("cui-audio-handler-state");

  state = g_object_get_qdata (G_OBJECT (self), quark);
  if (!state) {
    state = g_new0 (State, 1);
    g_object_set_qdata_full (G_OBJECT (self), quark, state, g_free);
  }

  return state;
}


void
cui_audio_handler_default_init (CuiAudioHandlerInterface *iface)
{
  /* The microphone, the speaker or the list of outputs changed */
  signals[CHANGED] =
    g_signal_new ("changed",
                  G_TYPE_FROM_INTERFACE (iface),
                  G_SIGNAL_RUN_LAST,
                  0, NULL, NULL, NULL,
                  G_TYPE_NONE,
                  0);
}


CuiAudioOutput *
cui_audio_output_new (const char *id, CuiAudioOutputKind kind, gboolean active)
{
  CuiAudioOutput *output = g_new0 (CuiAudioOutput, 1);

  output->id = g_strdup (id);
  output->kind = kind;
  output->active = active;

  return output;
}


void
cui_audio_output_free (CuiAudioOutput *output)
{
  g_free (output->id);
  g_free (output);
}


/**
 * cui_audio_handler_mute_mic:
 * @self: The audio handler
 * @want_mute: Whether to mute the microphone
 *
 * Mutes or unmutes the microphone.
 */
void
cui_audio_handler_mute_mic (CuiAudioHandler *self, gboolean want_mute)
{
  CuiAudioHandlerInterface *iface;

  g_return_if_fail (CUI_IS_AUDIO_HANDLER (self));

  iface = CUI_AUDIO_HANDLER_GET_IFACE (self);
  g_return_if_fail (iface->mute_mic);

  get_state (self)->mic_muted = want_mute;
  iface->mute_mic (self, want_mute);
  g_signal_emit (self, signals[CHANGED], 0);
}


/**
 * cui_audio_handler_enable_speaker:
 * @self: The audio handler
 * @want_speaker: Whether to enable the speaker
 *
 * Enables or disables the loud speaker.
 */
void
cui_audio_handler_enable_speaker (CuiAudioHandler *self, gboolean want_speaker)
{
  CuiAudioHandlerInterface *iface;

  g_return_if_fail (CUI_IS_AUDIO_HANDLER (self));

  iface = CUI_AUDIO_HANDLER_GET_IFACE (self);
  g_return_if_fail (iface->enable_speaker);

  get_state (self)->speaker = want_speaker;
  iface->enable_speaker (self, want_speaker);
  g_signal_emit (self, signals[CHANGED], 0);
}


/**
 * cui_audio_handler_enable_call_mode:
 * @self: The audio handler
 * @want_call_mode: Whether to enter "call" audio mode or a "default" one.
 *
 * Selects the audio mode.
 */
void
cui_audio_handler_enable_call_mode (CuiAudioHandler *self, gboolean want_call_mode)
{
  CuiAudioHandlerInterface *iface;

  g_return_if_fail (CUI_IS_AUDIO_HANDLER (self));

  iface = CUI_AUDIO_HANDLER_GET_IFACE (self);
  g_return_if_fail (iface->enable_call_mode);

  iface->enable_call_mode (self, want_call_mode);
}


/* A call began to need the microphone and an output; with @call_mode it is one of the modem. With
 * two calls, the end of one ends nothing for the other: the call mode lasts as long as one of the
 * modem's calls, a muted microphone stays muted until the last call of any kind is over */
void
cui_audio_handler_add_call (CuiAudioHandler *self, gboolean call_mode)
{
  State *state;

  g_return_if_fail (CUI_IS_AUDIO_HANDLER (self));

  state = get_state (self);
  state->n_calls++;
  if (call_mode && state->n_modem_calls++ == 0)
    cui_audio_handler_enable_call_mode (self, TRUE);
}


/* The end of what cui_audio_handler_add_call () began */
void
cui_audio_handler_remove_call (CuiAudioHandler *self, gboolean call_mode)
{
  State *state;

  g_return_if_fail (CUI_IS_AUDIO_HANDLER (self));

  state = get_state (self);
  g_return_if_fail (state->n_calls > 0);
  g_return_if_fail (!call_mode || state->n_modem_calls > 0);

  state->n_calls--;
  if (call_mode && --state->n_modem_calls == 0) {
    cui_audio_handler_enable_call_mode (self, FALSE);
    /* the loudspeaker went with it */
    state->speaker = FALSE;
  }

  if (state->n_calls == 0) {
    /* the next call starts with a microphone that is on, and without the loudspeaker */
    if (state->mic_muted)
      cui_audio_handler_mute_mic (self, FALSE);
    if (state->speaker)
      cui_audio_handler_enable_speaker (self, FALSE);
  }

  g_signal_emit (self, signals[CHANGED], 0);
}


gboolean
cui_audio_handler_get_mic_muted (CuiAudioHandler *self)
{
  g_return_val_if_fail (CUI_IS_AUDIO_HANDLER (self), FALSE);

  return get_state (self)->mic_muted;
}


/* Whether the sound comes out of the loudspeaker: what the outputs say, else what was asked for */
gboolean
cui_audio_handler_get_speaker (CuiAudioHandler *self)
{
  g_autoptr (GPtrArray) outputs = NULL;

  g_return_val_if_fail (CUI_IS_AUDIO_HANDLER (self), FALSE);

  outputs = cui_audio_handler_get_outputs (self);
  for (guint i = 0; i < outputs->len; i++) {
    CuiAudioOutput *output = g_ptr_array_index (outputs, i);

    if (output->active)
      return output->kind == CUI_AUDIO_OUTPUT_SPEAKER;
  }

  return get_state (self)->speaker;
}


/* The outputs of the call: an array of CuiAudioOutput, empty if the handler does not know them */
GPtrArray *
cui_audio_handler_get_outputs (CuiAudioHandler *self)
{
  CuiAudioHandlerInterface *iface;

  g_return_val_if_fail (CUI_IS_AUDIO_HANDLER (self), NULL);

  iface = CUI_AUDIO_HANDLER_GET_IFACE (self);
  if (iface->get_outputs)
    return iface->get_outputs (self);

  return g_ptr_array_new_with_free_func ((GDestroyNotify) cui_audio_output_free);
}


void
cui_audio_handler_select_output (CuiAudioHandler *self, const char *id)
{
  CuiAudioHandlerInterface *iface;

  g_return_if_fail (CUI_IS_AUDIO_HANDLER (self));
  g_return_if_fail (id);

  iface = CUI_AUDIO_HANDLER_GET_IFACE (self);
  g_return_if_fail (iface->select_output);

  iface->select_output (self, id);
  g_signal_emit (self, signals[CHANGED], 0);
}


void
cui_audio_handler_outputs_changed (CuiAudioHandler *self)
{
  g_return_if_fail (CUI_IS_AUDIO_HANDLER (self));

  g_signal_emit (self, signals[CHANGED], 0);
}

