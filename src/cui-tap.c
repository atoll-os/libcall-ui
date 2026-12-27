/*
 * Copyright (C) 2026 The Atoll authors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "cui-tap-private.h"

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
void
cui_widget_only_tap (GtkWidget *widget)
{
  GtkGesture *gesture = gtk_gesture_drag_new ();

  gtk_gesture_single_set_touch_only (GTK_GESTURE_SINGLE (gesture), TRUE);
  gtk_event_controller_set_propagation_phase (GTK_EVENT_CONTROLLER (gesture), GTK_PHASE_CAPTURE);
  g_signal_connect (gesture, "drag-update", G_CALLBACK (on_finger_moved), NULL);
  gtk_widget_add_controller (widget, GTK_EVENT_CONTROLLER (gesture));
}
