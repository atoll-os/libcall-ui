/*
 * Copyright (C) 2021 Purism SPC
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 *
 * Author: Thomas Booker <tw.booker@outlook.com>
 *
 * Based on calls-new-call-box by
 * Adrien Plazas <adrien.plazas@puri.sm>
 */

#include "cui-config.h"

#include "cui-dialpad.h"
#include "cui-keypad.h"

#include <adwaita.h>
#include <glib.h>
#include <glib/gi18n-lib.h>
#include <libcallaudio.h>

#define IS_NULL_OR_EMPTY(x)  ((x) == NULL || (x)[0] == '\0')

/**
 * CuiDialpad:
 *
 * A simple dial pad to enter phone numbers.
 *
 */

enum {
  PROP_0,
  PROP_NUMBER,
  PROP_WIDE,
  PROP_EXTRA_CHILD,
  PROP_LAST_PROP,
};
static GParamSpec *props[PROP_LAST_PROP];

enum {
  DIALED = 0,
  LAST_SIGNAL,
};
static guint signals[LAST_SIGNAL];


struct _CuiDialpad {
  AdwBin               parent_instance;

  AdwClamp            *clamp;
  GtkBox              *box;
  GtkBox              *side;
  GtkWidget           *control_box;
  GtkWidget           *extra_child;
  GtkEntry            *keypad_entry;
  CuiKeypad           *keypad;
  GtkButton           *dial;
  GtkButton           *backspace;

  gboolean             wide;
};

G_DEFINE_TYPE (CuiDialpad, cui_dialpad, ADW_TYPE_BIN);

static void
cui_dialpad_get_property (GObject    *object,
                          guint       property_id,
                          GValue     *value,
                          GParamSpec *pspec)
{
  CuiDialpad *self = CUI_DIALPAD (object);

  switch (property_id) {
  case PROP_NUMBER:
    g_value_set_string (value, cui_dialpad_get_number (self));
    break;
  case PROP_WIDE:
    g_value_set_boolean (value, cui_dialpad_get_wide (self));
    break;
  case PROP_EXTRA_CHILD:
    g_value_set_object (value, cui_dialpad_get_extra_child (self));
    break;
  default:
    G_OBJECT_WARN_INVALID_PROPERTY_ID (object, property_id, pspec);
    break;
  }
}

static void
cui_dialpad_set_property (GObject      *object,
                          guint         property_id,
                          const GValue *value,
                          GParamSpec   *pspec)
{
  CuiDialpad *self = CUI_DIALPAD (object);

  switch (property_id) {
  case PROP_NUMBER:
    cui_dialpad_set_number (self, g_value_get_string (value));
    break;
  case PROP_WIDE:
    cui_dialpad_set_wide (self, g_value_get_boolean (value));
    break;
  case PROP_EXTRA_CHILD:
    cui_dialpad_set_extra_child (self, g_value_get_object (value));
    break;
  default:
    G_OBJECT_WARN_INVALID_PROPERTY_ID (object, property_id, pspec);
    break;
  }
}

/* this handler is used both when the dial button is clicked or "enter" pressed on the entry */
static void
dial_clicked_or_activated_cb (CuiDialpad *self)
{
  GtkEntry *entry = cui_keypad_get_entry (self->keypad);
  const char *text = gtk_editable_get_text (GTK_EDITABLE (entry));

  g_signal_emit (self, signals[DIALED], 0, text);
}

static void
backspace_clicked_cb (CuiDialpad *self)
{
  GtkEntry *entry = cui_keypad_get_entry (self->keypad);
  const char* text = gtk_editable_get_text (GTK_EDITABLE (entry));
  unsigned long len = strlen(text);

  if (len > 0) {
    gtk_editable_delete_text (GTK_EDITABLE (entry), len - 1, len);
  }
}

static void
long_press_backspace_cb (CuiDialpad *self)
{
  GtkEntry *entry = cui_keypad_get_entry (self->keypad);

  gtk_editable_delete_text (GTK_EDITABLE (entry), 0, -1);
}


static void
number_changed_cb (CuiDialpad *self)
{
  g_object_notify_by_pspec (G_OBJECT (self), props[PROP_NUMBER]);
}


static void
cui_dialpad_dispose (GObject *object)
{
  CuiDialpad *self = CUI_DIALPAD (object);

  GtkWidget *clamp = GTK_WIDGET (self->clamp);
  self->extra_child = NULL;
  g_clear_pointer (&clamp, gtk_widget_unparent);

  G_OBJECT_CLASS (cui_dialpad_parent_class)->dispose (object);
}


static void
cui_dialpad_class_init (CuiDialpadClass *klass)
{
  GObjectClass *object_class = G_OBJECT_CLASS (klass);
  GtkWidgetClass *widget_class = GTK_WIDGET_CLASS (klass);

  object_class->get_property = cui_dialpad_get_property;
  object_class->set_property = cui_dialpad_set_property;

  object_class->dispose = cui_dialpad_dispose;

  signals[DIALED] =
    g_signal_new ("dialed",
                  G_TYPE_FROM_CLASS (klass),
                  G_SIGNAL_RUN_LAST,
                  0,
                  NULL, NULL, NULL,
                  G_TYPE_NONE,
                  1,
                  G_TYPE_STRING);

  /**
   * CuiDialpad:number:
   *
   * The current number in the dialpad
   */
  props[PROP_NUMBER] = g_param_spec_string ("number",
                                            "phone number",
                                            "phone number to dial",
                                            "",
                                            G_PARAM_READWRITE);

  /**
   * CuiDialpad:wide:
   *
   * Whether the number and the button that dials are beside the keys instead of above and below them,
   * as on a phone on its side
   */
  props[PROP_WIDE] = g_param_spec_boolean ("wide",
                                           "",
                                           "",
                                           FALSE,
                                           G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS |
                                           G_PARAM_EXPLICIT_NOTIFY);

  /**
   * CuiDialpad:extra-child:
   *
   * A widget above the number, such as contacts that fit it
   */
  props[PROP_EXTRA_CHILD] = g_param_spec_object ("extra-child",
                                                 "",
                                                 "",
                                                 GTK_TYPE_WIDGET,
                                                 G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS |
                                                 G_PARAM_EXPLICIT_NOTIFY);

  g_object_class_install_properties (object_class, PROP_LAST_PROP, props);

  gtk_widget_class_set_template_from_resource (widget_class, "/org/gnome/CallUI/ui/cui-dialpad.ui");

  gtk_widget_class_bind_template_child (widget_class, CuiDialpad, box);
  gtk_widget_class_bind_template_child (widget_class, CuiDialpad, clamp);
  gtk_widget_class_bind_template_child (widget_class, CuiDialpad, control_box);
  gtk_widget_class_bind_template_child (widget_class, CuiDialpad, keypad);
  gtk_widget_class_bind_template_child (widget_class, CuiDialpad, keypad_entry);
  gtk_widget_class_bind_template_child (widget_class, CuiDialpad, side);
  gtk_widget_class_bind_template_child (widget_class, CuiDialpad, dial);
  gtk_widget_class_bind_template_child (widget_class, CuiDialpad, backspace);
  gtk_widget_class_bind_template_callback (widget_class, dial_clicked_or_activated_cb);
  gtk_widget_class_bind_template_callback (widget_class, backspace_clicked_cb);
  gtk_widget_class_bind_template_callback (widget_class, long_press_backspace_cb);

  gtk_widget_class_set_css_name (widget_class, "cui-dialpad");
}


/* How far a finger may move and still tap */
#define TAP_DISTANCE 16


static void
on_finger_moved (GtkGestureDrag *gesture,
                 double          x,
                 double          y,
                 gpointer        unused)
{
  /* the button gives up */
  if (x * x + y * y > TAP_DISTANCE * TAP_DISTANCE)
    gtk_gesture_set_state (GTK_GESTURE (gesture), GTK_EVENT_SEQUENCE_CLAIMED);
}


/* For GTK a finger taps as long as it leaves the glass above the widget where it came down, however far
 * it moved in between. The button that calls is wide enough for a swipe, and that must not call. */
static void
only_tap (GtkWidget *widget)
{
  GtkGesture *gesture = gtk_gesture_drag_new ();

  gtk_gesture_single_set_touch_only (GTK_GESTURE_SINGLE (gesture), TRUE);
  gtk_event_controller_set_propagation_phase (GTK_EVENT_CONTROLLER (gesture), GTK_PHASE_CAPTURE);
  g_signal_connect (gesture, "drag-update", G_CALLBACK (on_finger_moved), NULL);
  gtk_widget_add_controller (widget, GTK_EVENT_CONTROLLER (gesture));
}


static void
cui_dialpad_init (CuiDialpad *self)
{
  GtkGesture *gesture = gtk_gesture_long_press_new ();
  g_signal_connect_swapped (gesture, "pressed", G_CALLBACK (long_press_backspace_cb), self);

  gtk_widget_init_template (GTK_WIDGET (self));

  gtk_widget_add_controller (GTK_WIDGET (self->backspace), GTK_EVENT_CONTROLLER (gesture));
  only_tap (GTK_WIDGET (self->dial));

  g_signal_connect_object (self->keypad_entry, "changed",
                           G_CALLBACK (number_changed_cb), self, G_CONNECT_SWAPPED);
}

/**
 * cui_dialpad_new:
 *
 * Creates a new #CuiDialpad.
 * Returns: the new #CuiDialpad
 */
CuiDialpad *
cui_dialpad_new (void)
{
  return g_object_new (CUI_TYPE_DIALPAD,
                       NULL);
}

/**
 * cui_dialpad_get_number:
 * @self: The dialpad
 *
 * Gets the current number in the dialpad
 *
 * Returns: the current number
 */
const char *
cui_dialpad_get_number (CuiDialpad *self)
{
  g_return_val_if_fail (CUI_IS_DIALPAD (self), NULL);

  return gtk_editable_get_text (GTK_EDITABLE (self->keypad_entry));
}

/**
 * cui_dialpad_set_number:
 * @self: The dialpad
 * @number: The number to set
 *
 * Sets the current number in the dialpad
 */
void
cui_dialpad_set_number (CuiDialpad *self, const char *number)
{
  g_return_if_fail (CUI_IS_DIALPAD (self));

  gtk_editable_set_text (GTK_EDITABLE (self->keypad_entry), number);
}


/**
 * cui_dialpad_set_wide:
 * @self: The dialpad
 * @wide: Whether the number is beside the keys
 *
 * Puts the number and the button that dials beside the keys instead of above and below them, and makes
 * the keys lower: all of them are then visible on a phone on its side.
 */
void
cui_dialpad_set_wide (CuiDialpad *self,
                      gboolean    wide)
{
  g_return_if_fail (CUI_IS_DIALPAD (self));

  wide = !!wide;
  if (self->wide == wide)
    return;

  self->wide = wide;
  adw_clamp_set_maximum_size (self->clamp, wide ? 800 : 360);
  adw_clamp_set_tightening_threshold (self->clamp, wide ? 800 : 360);
  gtk_orientable_set_orientation (GTK_ORIENTABLE (self->box),
                                  wide ? GTK_ORIENTATION_HORIZONTAL : GTK_ORIENTATION_VERTICAL);
  gtk_box_set_homogeneous (self->box, wide);
  gtk_box_set_spacing (self->box, wide ? 24 : 0);
  gtk_widget_set_margin_top (self->control_box, wide ? 12 : 0);

  cui_keypad_set_compact (self->keypad, wide);
  gtk_widget_set_margin_top (GTK_WIDGET (self->keypad), wide ? 0 : 12);
  gtk_widget_set_margin_bottom (GTK_WIDGET (self->keypad), wide ? 0 : 12);
  gtk_widget_set_valign (GTK_WIDGET (self->keypad), wide ? GTK_ALIGN_END : GTK_ALIGN_FILL);

  g_object_ref (self->control_box);
  gtk_box_remove (GTK_BOX (gtk_widget_get_parent (self->control_box)), self->control_box);
  gtk_box_append (wide ? self->side : self->box, self->control_box);
  g_object_unref (self->control_box);

  g_object_notify_by_pspec (G_OBJECT (self), props[PROP_WIDE]);
}


/**
 * cui_dialpad_get_wide:
 * @self: The dialpad
 *
 * Returns: whether the number is beside the keys, see cui_dialpad_set_wide()
 */
gboolean
cui_dialpad_get_wide (CuiDialpad *self)
{
  g_return_val_if_fail (CUI_IS_DIALPAD (self), FALSE);

  return self->wide;
}


/**
 * cui_dialpad_set_extra_child:
 * @self: The dialpad
 * @child: (nullable): A widget
 *
 * Sets the widget above the number, such as contacts that fit it.
 */
void
cui_dialpad_set_extra_child (CuiDialpad *self,
                             GtkWidget  *child)
{
  g_return_if_fail (CUI_IS_DIALPAD (self));
  g_return_if_fail (child == NULL || GTK_IS_WIDGET (child));

  if (self->extra_child == child)
    return;

  if (self->extra_child)
    gtk_box_remove (self->side, self->extra_child);
  self->extra_child = child;
  if (child)
    gtk_box_prepend (self->side, child);

  g_object_notify_by_pspec (G_OBJECT (self), props[PROP_EXTRA_CHILD]);
}


/**
 * cui_dialpad_get_extra_child:
 * @self: The dialpad
 *
 * Returns: (nullable) (transfer none): the widget above the number
 */
GtkWidget *
cui_dialpad_get_extra_child (CuiDialpad *self)
{
  g_return_val_if_fail (CUI_IS_DIALPAD (self), NULL);

  return self->extra_child;
}
