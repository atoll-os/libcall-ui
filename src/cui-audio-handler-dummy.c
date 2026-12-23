/*
 * Copyright (C) 2026 Bharadwaj Raju <bharadwaj.raju@machinesoul.in>
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 *
 * Author: Bharadwaj Raju <bharadwaj.raju@machinesoul.in>
 */

#include "cui-config.h"

#include "cui-audio-handler-dummy.h"
#include "cui-audio-handler.h"
#include "cui-enums.h"


struct _CuiAudioHandlerDummy {
  GObject parent_instance;

  /* for tests: the outputs it claims to have, and the active one */
  GArray *kinds;
  guint   active;
};


static void
cui_audio_handler_dummy_iface_init (CuiAudioHandlerInterface *iface);

G_DEFINE_TYPE_WITH_CODE (CuiAudioHandlerDummy, cui_audio_handler_dummy, G_TYPE_OBJECT,
                         G_IMPLEMENT_INTERFACE (CUI_TYPE_AUDIO_HANDLER,
                                                cui_audio_handler_dummy_iface_init))


static void
cui_audio_handler_dummy_finalize (GObject *object)
{
  CuiAudioHandlerDummy *self = CUI_AUDIO_HANDLER_DUMMY (object);

  g_array_unref (self->kinds);

  G_OBJECT_CLASS (cui_audio_handler_dummy_parent_class)->finalize (object);
}


static void
cui_audio_handler_dummy_class_init (CuiAudioHandlerDummyClass *klass)
{
  G_OBJECT_CLASS (klass)->finalize = cui_audio_handler_dummy_finalize;
}


static void
cui_audio_handler_dummy_init (CuiAudioHandlerDummy *self)
{
  self->kinds = g_array_new (FALSE, FALSE, sizeof (CuiAudioOutputKind));
}


static void
cui_audio_handler_dummy_mute_mic (CuiAudioHandler *self, gboolean want_mute)
{
}


static void
cui_audio_handler_dummy_enable_speaker (CuiAudioHandler *self, gboolean want_speaker)
{
  CuiAudioHandlerDummy *dummy = CUI_AUDIO_HANDLER_DUMMY (self);

  for (guint i = 0; i < dummy->kinds->len; i++) {
    if ((g_array_index (dummy->kinds, CuiAudioOutputKind, i) == CUI_AUDIO_OUTPUT_SPEAKER) == want_speaker) {
      dummy->active = i;
      return;
    }
  }
}


static GPtrArray *
cui_audio_handler_dummy_get_outputs (CuiAudioHandler *self)
{
  CuiAudioHandlerDummy *dummy = CUI_AUDIO_HANDLER_DUMMY (self);
  GPtrArray *outputs = g_ptr_array_new_with_free_func ((GDestroyNotify) cui_audio_output_free);

  for (guint i = 0; i < dummy->kinds->len; i++) {
    g_autofree char *id = g_strdup_printf ("%u", i);

    g_ptr_array_add (outputs,
                     cui_audio_output_new (id,
                                           g_array_index (dummy->kinds, CuiAudioOutputKind, i),
                                           i == dummy->active));
  }

  return outputs;
}


static void
cui_audio_handler_dummy_select_output (CuiAudioHandler *self, const char *id)
{
  CUI_AUDIO_HANDLER_DUMMY (self)->active = atoi (id);
}


/* For tests: the first output is the active one */
void
cui_audio_handler_dummy_set_outputs (CuiAudioHandlerDummy     *self,
                                     const CuiAudioOutputKind *kinds,
                                     guint                     n_kinds)
{
  g_array_set_size (self->kinds, 0);
  g_array_append_vals (self->kinds, kinds, n_kinds);
  self->active = 0;

  cui_audio_handler_outputs_changed (CUI_AUDIO_HANDLER (self));
}


static void
cui_audio_handler_dummy_enable_call_mode (CuiAudioHandler *self, gboolean want_call_mode)
{
}


static void
cui_audio_handler_dummy_iface_init (CuiAudioHandlerInterface *iface)
{
  iface->get_outputs = cui_audio_handler_dummy_get_outputs;
  iface->select_output = cui_audio_handler_dummy_select_output;
  iface->mute_mic = cui_audio_handler_dummy_mute_mic;
  iface->enable_speaker = cui_audio_handler_dummy_enable_speaker;
  iface->enable_call_mode = cui_audio_handler_dummy_enable_call_mode;
}


CuiAudioHandlerDummy *
cui_audio_handler_dummy_new (void)
{
  return g_object_new (CUI_TYPE_AUDIO_HANDLER_DUMMY, NULL);
}
