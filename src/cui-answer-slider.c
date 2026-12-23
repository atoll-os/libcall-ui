/*
 * Copyright (C) 2026 The Atoll authors
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */

#include "cui-config.h"

#include "cui-answer-slider-private.h"

#include <adwaita.h>
#include <glib/gi18n-lib.h>
#include <math.h>

/*
 * CuiAnswerSlider:
 *
 * Answers or declines an incoming call. A finger drags the handle in the middle to one of the two
 * buttons: a touch alone (a pocket, a cheek, a finger that was about to touch something else when
 * the call came) does nothing. Whoever cannot drag taps a button twice; the first tap says so.
 *
 * With a mouse, a keyboard or a screen reader the buttons are plain buttons.
 */

/* the hint is not read as a part of the buttons */
#define SPACING 12
/* at least, between the handle and a button */
#define GAP 6
/* the smallest a word on a button gets, compared to the text size of the system */
#define MIN_LABEL_SCALE 0.35
/* how much of the way to a button is enough */
#define THRESHOLD 0.75
/* a touch that moves less is a tap */
#define TAP_SLOP 16
/* the second tap: not the bounce of the first one, and not a different touch later */
#define SECOND_TAP_MIN (300 * G_TIME_SPAN_MILLISECOND)
#define SECOND_TAP_MAX (4 * G_TIME_SPAN_SECOND)
/* a finger that is on its way when the call appears was meant for something else */
#define GRACE (500 * G_TIME_SPAN_MILLISECOND)

enum {
  ANSWER,
  DECLINE,
  N_SIGNALS
};
static guint signals[N_SIGNALS];

struct _CuiAnswerSlider {
  GtkWidget      parent_instance;

  GtkWidget     *hint;
  GtkWidget     *decline;
  GtkWidget     *answer;
  GtkWidget     *handle;

  AdwAnimation  *animation;

  double         offset;  /* of the handle from the middle, > 0 is towards the end */
  double         travel;  /* from the middle to a button */
  gboolean       sliding;
  GtkWidget     *touched; /* the button the touch is on */
  GtkWidget     *tapped;  /* the button of the first tap */
  gint64         tap_time;
  gint64         map_time;
  gboolean       compact;
};

G_DEFINE_TYPE (CuiAnswerSlider, cui_answer_slider, GTK_TYPE_WIDGET)


static void
set_hint (CuiAnswerSlider *self,
          const char      *text)
{
  if (g_strcmp0 (gtk_label_get_label (GTK_LABEL (self->hint)), text) == 0)
    return;

  gtk_label_set_label (GTK_LABEL (self->hint), text);
}


/* What sliding does is seen in the buttons and the handle; what a tap does is not */
static void
update_hint_visible (CuiAnswerSlider *self)
{
  gtk_widget_set_visible (self->hint, !self->compact || self->tapped != NULL);
}


static gboolean
is_rtl (CuiAnswerSlider *self)
{
  return gtk_widget_get_direction (GTK_WIDGET (self)) == GTK_TEXT_DIR_RTL;
}


static void
set_offset (double           offset,
            CuiAnswerSlider *self)
{
  double reach = self->travel * THRESHOLD;

  self->offset = CLAMP (offset, -self->travel, self->travel);

  /* the button the handle would press if it was let go now */
  if (self->offset >= reach && self->travel > 0)
    gtk_widget_add_css_class (self->answer, "reached");
  else
    gtk_widget_remove_css_class (self->answer, "reached");

  if (self->offset <= -reach && self->travel > 0)
    gtk_widget_add_css_class (self->decline, "reached");
  else
    gtk_widget_remove_css_class (self->decline, "reached");

  gtk_widget_queue_allocate (GTK_WIDGET (self));
}


static void
spring_back (CuiAnswerSlider *self)
{
  adw_spring_animation_set_value_from (ADW_SPRING_ANIMATION (self->animation), self->offset);
  adw_animation_play (self->animation);
}


static void
activate (CuiAnswerSlider *self,
          GtkWidget       *button)
{
  self->tapped = NULL;
  update_hint_visible (self);
  g_signal_emit (self, signals[button == self->answer ? ANSWER : DECLINE], 0);
}


static gboolean
contains (CuiAnswerSlider *self,
          GtkWidget       *child,
          double           x,
          double           y)
{
  graphene_rect_t bounds;

  return gtk_widget_compute_bounds (child, GTK_WIDGET (self), &bounds) &&
         graphene_rect_contains_point (&bounds, &GRAPHENE_POINT_INIT (x, y));
}


/* Returns whether the drag is the slider's; if not, the buttons get the click */
gboolean
cui_answer_slider_drag_begin (CuiAnswerSlider *self,
                              double           x,
                              double           y,
                              gboolean         touch,
                              gint64           time)
{
  gboolean on_handle = contains (self, self->handle, x, y);

  self->sliding = FALSE;
  self->touched = NULL;

  if (!touch && !on_handle)
    return FALSE;

  if (touch && time - self->map_time < GRACE)
    return TRUE;

  if (on_handle) {
    adw_animation_pause (self->animation);
    self->sliding = TRUE;
  } else if (contains (self, self->answer, x, y)) {
    self->touched = self->answer;
  } else if (contains (self, self->decline, x, y)) {
    self->touched = self->decline;
  }

  return TRUE;
}


void
cui_answer_slider_drag_update (CuiAnswerSlider *self,
                               double           dx,
                               double           dy)
{
  if (self->sliding)
    set_offset (is_rtl (self) ? -dx : dx, self);
}


void
cui_answer_slider_drag_end (CuiAnswerSlider *self,
                            double           dx,
                            double           dy,
                            gint64           time)
{
  GtkWidget *touched = g_steal_pointer (&self->touched);

  if (self->sliding) {
    self->sliding = FALSE;
    set_offset (is_rtl (self) ? -dx : dx, self);

    if (self->travel > 0 && ABS (self->offset) >= self->travel * THRESHOLD)
      activate (self, self->offset > 0 ? self->answer : self->decline);
    else
      spring_back (self);
    return;
  }

  if (!touched || ABS (dx) > TAP_SLOP || ABS (dy) > TAP_SLOP)
    return;

  if (self->tapped == touched && time - self->tap_time <= SECOND_TAP_MAX) {
    if (time - self->tap_time >= SECOND_TAP_MIN)
      activate (self, touched);
    return;
  }

  self->tapped = touched;
  self->tap_time = time;
  set_hint (self, touched == self->answer ? _("Tap again to answer, or slide")
                                          : _("Tap again to decline, or slide"));
  update_hint_visible (self);
}


/* Without the hint, where there is little height */
void
cui_answer_slider_set_compact (CuiAnswerSlider *self,
                               gboolean         compact)
{
  g_return_if_fail (CUI_IS_ANSWER_SLIDER (self));

  self->compact = compact;
  update_hint_visible (self);
}


/* Back to how it was when the call came in */
void
cui_answer_slider_reset (CuiAnswerSlider *self)
{
  g_return_if_fail (CUI_IS_ANSWER_SLIDER (self));

  self->sliding = FALSE;
  self->touched = NULL;
  self->tapped = NULL;
  adw_animation_pause (self->animation);
  set_offset (0, self);
  set_hint (self, _("Slide to answer or decline"));
  update_hint_visible (self);
}


static void
on_drag_begin (GtkGestureDrag  *gesture,
               double           x,
               double           y,
               CuiAnswerSlider *self)
{
  GdkDevice *device = gtk_event_controller_get_current_event_device (GTK_EVENT_CONTROLLER (gesture));
  gboolean touch = device && gdk_device_get_source (device) == GDK_SOURCE_TOUCHSCREEN;

  gtk_gesture_set_state (GTK_GESTURE (gesture),
                         cui_answer_slider_drag_begin (self, x, y, touch, g_get_monotonic_time ()) ?
                         GTK_EVENT_SEQUENCE_CLAIMED : GTK_EVENT_SEQUENCE_DENIED);
}


static void
on_drag_update (GtkGestureDrag  *gesture,
                double           dx,
                double           dy,
                CuiAnswerSlider *self)
{
  cui_answer_slider_drag_update (self, dx, dy);
}


static void
on_drag_end (GtkGestureDrag  *gesture,
             double           dx,
             double           dy,
             CuiAnswerSlider *self)
{
  /* after a cancel, which let go of the handle already, this does nothing */
  cui_answer_slider_drag_end (self, dx, dy, g_get_monotonic_time ());
}


static void
on_cancel (GtkGesture       *gesture,
           GdkEventSequence *sequence,
           CuiAnswerSlider  *self)
{
  cui_answer_slider_reset (self);
}


static void
on_button_clicked (CuiAnswerSlider *self,
                   GtkWidget       *button)
{
  activate (self, button);
}


/* Both buttons are as wide as the wider one, unless @width is too small for that: then their labels
 * get smaller */
static void
track_size (CuiAnswerSlider *self,
            int              width,
            int             *min_width,
            int             *button_width,
            int             *height)
{
  int decline, answer, decline_min, answer_min, handle, min;

  gtk_widget_measure (self->decline, GTK_ORIENTATION_HORIZONTAL, -1, &decline_min, &decline, NULL, NULL);
  gtk_widget_measure (self->answer, GTK_ORIENTATION_HORIZONTAL, -1, &answer_min, &answer, NULL, NULL);
  gtk_widget_measure (self->handle, GTK_ORIENTATION_HORIZONTAL, -1, &handle, NULL, NULL, NULL);
  min = MAX (decline_min, answer_min);
  *button_width = MAX (decline, answer);
  if (width >= 0)
    *button_width = CLAMP ((width - handle - 2 * GAP) / 2, min, *button_width);
  *min_width = 2 * min + handle + 2 * GAP;

  gtk_widget_measure (self->decline, GTK_ORIENTATION_VERTICAL, -1, &decline, NULL, NULL, NULL);
  gtk_widget_measure (self->answer, GTK_ORIENTATION_VERTICAL, -1, &answer, NULL, NULL, NULL);
  gtk_widget_measure (self->handle, GTK_ORIENTATION_VERTICAL, -1, &min, NULL, NULL, NULL);
  *height = MAX (min, MAX (decline, answer));
}


static GtkSizeRequestMode
cui_answer_slider_get_request_mode (GtkWidget *widget)
{
  /* the hint wraps */
  return GTK_SIZE_REQUEST_HEIGHT_FOR_WIDTH;
}


static void
cui_answer_slider_measure (GtkWidget      *widget,
                           GtkOrientation  orientation,
                           int             for_size,
                           int            *minimum,
                           int            *natural,
                           int            *minimum_baseline,
                           int            *natural_baseline)
{
  CuiAnswerSlider *self = CUI_ANSWER_SLIDER (widget);
  int width, button_width, height, hint_min = 0, hint_nat = 0;
  gboolean hint = gtk_widget_should_layout (self->hint);

  track_size (self, -1, &width, &button_width, &height);
  if (hint)
    gtk_widget_measure (self->hint, orientation, orientation == GTK_ORIENTATION_VERTICAL ? for_size : -1,
                        &hint_min, &hint_nat, NULL, NULL);

  if (orientation == GTK_ORIENTATION_HORIZONTAL) {
    *minimum = MAX (width, hint_min);
    *natural = MAX (*minimum, 328);
  } else {
    *minimum = height + (hint ? SPACING + hint_min : 0);
    *natural = height + (hint ? SPACING + hint_nat : 0);
  }
}


static void
cui_answer_slider_size_allocate (GtkWidget *widget,
                                 int        width,
                                 int        height,
                                 int        baseline)
{
  CuiAnswerSlider *self = CUI_ANSWER_SLIDER (widget);
  gboolean rtl = is_rtl (self);
  int min_width, button_width, track, handle, y;
  double x;

  track_size (self, width, &min_width, &button_width, &track);
  gtk_widget_measure (self->handle, GTK_ORIENTATION_HORIZONTAL, -1, &handle, NULL, NULL, NULL);
  y = height - track;

  if (gtk_widget_should_layout (self->hint))
    gtk_widget_size_allocate (self->hint, &(GtkAllocation) { 0, 0, width, y - SPACING }, -1);
  gtk_widget_size_allocate (self->decline,
                            &(GtkAllocation) { rtl ? width - button_width : 0, y, button_width, track }, -1);
  gtk_widget_size_allocate (self->answer,
                            &(GtkAllocation) { rtl ? 0 : width - button_width, y, button_width, track }, -1);

  self->travel = MAX (0, (width - button_width) / 2.0);
  x = (width - handle) / 2.0 + (rtl ? -self->offset : self->offset);
  gtk_widget_allocate (self->handle, handle, handle, -1,
                       gsk_transform_translate (NULL, &GRAPHENE_POINT_INIT (x, y + (track - handle) / 2.0)));
}


static void
cui_answer_slider_map (GtkWidget *widget)
{
  CuiAnswerSlider *self = CUI_ANSWER_SLIDER (widget);

  GTK_WIDGET_CLASS (cui_answer_slider_parent_class)->map (widget);

  self->map_time = g_get_monotonic_time ();
}


static void
cui_answer_slider_dispose (GObject *object)
{
  CuiAnswerSlider *self = CUI_ANSWER_SLIDER (object);

  g_clear_object (&self->animation);
  g_clear_pointer (&self->hint, gtk_widget_unparent);
  g_clear_pointer (&self->decline, gtk_widget_unparent);
  g_clear_pointer (&self->answer, gtk_widget_unparent);
  g_clear_pointer (&self->handle, gtk_widget_unparent);

  G_OBJECT_CLASS (cui_answer_slider_parent_class)->dispose (object);
}


static void
cui_answer_slider_class_init (CuiAnswerSliderClass *klass)
{
  GObjectClass *object_class = G_OBJECT_CLASS (klass);
  GtkWidgetClass *widget_class = GTK_WIDGET_CLASS (klass);

  object_class->dispose = cui_answer_slider_dispose;
  widget_class->get_request_mode = cui_answer_slider_get_request_mode;
  widget_class->measure = cui_answer_slider_measure;
  widget_class->size_allocate = cui_answer_slider_size_allocate;
  widget_class->map = cui_answer_slider_map;

  signals[ANSWER] =
    g_signal_new ("answer", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST,
                  0, NULL, NULL, NULL, G_TYPE_NONE, 0);
  signals[DECLINE] =
    g_signal_new ("decline", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST,
                  0, NULL, NULL, NULL, G_TYPE_NONE, 0);

  gtk_widget_class_set_css_name (widget_class, "cui-answer-slider");
}


/* The word on a button gets smaller where it does not fit: "Answ…" is no word, and of all buttons
 * these two have to be understood at once */
static void
fit_measure (GtkWidget      *widget,
             GtkOrientation  orientation,
             int             for_size,
             int            *minimum,
             int            *natural,
             int            *minimum_baseline,
             int            *natural_baseline)
{
  gtk_widget_measure (gtk_widget_get_first_child (widget), orientation, -1, NULL, natural, NULL, NULL);
  *minimum = orientation == GTK_ORIENTATION_HORIZONTAL ? ceil (*natural * MIN_LABEL_SCALE) : *natural;
}


static void
fit_allocate (GtkWidget *widget,
              int        width,
              int        height,
              int        baseline)
{
  GtkWidget *label = gtk_widget_get_first_child (widget);
  GskTransform *transform;
  int natural;
  double scale;

  gtk_widget_measure (label, GTK_ORIENTATION_HORIZONTAL, -1, NULL, &natural, NULL, NULL);
  scale = natural > width ? (double) width / natural : 1;
  transform = gsk_transform_translate (NULL, &GRAPHENE_POINT_INIT ((width - natural * scale) / 2,
                                                                   height * (1 - scale) / 2));
  gtk_widget_allocate (label, natural, height, -1, gsk_transform_scale (transform, scale, scale));
}


static GtkWidget *
new_button (CuiAnswerSlider *self,
            const char      *icon_name,
            const char      *label,
            const char      *css_class)
{
  GtkWidget *button = gtk_button_new ();
  GtkWidget *box = gtk_box_new (GTK_ORIENTATION_VERTICAL, 2);
  GtkWidget *image = gtk_image_new_from_icon_name (icon_name);
  GtkWidget *text = gtk_label_new (label);
  GtkWidget *fit = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 0);

  gtk_image_set_pixel_size (GTK_IMAGE (image), 24);
  gtk_widget_add_css_class (text, "caption-heading");
  gtk_box_append (GTK_BOX (fit), text);
  gtk_widget_set_layout_manager (fit, gtk_custom_layout_new (NULL, fit_measure, fit_allocate));
  gtk_widget_set_valign (box, GTK_ALIGN_CENTER);
  gtk_box_append (GTK_BOX (box), image);
  gtk_box_append (GTK_BOX (box), fit);
  gtk_button_set_child (GTK_BUTTON (button), box);
  gtk_widget_add_css_class (button, css_class);
  gtk_widget_set_focus_on_click (button, FALSE);
  gtk_accessible_update_property (GTK_ACCESSIBLE (button),
                                  GTK_ACCESSIBLE_PROPERTY_LABEL, label,
                                  -1);
  g_signal_connect_swapped (button, "clicked", G_CALLBACK (on_button_clicked), self);
  gtk_widget_set_parent (button, GTK_WIDGET (self));

  return button;
}


static void
cui_answer_slider_init (CuiAnswerSlider *self)
{
  AdwAnimationTarget *target;
  GtkWidget *image;
  GtkGesture *drag;

  self->hint = gtk_label_new (NULL);
  gtk_label_set_wrap (GTK_LABEL (self->hint), TRUE);
  gtk_label_set_lines (GTK_LABEL (self->hint), 2);
  gtk_label_set_ellipsize (GTK_LABEL (self->hint), PANGO_ELLIPSIZE_END);
  gtk_label_set_justify (GTK_LABEL (self->hint), GTK_JUSTIFY_CENTER);
  gtk_widget_add_css_class (self->hint, "dim-label");
  gtk_widget_set_parent (self->hint, GTK_WIDGET (self));

  self->decline = new_button (self, "call-stop-symbolic", _("Decline"), "hang-up");
  self->answer = new_button (self, "call-start-symbolic", _("Answer"), "answer");

  image = gtk_image_new_from_icon_name ("cui-slide-symbolic");
  gtk_image_set_pixel_size (GTK_IMAGE (image), 24);
  gtk_widget_set_halign (image, GTK_ALIGN_CENTER);
  gtk_widget_set_hexpand (image, TRUE);
  self->handle = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 0);
  gtk_box_append (GTK_BOX (self->handle), image);
  gtk_widget_add_css_class (self->handle, "handle");
  gtk_widget_set_parent (self->handle, GTK_WIDGET (self));

  drag = gtk_gesture_drag_new ();
  gtk_event_controller_set_propagation_phase (GTK_EVENT_CONTROLLER (drag), GTK_PHASE_CAPTURE);
  g_signal_connect (drag, "drag-begin", G_CALLBACK (on_drag_begin), self);
  g_signal_connect (drag, "drag-update", G_CALLBACK (on_drag_update), self);
  g_signal_connect (drag, "drag-end", G_CALLBACK (on_drag_end), self);
  g_signal_connect (drag, "cancel", G_CALLBACK (on_cancel), self);
  gtk_widget_add_controller (GTK_WIDGET (self), GTK_EVENT_CONTROLLER (drag));

  target = adw_callback_animation_target_new ((AdwAnimationTargetFunc) set_offset, self, NULL);
  self->animation = adw_spring_animation_new (GTK_WIDGET (self), 0, 0,
                                              adw_spring_params_new (0.7, 1, 400), target);

  cui_answer_slider_reset (self);
}
