/*
 * Copyright (C) 2021, 2022 Purism SPC
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 *
 * Author: Guido Günther <agx@sigxcpu.org>
 *         Evangelos Ribeiro Tzaras <devrtz@fortysixandtwo.eu>
 *
 * Somewhat based on call's call-display by:
 * Author: Bob Ham <bob.ham@puri.sm>
 */

#include "cui-config.h"

#include "cui-call-display.h"
#include "cui-answer-slider-private.h"
#include "cui-encryption-indicator-priv.h"
#include "cui-keypad.h"
#include "cui-tap-private.h"

#include "cui-call.h"
#include "cui-main.h"
#include "cui-audio-handler.h"

#include <adwaita.h>
#include <glib.h>
#include <glib/gi18n-lib.h>

#define IS_NULL_OR_EMPTY(x)  ((x) == NULL || (x)[0] == '\0')

#define ADW_AVATAR_SIZE_BIG 128
#define ADW_AVATAR_SIZE_DEFAULT 96
#define ADW_AVATAR_SIZE_SMALL 48

/**
 * CuiCallDisplay:
 *
 * A [class@Gtk.Widget] that handles the UI elements of a
 * phone call. It displays the [iface@Cui.Call]'s information and allows
 * actions such as accepting or rejecting the call, hanging up, etc.
 */

enum {
  PROP_0,
  PROP_CALL,
  PROP_LAST_PROP,
};
static GParamSpec *props[PROP_LAST_PROP];

typedef enum {
  CALL_AUDIO_NONE,
  CALL_AUDIO_MODEM,
  CALL_AUDIO_OTHER,
} CallAudio;

struct _CuiCallDisplay {
  AdwBin                  parent_instance;

  CuiCall                *call;

  GtkWidget              *breakpoint_bin;
  AdwBreakpoint          *snug_breakpoint;
  AdwBreakpoint          *short_breakpoint;
  AdwBreakpoint          *wide_breakpoint;
  AdwBreakpoint          *low_breakpoint;
  GtkBox                 *main_box;
  GtkBox                 *side;
  GtkWidget              *info_scroller;
  GtkBox                 *call_info;
  GtkWidget              *panel;
  GtkBox                 *panel_box;

  AdwAvatar              *avatar;
  GtkLabel               *primary_contact_info;
  GtkLabel               *secondary_contact_info;
  GtkLabel               *status;
  GtkLabel               *message;

  GtkStack               *controls;
  GtkGrid                *toggles;
  GtkToggleButton        *speaker;
  GtkMenuButton          *output;
  GtkImage               *output_icon;
  GtkLabel               *output_label;
  GtkPopover             *output_popover;
  GtkBox                 *output_list;
  GtkToggleButton        *mute;
  GtkImage               *mute_icon;
  GtkToggleButton        *hold;
  GtkButton              *hang_up;
  GtkLabel               *hang_up_label;
  CuiAnswerSlider        *slider;
  GtkWidget              *waiting_box;
  GtkWidget              *hold_and_answer;
  GtkWidget              *hang_up_and_answer;
  GtkWidget              *decline_waiting;
  CuiEncryptionIndicator *encryption_indicator;

  GtkToggleButton        *dial_pad;
  GtkBox                 *keypad_box;
  GtkWidget              *tones;
  GtkEntry               *keypad_entry;
  CuiKeypad              *keypad;

  GBinding               *dtmf_bind;
  GBinding               *avatar_icon_bind;
  GBinding               *encryption_bind;

  gboolean                is_snug;  /* enough height, but not for everything */
  gboolean                is_short; /* little height */
  gboolean                is_wide;  /* a phone on its side */
  gboolean                is_low;   /* the same with no height for a picture above the button to hang up */
  CallAudio               audio;    /* what the audio handler knows of this call */
  gboolean                waiting;  /* rings while there is an active call */
  gint64                  waiting_time; /* since when the buttons for it are there */
  gboolean                accepting;
  gint64                  hang_up_time; /* when the user asked, 0 if not */
  guint                   timeout_id;
};

G_DEFINE_TYPE (CuiCallDisplay, cui_call_display, ADW_TYPE_BIN);


/* How long to wait for the network before the user is told that nothing happened */
#define OPERATION_TIMEOUT_MS 5000
/* Presses in a row are one press */
#define HANG_UP_REPEAT (G_TIME_SPAN_SECOND)
/* A finger that was on its way when the call came did not mean the buttons for it */
#define WAITING_GRACE (500 * G_TIME_SPAN_MILLISECOND)

static void on_call_state_changed (CuiCallDisplay *self, GParamSpec *pspec, CuiCall *call);


static void
set_css_class (CuiCallDisplay *self,
               const char     *name,
               gboolean        set)
{
  if (set)
    gtk_widget_add_css_class (GTK_WIDGET (self), name);
  else
    gtk_widget_remove_css_class (GTK_WIDGET (self), name);
}


/* Puts @child into @box, after @sibling. The focus stays where it is. */
static void
move_to (GtkWidget *child,
         GtkBox    *box,
         GtkWidget *sibling)
{
  GtkRoot *root = gtk_widget_get_root (child);
  g_autoptr (GtkWidget) focus = NULL;

  if (gtk_widget_get_parent (child) == GTK_WIDGET (box))
    return;

  if (root && gtk_root_get_focus (root) && gtk_widget_is_ancestor (gtk_root_get_focus (root), child))
    focus = g_object_ref (gtk_root_get_focus (root));

  g_object_ref (child);
  gtk_box_remove (GTK_BOX (gtk_widget_get_parent (child)), child);
  gtk_box_insert_child_after (box, child, sibling);
  g_object_unref (child);

  if (focus)
    gtk_widget_grab_focus (focus);
}


/* On its side a phone has width, but no height for more than the dial pad: what was above and below it
 * goes under who is called */
static void
update_side (CuiCallDisplay *self,
             gboolean        keypad)
{
  int margin = self->is_wide ? 16 : 0;

  if (self->is_wide) {
    move_to (self->tones, self->side, self->info_scroller);
    move_to (GTK_WIDGET (self->message), self->side, self->tones);
    move_to (GTK_WIDGET (self->hang_up), self->side, GTK_WIDGET (self->message));
  } else {
    move_to (self->tones, self->keypad_box, NULL);
    move_to (GTK_WIDGET (self->message), self->panel_box, GTK_WIDGET (self->controls));
    move_to (GTK_WIDGET (self->hang_up), self->panel_box, GTK_WIDGET (self->slider));
  }

  gtk_widget_set_visible (self->tones, keypad || !self->is_wide);
  gtk_widget_set_margin_start (GTK_WIDGET (self->side), margin);
  gtk_widget_set_margin_end (GTK_WIDGET (self->side), margin);
  gtk_widget_set_margin_bottom (GTK_WIDGET (self->side), margin);
}


/* What is shown where: the only place that decides it, from the call's state and the space */
static void
update_layout (CuiCallDisplay *self)
{
  CuiCallState state = self->call ? cui_call_get_state (self->call) : CUI_CALL_STATE_UNKNOWN;
  gboolean ongoing = state == CUI_CALL_STATE_ACTIVE ||
                     state == CUI_CALL_STATE_HELD ||
                     state == CUI_CALL_STATE_CALLING;
  gboolean ringing = state == CUI_CALL_STATE_INCOMING && !self->accepting && !self->hang_up_time;
  gboolean keypad = ongoing && gtk_toggle_button_get_active (self->dial_pad);
  gboolean dense = self->is_snug || self->is_short || self->is_wide;
  gboolean picture = !self->is_short && !keypad;
  gboolean info = self->is_wide || !(self->is_short && keypad);

  gtk_orientable_set_orientation (GTK_ORIENTABLE (self->main_box),
                                  self->is_wide ? GTK_ORIENTATION_HORIZONTAL : GTK_ORIENTATION_VERTICAL);
  gtk_box_set_homogeneous (self->main_box, self->is_wide);
  gtk_widget_set_valign (self->panel, self->is_wide ? GTK_ALIGN_FILL : GTK_ALIGN_END);
  update_side (self, keypad);

  set_css_class (self, "dense", dense);
  set_css_class (self, "short", self->is_short);
  cui_answer_slider_set_compact (self->slider, self->is_short);

  cui_keypad_set_compact (self->keypad, dense);
  cui_keypad_set_row_spacing (self->keypad, dense ? 4 : 6);
  cui_keypad_set_letters_visible (self->keypad, !dense);

  /* beside the dial pad and with the button to hang up below it there is less room than while it rings */
  if (self->is_wide && !ringing && (self->is_low || gtk_widget_get_visible (GTK_WIDGET (self->message))))
    picture = FALSE;

  /* the dial pad needs the room: first the picture goes, then the name */
  gtk_widget_set_visible (GTK_WIDGET (self->avatar), picture);
  gtk_box_set_spacing (self->call_info, self->is_low ? 3 : 6);
  gtk_widget_set_visible (GTK_WIDGET (self->side), info);
  gtk_widget_set_vexpand (self->panel, !info);
  adw_avatar_set_size (self->avatar,
                       self->is_wide && (!ringing || (self->waiting && self->is_low)) ? ADW_AVATAR_SIZE_SMALL :
                       state == CUI_CALL_STATE_INCOMING && !self->is_wide && !self->waiting ? ADW_AVATAR_SIZE_BIG :
                       ADW_AVATAR_SIZE_DEFAULT);
  gtk_widget_set_visible (GTK_WIDGET (self->secondary_contact_info),
                          !self->is_short &&
                          *gtk_label_get_label (self->secondary_contact_info));
  gtk_widget_set_visible (GTK_WIDGET (self->encryption_indicator),
                          !self->is_short &&
                          (self->call == NULL || cui_call_get_call_type (self->call) != CUI_CALL_TYPE_CELLULAR));

  gtk_widget_set_visible (GTK_WIDGET (self->controls), ongoing);
  gtk_stack_set_visible_child_name (self->controls, keypad ? "keypad" : "toggles");

  if (ringing && self->waiting && !gtk_widget_get_visible (self->waiting_box))
    self->waiting_time = g_get_monotonic_time ();
  gtk_widget_set_visible (GTK_WIDGET (self->slider), ringing && !self->waiting);
  gtk_widget_set_visible (self->waiting_box, ringing && self->waiting);
  gtk_widget_set_visible (GTK_WIDGET (self->hang_up), !ringing);
}


static void
show_message (CuiCallDisplay *self,
              const char     *message)
{
  gtk_label_set_label (self->message, message ?: "");
  gtk_widget_set_visible (GTK_WIDGET (self->message), message != NULL);
  update_layout (self);
}


/* The buttons as they are when nothing is under way */
static void
reset_operation (CuiCallDisplay *self)
{
  g_clear_handle_id (&self->timeout_id, g_source_remove);
  self->accepting = FALSE;
  self->hang_up_time = 0;
  gtk_label_set_label (self->hang_up_label, _("Hang up"));
  cui_answer_slider_reset (self->slider);
}


static void
operation_failed (CuiCallDisplay *self,
                  const char     *message)
{
  reset_operation (self);
  /* the status said what was under way */
  if (self->call)
    on_call_state_changed (self, NULL, self->call);
  show_message (self, message);
}


static gboolean
on_operation_timeout (gpointer data)
{
  CuiCallDisplay *self = CUI_CALL_DISPLAY (data);
  gboolean hanging_up = self->hang_up_time != 0;

  self->timeout_id = 0;
  operation_failed (self,
                    hanging_up ? _("The call has not ended. Try again.")
                               : _("The call was not answered. Try again."));

  return G_SOURCE_REMOVE;
}


static void
start_operation (CuiCallDisplay *self,
                 const char     *status)
{
  show_message (self, NULL);
  gtk_label_set_label (self->status, status);
  g_clear_handle_id (&self->timeout_id, g_source_remove);
  self->timeout_id = g_timeout_add (OPERATION_TIMEOUT_MS, on_operation_timeout, self);
  update_layout (self);
}


static void
on_answer_clicked (CuiCallDisplay *self)
{
  g_return_if_fail (CUI_IS_CALL_DISPLAY (self));

  if (!self->call || self->accepting)
    return;

  self->accepting = TRUE;
  start_operation (self, _("Accepting call…"));

  cui_call_accept (self->call);
}


static void
on_hang_up_clicked (CuiCallDisplay *self)
{
  gint64 now = g_get_monotonic_time ();

  g_return_if_fail (CUI_IS_CALL_DISPLAY (self));

  /* The button is never insensitive while there is a call: hanging up can always be asked for again */
  if (!self->call || (self->hang_up_time && now - self->hang_up_time < HANG_UP_REPEAT))
    return;

  self->accepting = FALSE;
  self->hang_up_time = now;
  gtk_label_set_label (self->hang_up_label, _("Hanging up…"));
  start_operation (self, _("Hanging up…"));

  cui_call_hang_up (self->call);
}


static gboolean
is_too_early (CuiCallDisplay *self)
{
  return g_get_monotonic_time () - self->waiting_time < WAITING_GRACE;
}


static void
on_hold_and_answer_clicked (CuiCallDisplay *self)
{
  if (!is_too_early (self))
    on_answer_clicked (self);
}


static void
on_hang_up_and_answer_clicked (CuiCallDisplay *self)
{
  if (!self->call || self->accepting || is_too_early (self))
    return;

  self->accepting = TRUE;
  start_operation (self, _("Accepting call…"));

  cui_call_hang_up_and_accept (self->call);
}


static void
on_decline_waiting_clicked (CuiCallDisplay *self)
{
  if (!is_too_early (self))
    on_hang_up_clicked (self);
}


static void
on_operation_failed (CuiCallDisplay *self,
                     const char     *message)
{
  g_debug ("Operation failed: %s", message);
  operation_failed (self, message);
}


/* Sets a toggle to what is the case, without asking for it again */
static void
sync_toggle (CuiCallDisplay  *self,
             GtkToggleButton *toggle,
             gpointer         handler,
             gboolean         active)
{
  g_signal_handlers_block_by_func (toggle, handler, self);
  gtk_toggle_button_set_active (toggle, active);
  g_signal_handlers_unblock_by_func (toggle, handler, self);
}


static void
hold_toggled_cb (GtkToggleButton *togglebutton,
                 CuiCallDisplay  *self)
{
  if (!self->call || !cui_call_get_can_hold (self->call))
    return;

  show_message (self, NULL);
  cui_call_set_hold (self->call, gtk_toggle_button_get_active (togglebutton));
}


static void
mute_toggled_cb (GtkToggleButton *togglebutton,
                 CuiCallDisplay  *self)
{
  gboolean want_mute;
  CuiAudioHandler *audio_handler;

  want_mute = gtk_toggle_button_get_active (togglebutton);

  audio_handler = cui_get_default_audio_handler ();
  g_return_if_fail (audio_handler);
  cui_audio_handler_mute_mic (audio_handler, want_mute);
}


static void
speaker_toggled_cb (GtkToggleButton *togglebutton,
                    CuiCallDisplay  *self)
{
  gboolean want_speaker;
  CuiAudioHandler *audio_handler;

  want_speaker = gtk_toggle_button_get_active (togglebutton);

  audio_handler = cui_get_default_audio_handler ();
  g_return_if_fail (audio_handler);
  cui_audio_handler_enable_speaker (audio_handler, want_speaker);

}


static void
output_clicked_cb (CuiCallDisplay *self,
                   GtkWidget      *row)
{
  g_autofree char *id = g_strdup (g_object_get_data (G_OBJECT (row), "output-id"));

  /* the selection makes a new list */
  gtk_popover_popdown (self->output_popover);
  cui_audio_handler_select_output (cui_get_default_audio_handler (), id);
}


static const char *
output_icon_name (CuiAudioOutputKind kind)
{
  switch (kind) {
  case CUI_AUDIO_OUTPUT_SPEAKER:
    return "audio-volume-high-symbolic";
  case CUI_AUDIO_OUTPUT_HEADSET:
    return "audio-headset-symbolic";
  case CUI_AUDIO_OUTPUT_EARPIECE:
  default:
    return "call-start-symbolic";
  }
}


static const char *
output_name (CuiAudioOutputKind kind)
{
  switch (kind) {
  case CUI_AUDIO_OUTPUT_SPEAKER:
    return _("Speaker");
  case CUI_AUDIO_OUTPUT_HEADSET:
    return _("Headset");
  case CUI_AUDIO_OUTPUT_EARPIECE:
  default:
    return _("Phone");
  }
}


static GtkWidget *
output_row_new (CuiCallDisplay *self,
                CuiAudioOutput *output)
{
  GtkWidget *row = gtk_button_new ();
  GtkWidget *box = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 12);
  GtkWidget *label = gtk_label_new (output_name (output->kind));
  GtkWidget *check = gtk_image_new_from_icon_name ("object-select-symbolic");

  gtk_widget_set_hexpand (label, TRUE);
  gtk_label_set_xalign (GTK_LABEL (label), 0);
  gtk_widget_set_opacity (check, output->active ? 1 : 0);
  gtk_box_append (GTK_BOX (box), gtk_image_new_from_icon_name (output_icon_name (output->kind)));
  gtk_box_append (GTK_BOX (box), label);
  gtk_box_append (GTK_BOX (box), check);
  gtk_button_set_child (GTK_BUTTON (row), box);
  gtk_widget_set_size_request (row, 200, 48);
  gtk_widget_add_css_class (row, "flat");
  gtk_accessible_update_state (GTK_ACCESSIBLE (row),
                               GTK_ACCESSIBLE_STATE_PRESSED,
                               output->active ? GTK_ACCESSIBLE_TRISTATE_TRUE : GTK_ACCESSIBLE_TRISTATE_FALSE,
                               -1);
  g_object_set_data_full (G_OBJECT (row), "output-id", g_strdup (output->id), g_free);
  g_signal_connect_swapped (row, "clicked", G_CALLBACK (output_clicked_cb), self);

  return row;
}


/* The microphone and the output are the same for all calls: show what the handler says */
static void
on_audio_changed (CuiCallDisplay *self)
{
  CuiAudioHandler *handler = cui_get_default_audio_handler ();
  g_autoptr (GPtrArray) outputs = NULL;
  gboolean headset = FALSE;
  gboolean muted;
  GtkWidget *child;

  if (!handler)
    return;

  muted = cui_audio_handler_get_mic_muted (handler);
  sync_toggle (self, self->mute, mute_toggled_cb, muted);
  gtk_image_set_from_icon_name (self->mute_icon,
                                muted ? "microphone-disabled-symbolic"
                                      : "microphone-sensitivity-high-symbolic");
  sync_toggle (self, self->speaker, speaker_toggled_cb,
               cui_audio_handler_get_speaker (handler));

  while ((child = gtk_widget_get_first_child (GTK_WIDGET (self->output_list))))
    gtk_box_remove (self->output_list, child);

  outputs = cui_audio_handler_get_outputs (handler);
  for (guint i = 0; i < outputs->len; i++) {
    CuiAudioOutput *output = g_ptr_array_index (outputs, i);

    headset |= output->kind == CUI_AUDIO_OUTPUT_HEADSET;
    gtk_box_append (self->output_list, output_row_new (self, output));
    if (output->active) {
      gtk_image_set_from_icon_name (self->output_icon, output_icon_name (output->kind));
      gtk_label_set_label (self->output_label, output_name (output->kind));
    }
  }

  /* earpiece and loudspeaker are a switch; with a headset there is something to choose */
  headset = headset && outputs->len > 1;
  gtk_widget_set_visible (GTK_WIDGET (self->output), headset);
  gtk_widget_set_visible (GTK_WIDGET (self->speaker), !headset);
}


static void
dial_pad_toggled_cb (GtkToggleButton *togglebutton,
                     CuiCallDisplay  *self)
{
  update_layout (self);

  if (gtk_toggle_button_get_active (togglebutton))
    gtk_widget_grab_focus (GTK_WIDGET (self->keypad_entry));
}


static void
hide_dial_pad_clicked_cb (CuiCallDisplay *self)
{
  gtk_toggle_button_set_active (self->dial_pad, FALSE);
}


static gboolean
on_escape (GtkWidget *widget,
           GVariant  *args,
           gpointer   data)
{
  CuiCallDisplay *self = CUI_CALL_DISPLAY (widget);

  if (!gtk_toggle_button_get_active (self->dial_pad))
    return FALSE;

  gtk_toggle_button_set_active (self->dial_pad, FALSE);
  return TRUE;
}


/* Tells the audio handler which kind of call the display has, as long as the call lasts */
static void
set_audio (CuiCallDisplay *self,
           CallAudio       audio)
{
  CuiAudioHandler *handler = cui_get_default_audio_handler ();
  CallAudio old = self->audio;

  if (old == audio)
    return;

  self->audio = audio;
  if (!handler)
    return;

  /* the new one first, else the last call would seem to be over */
  if (audio != CALL_AUDIO_NONE)
    cui_audio_handler_add_call (handler, audio == CALL_AUDIO_MODEM);
  if (old != CALL_AUDIO_NONE)
    cui_audio_handler_remove_call (handler, old == CALL_AUDIO_MODEM);
}


static void
on_snug_apply (CuiCallDisplay *self)
{
  self->is_snug = TRUE;
  update_layout (self);
}


static void
on_snug_unapply (CuiCallDisplay *self)
{
  self->is_snug = FALSE;
  update_layout (self);
}


static void
on_short_apply (CuiCallDisplay *self)
{
  self->is_short = TRUE;
  update_layout (self);
}


static void
on_short_unapply (CuiCallDisplay *self)
{
  self->is_short = FALSE;
  update_layout (self);
}


static void
on_wide_apply (CuiCallDisplay *self)
{
  self->is_wide = TRUE;
  update_layout (self);
}


static void
on_wide_unapply (CuiCallDisplay *self)
{
  self->is_wide = FALSE;
  update_layout (self);
}


static void
on_low_apply (CuiCallDisplay *self)
{
  self->is_wide = TRUE;
  self->is_low = TRUE;
  update_layout (self);
}


static void
on_low_unapply (CuiCallDisplay *self)
{
  self->is_wide = FALSE;
  self->is_low = FALSE;
  update_layout (self);
}


static void
set_pretty_time (CuiCallDisplay *self)
{
  gdouble elapsed;
  g_autofree char *duration = NULL;

  g_assert (CUI_IS_CALL_DISPLAY (self));
  g_assert (CUI_IS_CALL (self->call));

  elapsed = cui_call_get_active_time (self->call);
  duration = cui_call_format_duration (elapsed);

  gtk_label_set_label (self->status, duration);
}


static void
on_call_state_changed (CuiCallDisplay *self,
                       GParamSpec     *pspec,
                       CuiCall        *call)
{
  CuiCallState state;
  GtkLayoutChild *dial_pad_layout;
  gboolean can_hold;

  g_return_if_fail (CUI_IS_CALL_DISPLAY (self));
  g_return_if_fail (CUI_IS_CALL (call));

  state = cui_call_get_state (call);

  g_debug ("Call %p changed state to %s",
           call,
           cui_call_state_to_string (state));

  /* A new state is the answer to what was asked for, except for the end of the call: a call that
   * starts to ring while it is hung up is not hung up */
  if (!self->hang_up_time || state == CUI_CALL_STATE_DISCONNECTED) {
    reset_operation (self);
    show_message (self, NULL);
  }

  switch (state)
  {
  case CUI_CALL_STATE_ACTIVE:
  case CUI_CALL_STATE_CALLING:
  case CUI_CALL_STATE_HELD:
    set_audio (self, cui_call_get_call_type (call) == CUI_CALL_TYPE_CELLULAR ? CALL_AUDIO_MODEM
                                                                             : CALL_AUDIO_OTHER);
    break;

  case CUI_CALL_STATE_DISCONNECTED:
    set_audio (self, CALL_AUDIO_NONE);
    gtk_widget_set_sensitive (GTK_WIDGET (self), FALSE);
    break;

  case CUI_CALL_STATE_INCOMING:
    set_audio (self, CALL_AUDIO_NONE);
    break;

  case CUI_CALL_STATE_UNKNOWN:
  default:
    g_warn_if_reached ();
  }

  can_hold = cui_call_get_can_hold (call);
  gtk_widget_set_visible (GTK_WIDGET (self->hold), can_hold);
  gtk_widget_set_sensitive (GTK_WIDGET (self->hold), state != CUI_CALL_STATE_CALLING);
  sync_toggle (self, self->hold, hold_toggled_cb, state == CUI_CALL_STATE_HELD);
  dial_pad_layout = gtk_layout_manager_get_layout_child (gtk_widget_get_layout_manager (GTK_WIDGET (self->toggles)),
                                                         GTK_WIDGET (self->dial_pad));
  gtk_grid_layout_child_set_column_span (GTK_GRID_LAYOUT_CHILD (dial_pad_layout), can_hold ? 1 : 2);

  if (!self->hang_up_time) {
    if (state == CUI_CALL_STATE_ACTIVE)
      set_pretty_time (self);
    else
      gtk_label_set_label (self->status, cui_call_state_to_string (state));
  }

  update_layout (self);
}


/* A phone number has no letters: right-to-left text around it would put the "+" at its end and turn
 * the order of its groups around. The marks are for a label only, never for a number that is dialed. */
static char *
isolate_number (const char *number)
{
  return g_strconcat ("\u2066", number, "\u2069", NULL);
}


static void
on_update_contact_information (CuiCallDisplay *self)
{
  g_autofree char *isolated = NULL;
  const char *number;
  const char *display_name;
  gboolean show_initials;

  g_assert (CUI_IS_CALL_DISPLAY (self));
  g_assert (CUI_IS_CALL (self->call));

  number = cui_call_get_id (self->call);
  if (IS_NULL_OR_EMPTY (number))
    number = _("Unknown");
  else
    isolated = isolate_number (number);

  display_name = cui_call_get_display_name (self->call);
  if (IS_NULL_OR_EMPTY (display_name) == FALSE &&
      g_strcmp0 (number, display_name) != 0) {
    show_initials = TRUE;

    gtk_label_set_label (self->primary_contact_info, display_name);
    gtk_label_set_label (self->secondary_contact_info, isolated ? isolated : number);
  } else {
    show_initials = FALSE;

    gtk_label_set_label (self->primary_contact_info, isolated ? isolated : number);
    gtk_label_set_label (self->secondary_contact_info, "");
  }
  update_layout (self);

  adw_avatar_set_text (self->avatar, display_name);
  adw_avatar_set_show_initials (self->avatar, show_initials);
}


static void
on_time_updated (CuiCallDisplay *self)
{
  CuiCallState state;

  g_assert (CUI_IS_CALL_DISPLAY (self));
  g_assert (CUI_IS_CALL (self->call));

  state = cui_call_get_state (self->call);
  if (state != CUI_CALL_STATE_ACTIVE &&
      state != CUI_CALL_STATE_HELD) {
    g_warning ("Received timer update, but call is not active!");
    return;
  }

  /* We don't want to overwrite the status text if there
   * is an unfinished operation */
  if (self->hang_up_time || self->accepting)
    return;

  /* "Call held" says more than how long */
  if (state == CUI_CALL_STATE_ACTIVE)
    set_pretty_time (self);
}


static void
reset_ui (CuiCallDisplay *self)
{
  g_assert (CUI_IS_CALL_DISPLAY (self));

  g_debug ("Resetting UI");

  reset_operation (self);
  show_message (self, NULL);
  adw_avatar_set_custom_image (self->avatar, NULL);
  adw_avatar_set_text (self->avatar, "");
  gtk_label_set_label (self->primary_contact_info, "");
  gtk_label_set_label (self->secondary_contact_info, "");
  gtk_label_set_label (self->status, "");
  gtk_toggle_button_set_active (self->dial_pad, FALSE);
  update_layout (self);
}


static void
on_call_unrefed (CuiCallDisplay *self,
                 CuiCall        *call)
{
  g_assert (CUI_IS_CALL_DISPLAY (self));

  g_debug ("Dropping call %p", call);

  self->call = NULL;
  self->dtmf_bind = NULL;
  self->avatar_icon_bind = NULL;
  self->encryption_bind = NULL;
  set_audio (self, CALL_AUDIO_NONE);
  reset_ui (self);
  gtk_widget_set_sensitive (GTK_WIDGET (self), FALSE);
  g_object_notify_by_pspec (G_OBJECT (self), props[PROP_CALL]);
}


static void
cui_call_display_get_property (GObject    *object,
                               guint       property_id,
                               GValue     *value,
                               GParamSpec *pspec)
{
  CuiCallDisplay *self = CUI_CALL_DISPLAY (object);

  switch (property_id) {
  case PROP_CALL:
    g_value_set_object (value, self->call);
    break;
  default:
    G_OBJECT_WARN_INVALID_PROPERTY_ID (object, property_id, pspec);
    break;
  }
}

static void
cui_call_display_set_property (GObject      *object,
                               guint         property_id,
                               const GValue *value,
                               GParamSpec   *pspec)
{
  CuiCallDisplay *self = CUI_CALL_DISPLAY (object);

  switch (property_id) {
  case PROP_CALL:
    cui_call_display_set_call (self, g_value_get_object (value));
    break;
  default:
    G_OBJECT_WARN_INVALID_PROPERTY_ID (object, property_id, pspec);
    break;
  }
}


static void
block_delete_cb (GtkWidget *widget)
{
  g_signal_stop_emission_by_name (widget, "delete-text");
}


static void
insert_text_cb (GtkEditable    *editable,
                gchar          *text,
                gint            length,
                gint           *position,
                CuiCallDisplay *self)
{
  gint end_pos = -1;

  cui_call_send_dtmf (self->call, text);

  // Make sure that new chars are inserted at the end of the input
  *position = end_pos;
  g_signal_handlers_block_by_func (editable,
                                   (gpointer) insert_text_cb, self);
  gtk_editable_insert_text (editable, text, length, &end_pos);
  g_signal_handlers_unblock_by_func (editable,
                                     (gpointer) insert_text_cb, self);

  g_signal_stop_emission_by_name (editable, "insert-text");
}


static void
cui_call_display_dispose (GObject *object)
{
  CuiCallDisplay *self = CUI_CALL_DISPLAY (object);

  g_clear_handle_id (&self->timeout_id, g_source_remove);
  set_audio (self, CALL_AUDIO_NONE);

  if (self->call) {
    g_object_weak_unref (G_OBJECT (self->call), (GWeakNotify) on_call_unrefed, self);
    g_signal_handlers_disconnect_by_data (self->call, self);
    self->call = NULL;
  }

  adw_bin_set_child (ADW_BIN (self), NULL);

  G_OBJECT_CLASS (cui_call_display_parent_class)->dispose (object);
}


static void
cui_call_display_class_init (CuiCallDisplayClass *klass)
{
  GObjectClass *object_class = G_OBJECT_CLASS (klass);
  GtkWidgetClass *widget_class = GTK_WIDGET_CLASS (klass);

  object_class->get_property = cui_call_display_get_property;
  object_class->set_property = cui_call_display_set_property;

  object_class->dispose = cui_call_display_dispose;

  /**
   * CuiCallDisplay:call:
   *
   * An opaque handle to a call
   */
  props[PROP_CALL] = g_param_spec_object ("call",
                                          "",
                                          "",
                                          CUI_TYPE_CALL,
                                          G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS |
                                          G_PARAM_EXPLICIT_NOTIFY);

  g_object_class_install_properties (object_class, PROP_LAST_PROP, props);

  gtk_widget_class_set_template_from_resource (widget_class, "/org/gnome/CallUI/ui/cui-call-display.ui");
  gtk_widget_class_bind_template_child (widget_class, CuiCallDisplay, avatar);
  gtk_widget_class_bind_template_child (widget_class, CuiCallDisplay, breakpoint_bin);
  gtk_widget_class_bind_template_child (widget_class, CuiCallDisplay, call_info);
  gtk_widget_class_bind_template_child (widget_class, CuiCallDisplay, controls);
  gtk_widget_class_bind_template_child (widget_class, CuiCallDisplay, dial_pad);
  gtk_widget_class_bind_template_child (widget_class, CuiCallDisplay, encryption_indicator);
  gtk_widget_class_bind_template_child (widget_class, CuiCallDisplay, decline_waiting);
  gtk_widget_class_bind_template_child (widget_class, CuiCallDisplay, hang_up);
  gtk_widget_class_bind_template_child (widget_class, CuiCallDisplay, hang_up_and_answer);
  gtk_widget_class_bind_template_child (widget_class, CuiCallDisplay, hang_up_label);
  gtk_widget_class_bind_template_child (widget_class, CuiCallDisplay, hold);
  gtk_widget_class_bind_template_child (widget_class, CuiCallDisplay, hold_and_answer);
  gtk_widget_class_bind_template_child (widget_class, CuiCallDisplay, info_scroller);
  gtk_widget_class_bind_template_child (widget_class, CuiCallDisplay, keypad);
  gtk_widget_class_bind_template_child (widget_class, CuiCallDisplay, keypad_box);
  gtk_widget_class_bind_template_child (widget_class, CuiCallDisplay, keypad_entry);
  gtk_widget_class_bind_template_child (widget_class, CuiCallDisplay, low_breakpoint);
  gtk_widget_class_bind_template_child (widget_class, CuiCallDisplay, main_box);
  gtk_widget_class_bind_template_child (widget_class, CuiCallDisplay, message);
  gtk_widget_class_bind_template_child (widget_class, CuiCallDisplay, mute);
  gtk_widget_class_bind_template_child (widget_class, CuiCallDisplay, mute_icon);
  gtk_widget_class_bind_template_child (widget_class, CuiCallDisplay, output);
  gtk_widget_class_bind_template_child (widget_class, CuiCallDisplay, output_icon);
  gtk_widget_class_bind_template_child (widget_class, CuiCallDisplay, output_label);
  gtk_widget_class_bind_template_child (widget_class, CuiCallDisplay, output_list);
  gtk_widget_class_bind_template_child (widget_class, CuiCallDisplay, output_popover);
  gtk_widget_class_bind_template_child (widget_class, CuiCallDisplay, panel);
  gtk_widget_class_bind_template_child (widget_class, CuiCallDisplay, panel_box);
  gtk_widget_class_bind_template_child (widget_class, CuiCallDisplay, primary_contact_info);
  gtk_widget_class_bind_template_child (widget_class, CuiCallDisplay, secondary_contact_info);
  gtk_widget_class_bind_template_child (widget_class, CuiCallDisplay, short_breakpoint);
  gtk_widget_class_bind_template_child (widget_class, CuiCallDisplay, side);
  gtk_widget_class_bind_template_child (widget_class, CuiCallDisplay, slider);
  gtk_widget_class_bind_template_child (widget_class, CuiCallDisplay, snug_breakpoint);
  gtk_widget_class_bind_template_child (widget_class, CuiCallDisplay, speaker);
  gtk_widget_class_bind_template_child (widget_class, CuiCallDisplay, status);
  gtk_widget_class_bind_template_child (widget_class, CuiCallDisplay, toggles);
  gtk_widget_class_bind_template_child (widget_class, CuiCallDisplay, tones);
  gtk_widget_class_bind_template_child (widget_class, CuiCallDisplay, waiting_box);
  gtk_widget_class_bind_template_child (widget_class, CuiCallDisplay, wide_breakpoint);
  gtk_widget_class_bind_template_callback (widget_class, dial_pad_toggled_cb);
  gtk_widget_class_bind_template_callback (widget_class, hide_dial_pad_clicked_cb);
  gtk_widget_class_bind_template_callback (widget_class, hold_toggled_cb);
  gtk_widget_class_bind_template_callback (widget_class, mute_toggled_cb);
  gtk_widget_class_bind_template_callback (widget_class, on_answer_clicked);
  gtk_widget_class_bind_template_callback (widget_class, on_decline_waiting_clicked);
  gtk_widget_class_bind_template_callback (widget_class, on_hang_up_and_answer_clicked);
  gtk_widget_class_bind_template_callback (widget_class, on_hang_up_clicked);
  gtk_widget_class_bind_template_callback (widget_class, on_hold_and_answer_clicked);
  gtk_widget_class_bind_template_callback (widget_class, speaker_toggled_cb);

  gtk_widget_class_add_binding (widget_class, GDK_KEY_Escape, 0, on_escape, NULL);

  gtk_widget_class_set_css_name (widget_class, "cui-call-display");
}


static void
cui_call_display_init (CuiCallDisplay *self)
{
  CuiAudioHandler *handler = cui_get_default_audio_handler ();

  gtk_widget_init_template (GTK_WIDGET (self));

  cui_widget_only_tap (self->hold_and_answer);
  cui_widget_only_tap (self->hang_up_and_answer);
  cui_widget_only_tap (self->decline_waiting);

  g_signal_connect_swapped (self->snug_breakpoint, "apply", G_CALLBACK (on_snug_apply), self);
  g_signal_connect_swapped (self->snug_breakpoint, "unapply", G_CALLBACK (on_snug_unapply), self);
  g_signal_connect_swapped (self->short_breakpoint, "apply", G_CALLBACK (on_short_apply), self);
  g_signal_connect_swapped (self->short_breakpoint, "unapply", G_CALLBACK (on_short_unapply), self);
  g_signal_connect_swapped (self->wide_breakpoint, "apply", G_CALLBACK (on_wide_apply), self);
  g_signal_connect_swapped (self->wide_breakpoint, "unapply", G_CALLBACK (on_wide_unapply), self);
  g_signal_connect_swapped (self->low_breakpoint, "apply", G_CALLBACK (on_low_apply), self);
  g_signal_connect_swapped (self->low_breakpoint, "unapply", G_CALLBACK (on_low_unapply), self);

  if (handler) {
    g_signal_connect_object (handler, "changed",
                             G_CALLBACK (on_audio_changed), self,
                             G_CONNECT_SWAPPED);
    on_audio_changed (self);
  }
  reset_operation (self);

  g_signal_connect (gtk_editable_get_delegate (GTK_EDITABLE (self->keypad_entry)),
                            "insert-text",
                            G_CALLBACK (insert_text_cb),
                            self);
  g_signal_connect (gtk_editable_get_delegate (GTK_EDITABLE (self->keypad_entry)),
                            "delete-text",
                            G_CALLBACK (block_delete_cb),
                            self);
}

/**
 * cui_call_display_new:
 * @call: The call this #CuiCalLDisplay handles
 *
 * Creates a new #CuiCallDisplay.
 * Returns: the new #CuiCalLDisplay
 */
CuiCallDisplay *
cui_call_display_new (CuiCall *call)
{
  return g_object_new (CUI_TYPE_CALL_DISPLAY,
                       "call", call,
                       NULL);
}


/**
 * cui_call_display_show_message:
 * @self: The call display
 * @message: (nullable): What to tell the user, or %NULL to take a message away
 *
 * Shows a message above the button to hang up, until the call's state changes
 * or the user does something. Use this instead of a toast, which would cover
 * the button.
 */
void
cui_call_display_show_message (CuiCallDisplay *self, const char *message)
{
  g_return_if_fail (CUI_IS_CALL_DISPLAY (self));

  show_message (self, message);
}


/**
 * cui_call_display_set_waiting:
 * @self: The call display
 * @waiting: Whether there is an active call while this one rings
 * @can_hold: Whether that call can be put on hold
 *
 * With an active call, answering means to choose what becomes of that one: while the call rings there are
 * buttons that say so, instead of the slider. The app has to know, as the display has only its own call.
 */
void
cui_call_display_set_waiting (CuiCallDisplay *self,
                              gboolean        waiting,
                              gboolean        can_hold)
{
  g_return_if_fail (CUI_IS_CALL_DISPLAY (self));

  self->waiting = !!waiting;
  gtk_widget_set_visible (self->hold_and_answer, can_hold);
  update_layout (self);
}


/**
 * cui_call_display_get_call:
 * @self: The call display
 *
 * Returns the current [iface@CuiCall]
 * Returns: (transfer none) (nullable): The current [iface@CuiCall].
 */
CuiCall *
cui_call_display_get_call (CuiCallDisplay *self)
{
  g_return_val_if_fail (CUI_IS_CALL_DISPLAY (self), NULL);

  return self->call;
}

/**
 * cui_call_display_set_call:
 * @self: The call display
 * @call: (nullable): The current call
 *
 * Set a [iface@CuiCall]. The current call will be removed form the display and the
 * new call displayed instead.
 */
void
cui_call_display_set_call (CuiCallDisplay *self, CuiCall *call)
{
  g_return_if_fail (CUI_IS_CALL_DISPLAY (self));
  g_return_if_fail (CUI_IS_CALL (call) || call == NULL);

  if (self->call == call)
    return;

  if (self->call != NULL) {
    g_object_weak_unref (G_OBJECT (self->call), (GWeakNotify) on_call_unrefed, self);
    g_signal_handlers_disconnect_by_data (self->call, self);
    g_clear_pointer (&self->dtmf_bind, g_binding_unbind);
    g_clear_pointer (&self->avatar_icon_bind, g_binding_unbind);
    g_clear_pointer (&self->encryption_bind, g_binding_unbind);
  }

  reset_ui (self);

  self->call = call;
  gtk_widget_set_sensitive (GTK_WIDGET (self), !!self->call);

  if (self->call == NULL) {
    set_audio (self, CALL_AUDIO_NONE);
    update_layout (self);
    g_object_notify_by_pspec (G_OBJECT (self), props[PROP_CALL]);
    return;
  }

  g_object_weak_ref (G_OBJECT (call),
                     (GWeakNotify) on_call_unrefed,
                     self);

  g_signal_connect_object (call,
                           "notify::display-name",
                           G_CALLBACK (on_update_contact_information),
                           self,
                           G_CONNECT_SWAPPED);
  on_update_contact_information (self);

  g_signal_connect_object (call, "notify::state",
                           G_CALLBACK (on_call_state_changed),
                           self,
                           G_CONNECT_SWAPPED);
  on_call_state_changed (self, NULL, call);

  g_signal_connect_object (call, "notify::active-time",
                           G_CALLBACK (on_time_updated),
                           self,
                           G_CONNECT_SWAPPED);

  g_signal_connect_object (call, "operation-failed",
                           G_CALLBACK (on_operation_failed),
                           self,
                           G_CONNECT_SWAPPED);

  self->dtmf_bind = g_object_bind_property (call,
                                            "can-dtmf",
                                            self->dial_pad,
                                            "sensitive",
                                            G_BINDING_SYNC_CREATE);

  self->avatar_icon_bind = g_object_bind_property (call,
                                                   "avatar-icon",
                                                   self->avatar,
                                                   "custom-image",
                                                   G_BINDING_SYNC_CREATE);
  self->encryption_bind = g_object_bind_property (call,
                                                  "encrypted",
                                                  self->encryption_indicator,
                                                  "encrypted",
                                                  G_BINDING_SYNC_CREATE);

  g_object_notify_by_pspec (G_OBJECT (self), props[PROP_CALL]);
}
