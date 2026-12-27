#include "dummy-call.h"

#include "cui-answer-slider-private.h"
#include "cui-audio-handler-dummy.h"

#include <call-ui.h>
#include <glib.h>
#include <glib/gi18n.h>
#include <gtk/gtk.h>

static gboolean
has_signal_handler_connected (CuiCallDisplay *display,
                              CuiCall        *call)
{
  gulong handler_id = g_signal_handler_find (call,
                                             G_SIGNAL_MATCH_DATA,
                                             0,
                                             0,
                                             NULL,
                                             NULL,
                                             display);
  return handler_id != 0;
}

static void
test_display (void)
{
  CuiCallDisplay *display;
  GtkWidget *display_w;
  CuiDummyCall *call_one = cui_dummy_call_new ();
  CuiDummyCall *call_two = cui_dummy_call_new ();

  display = cui_call_display_new (NULL);

  g_assert_true (CUI_IS_CALL_DISPLAY (display));
  g_assert_true (CUI_IS_CALL (call_one));
  g_assert_true (CUI_IS_CALL (call_two));

  g_assert_null (cui_call_display_get_call (display));

  cui_call_display_set_call (display, CUI_CALL (call_one));
  g_assert_true (CUI_CALL (call_one) == cui_call_display_get_call (display));

  g_assert_true (has_signal_handler_connected (display, CUI_CALL (call_one)));

  cui_call_display_set_call (display, CUI_CALL (call_two));
  g_assert_false (CUI_CALL (call_one) == cui_call_display_get_call (display));
  g_assert_true (CUI_CALL (call_two) == cui_call_display_get_call (display));

  g_assert_false (has_signal_handler_connected (display, CUI_CALL (call_one)));
  g_assert_true (has_signal_handler_connected (display, CUI_CALL (call_two)));

  cui_call_display_set_call (display, NULL);
  g_assert_false (CUI_CALL (call_one) == cui_call_display_get_call (display));
  g_assert_false (CUI_CALL (call_two) == cui_call_display_get_call (display));
  g_assert_null (cui_call_display_get_call (display));

  g_assert_false (has_signal_handler_connected (display, CUI_CALL (call_one)));
  g_assert_false (has_signal_handler_connected (display, CUI_CALL (call_two)));


  /* Now test if the display behaves when the set call is destroyed */
  cui_call_display_set_call (display, CUI_CALL (call_one));
  g_assert_true (CUI_CALL (call_one) == cui_call_display_get_call (display));

  g_assert_true (has_signal_handler_connected (display, CUI_CALL (call_one)));

  g_assert_finalize_object (call_one);

  g_assert_null (cui_call_display_get_call (display));

  /* Clean up */
  g_assert_finalize_object (call_two);
  display_w = GTK_WIDGET (display);
  g_clear_pointer (&display_w, gtk_widget_unrealize);
}

/* The first widget below @widget that shows @icon_name or @text, or is of @type */
static GtkWidget *
find (GtkWidget  *widget,
      const char *icon_name,
      const char *text,
      GType       type)
{
  if (!gtk_widget_get_visible (widget))
    return NULL;

  if ((icon_name && GTK_IS_IMAGE (widget) &&
       g_strcmp0 (gtk_image_get_icon_name (GTK_IMAGE (widget)), icon_name) == 0) ||
      (text && GTK_IS_LABEL (widget) &&
       g_strcmp0 (gtk_label_get_label (GTK_LABEL (widget)), text) == 0) ||
      (type && G_TYPE_CHECK_INSTANCE_TYPE (widget, type)))
    return widget;

  for (GtkWidget *child = gtk_widget_get_first_child (widget);
       child;
       child = gtk_widget_get_next_sibling (child)) {
    GtkWidget *found = find (child, icon_name, text, type);

    if (found)
      return found;
  }

  return NULL;
}

static GtkWidget *
button_with (gpointer    display,
             const char *icon_name)
{
  GtkWidget *icon = find (GTK_WIDGET (display), icon_name, NULL, 0);

  return icon ? gtk_widget_get_ancestor (icon, GTK_TYPE_BUTTON) : NULL;
}

static CuiCallDisplay *
new_display (CuiDummyCall *call,
             CuiCallState  state)
{
  cui_dummy_call_set_state (call, state);

  return g_object_ref_sink (cui_call_display_new (CUI_CALL (call)));
}

static gboolean
on_timeout (gpointer data)
{
  *(gboolean *) data = TRUE;
  return G_SOURCE_REMOVE;
}

static void
spin (guint ms)
{
  gboolean done = FALSE;

  g_timeout_add (ms, on_timeout, &done);
  while (!done)
    g_main_context_iteration (NULL, TRUE);
}

/* Whatever comes back, the button says at once that it was pressed, and can be pressed again */
static void
test_hang_up_fails (void)
{
  g_autoptr (CuiDummyCall) call = cui_dummy_call_new ();
  g_autoptr (CuiCallDisplay) display = new_display (call, CUI_CALL_STATE_ACTIVE);
  GtkWidget *button = button_with (display, "call-stop-symbolic");

  cui_dummy_call_set_stubborn (call, TRUE);
  g_assert_nonnull (button);
  g_assert_nonnull (find (button, NULL, "Hang up", 0));

  g_signal_emit_by_name (button, "clicked");
  g_assert_cmpuint (cui_dummy_call_get_n_hang_ups (call), ==, 1);
  g_assert_nonnull (find (button, NULL, "Hanging up…", 0));
  g_assert_true (gtk_widget_get_sensitive (button));

  /* the network says no */
  cui_call_operation_failed (CUI_CALL (call), "No network");
  g_assert_nonnull (find (GTK_WIDGET (display), NULL, "No network", 0));
  g_assert_nonnull (find (button, NULL, "Hang up", 0));
  g_assert_true (gtk_widget_is_sensitive (button));

  /* and nothing at all */
  g_signal_emit_by_name (button, "clicked");
  g_assert_cmpuint (cui_dummy_call_get_n_hang_ups (call), ==, 2);
  g_assert_null (find (GTK_WIDGET (display), NULL, "No network", 0));
  spin (5500);
  g_assert_nonnull (find (GTK_WIDGET (display), NULL, "The call has not ended. Try again.", 0));
  g_assert_true (gtk_widget_is_sensitive (button));

  cui_dummy_call_set_stubborn (call, FALSE);
  g_signal_emit_by_name (button, "clicked");
  g_assert_cmpint (cui_call_get_state (CUI_CALL (call)), ==, CUI_CALL_STATE_DISCONNECTED);
  g_assert_null (find (GTK_WIDGET (display), NULL, "The call has not ended. Try again.", 0));
}

/* In a right-to-left language the "+" is still left of the digits, and the call keeps its number */
static void
test_number_direction (void)
{
  g_autoptr (CuiDummyCall) call = cui_dummy_call_new ();
  g_autoptr (CuiCallDisplay) display = NULL;
  g_autofree char *shown = NULL;
  GtkTextDirection direction = gtk_widget_get_default_direction ();
  GtkWidget *window = gtk_window_new ();
  PangoRectangle plus, last;
  GtkWidget *label;

  cui_dummy_call_set_id (call, "+49 30 23125 042");
  cui_dummy_call_set_display_name (call, NULL);
  gtk_widget_set_default_direction (GTK_TEXT_DIR_RTL);
  display = new_display (call, CUI_CALL_STATE_ACTIVE);
  gtk_window_set_child (GTK_WINDOW (window), GTK_WIDGET (display));
  gtk_window_set_default_size (GTK_WINDOW (window), 360, 600);
  gtk_window_present (GTK_WINDOW (window));
  spin (300);

  shown = g_strconcat ("\u2066", cui_call_get_id (CUI_CALL (call)), "\u2069", NULL);
  label = find (GTK_WIDGET (display), NULL, shown, 0);
  g_assert_nonnull (label);
  pango_layout_index_to_pos (gtk_label_get_layout (GTK_LABEL (label)), strcspn (shown, "+"), &plus);
  pango_layout_index_to_pos (gtk_label_get_layout (GTK_LABEL (label)), strcspn (shown, "2"), &last);
  gtk_widget_set_default_direction (direction);

  g_assert_cmpint (plus.x, <, last.x);
  g_assert_cmpstr (cui_call_get_id (CUI_CALL (call)), ==, "+49 30 23125 042");
  gtk_window_destroy (GTK_WINDOW (window));
}

/* An incoming call is answered or declined by a drag or two taps, not by a touch */
static void
test_slider (void)
{
  g_autoptr (CuiDummyCall) call = cui_dummy_call_new ();
  g_autoptr (CuiCallDisplay) display = new_display (call, CUI_CALL_STATE_INCOMING);
  GtkWidget *window = gtk_window_new ();
  CuiAnswerSlider *slider;
  GtkWidget *answer, *decline;
  graphene_rect_t a, d, h, b;
  GtkSettings *settings = gtk_settings_get_default ();
  double middle, y;
  gint64 t;
  int dpi, min;

  gtk_window_set_child (GTK_WINDOW (window), GTK_WIDGET (display));
  gtk_window_set_default_size (GTK_WINDOW (window), 360, 600);
  gtk_window_present (GTK_WINDOW (window));
  spin (300);

  slider = CUI_ANSWER_SLIDER (find (GTK_WIDGET (display), NULL, NULL, CUI_TYPE_ANSWER_SLIDER));
  answer = button_with (display, "call-start-symbolic");
  decline = button_with (display, "call-stop-symbolic");
  g_assert_true (gtk_widget_compute_bounds (answer, GTK_WIDGET (slider), &a));
  g_assert_true (gtk_widget_compute_bounds (decline, GTK_WIDGET (slider), &d));
  middle = gtk_widget_get_width (GTK_WIDGET (slider)) / 2.0;
  y = a.origin.y + a.size.height / 2;
  t = g_get_monotonic_time ();

  /* it fits a phone with large text and long words too */
  g_object_get (settings, "gtk-xft-dpi", &dpi, NULL);
  g_object_set (settings, "gtk-xft-dpi", 2 * 96 * 1024, NULL);
  gtk_widget_measure (GTK_WIDGET (slider), GTK_ORIENTATION_HORIZONTAL, -1, &min, NULL, NULL, NULL);
  g_assert_cmpint (min, <=, 320);

  /* a hint of two lines stays above the buttons (the display leaves it out with text of that size) */
  spin (200);
  cui_answer_slider_set_compact (slider, FALSE);
  spin (100);
  g_assert_true (gtk_widget_compute_bounds (gtk_widget_get_first_child (GTK_WIDGET (slider)),
                                            GTK_WIDGET (slider), &h));
  g_assert_true (gtk_widget_compute_bounds (button_with (display, "call-start-symbolic"),
                                            GTK_WIDGET (slider), &b));
  gtk_widget_measure (gtk_widget_get_first_child (GTK_WIDGET (slider)), GTK_ORIENTATION_VERTICAL,
                      gtk_widget_get_width (GTK_WIDGET (slider)), &min, NULL, NULL, NULL);
  g_assert_cmpfloat (h.size.height, >=, min);
  g_assert_cmpfloat (h.origin.y + h.size.height + 12, <=, b.origin.y);

  /* the whole word is on the button, inside of its round ends */
  {
    GtkWidget *label = find (GTK_WIDGET (slider), NULL, "Answer", 0);
    graphene_rect_t l;

    gtk_label_set_label (GTK_LABEL (label), "Entgegennehmen");
    spin (100);
    g_assert_false (pango_layout_is_ellipsized (gtk_label_get_layout (GTK_LABEL (label))));
    gtk_widget_measure (label, GTK_ORIENTATION_HORIZONTAL, -1, NULL, &min, NULL, NULL);
    g_assert_cmpint (gtk_widget_get_width (label), >=, min);
    g_assert_true (gtk_widget_compute_bounds (label, GTK_WIDGET (slider), &l));
    g_assert_cmpfloat (l.origin.x, >=, b.origin.x + 7);
    g_assert_cmpfloat (l.origin.x + l.size.width, <=, b.origin.x + b.size.width - 7);
    gtk_label_set_label (GTK_LABEL (label), "Answer");
  }
  g_object_set (settings, "gtk-xft-dpi", dpi, NULL);
  spin (100);

  /* with little height there is no hint, until a tap needs one */
  cui_answer_slider_set_compact (slider, TRUE);
  g_assert_false (gtk_widget_get_visible (gtk_widget_get_first_child (GTK_WIDGET (slider))));
  cui_answer_slider_drag_begin (slider, a.origin.x + 20, y, TRUE, t + G_TIME_SPAN_SECOND);
  cui_answer_slider_drag_end (slider, 0, 0, t + G_TIME_SPAN_SECOND);
  g_assert_true (gtk_widget_get_visible (gtk_widget_get_first_child (GTK_WIDGET (slider))));
  cui_answer_slider_reset (slider);
  g_assert_false (gtk_widget_get_visible (gtk_widget_get_first_child (GTK_WIDGET (slider))));
  cui_answer_slider_set_compact (slider, FALSE);

#define STATE() cui_call_get_state (CUI_CALL (call))
#define DRAG(x, dx, at) G_STMT_START {                                            \
  g_assert_true (cui_answer_slider_drag_begin (slider, x, y, TRUE, at));          \
  cui_answer_slider_drag_update (slider, dx, 0);                                  \
  cui_answer_slider_drag_end (slider, dx, 0, (at) + 50 * G_TIME_SPAN_MILLISECOND); \
} G_STMT_END

  /* a finger that was on its way when the call came */
  DRAG (middle, 150, t);
  g_assert_cmpint (STATE (), ==, CUI_CALL_STATE_INCOMING);
  t += G_TIME_SPAN_SECOND;

  /* one tap, a bounce, one long after, and one on the other button */
  DRAG (a.origin.x + 20, 0, t);
  DRAG (a.origin.x + 20, 0, t + 100 * G_TIME_SPAN_MILLISECOND);
  DRAG (a.origin.x + 20, 0, t + 10 * G_TIME_SPAN_SECOND);
  t += 11 * G_TIME_SPAN_SECOND;
  DRAG (d.origin.x + 20, 0, t);
  g_assert_cmpint (STATE (), ==, CUI_CALL_STATE_INCOMING);
  g_assert_nonnull (find (GTK_WIDGET (slider), NULL, "Tap again to decline, or slide", 0));

  /* half of the way, and a swipe that does not start on the handle */
  DRAG (middle, 50, t);
  DRAG (middle, -50, t);
  DRAG (a.origin.x + 20, -100, t);
  g_assert_cmpint (STATE (), ==, CUI_CALL_STATE_INCOMING);

  /* a mouse on the buttons is not the slider's */
  g_assert_false (cui_answer_slider_drag_begin (slider, a.origin.x + 20, y, FALSE, t));

  DRAG (middle, 130, t);
  g_assert_cmpint (STATE (), ==, CUI_CALL_STATE_ACTIVE);

  cui_dummy_call_set_state (call, CUI_CALL_STATE_INCOMING);
  DRAG (middle, -130, t);
  g_assert_cmpint (STATE (), ==, CUI_CALL_STATE_DISCONNECTED);

  /* the end button is on the other side in a right-to-left language */
  cui_dummy_call_set_state (call, CUI_CALL_STATE_INCOMING);
  gtk_widget_set_direction (GTK_WIDGET (slider), GTK_TEXT_DIR_RTL);
  spin (100);
  DRAG (middle, -130, t);
  g_assert_cmpint (STATE (), ==, CUI_CALL_STATE_ACTIVE);

  /* two taps */
  cui_dummy_call_set_state (call, CUI_CALL_STATE_INCOMING);
  gtk_widget_set_direction (GTK_WIDGET (slider), GTK_TEXT_DIR_LTR);
  spin (100);
  DRAG (a.origin.x + 20, 0, t);
  DRAG (a.origin.x + 20, 0, t + G_TIME_SPAN_SECOND);
  g_assert_cmpint (STATE (), ==, CUI_CALL_STATE_ACTIVE);
#undef DRAG
#undef STATE

  gtk_window_destroy (GTK_WINDOW (window));
}

/* A finger that moves on @button does not press it. There is no touch screen here, so this only checks that
 * the gesture for it is in place */
static gboolean
is_only_tapped (GtkWidget *button)
{
  g_autoptr (GListModel) controllers = gtk_widget_observe_controllers (button);

  for (guint i = 0; i < g_list_model_get_n_items (controllers); i++) {
    g_autoptr (GtkEventController) controller = g_list_model_get_item (controllers, i);

    if (GTK_IS_GESTURE_DRAG (controller) &&
        gtk_gesture_single_get_touch_only (GTK_GESTURE_SINGLE (controller)) &&
        gtk_event_controller_get_propagation_phase (controller) == GTK_PHASE_CAPTURE)
      return TRUE;
  }

  return FALSE;
}

/* A second call: three buttons that say what becomes of the first one, instead of the slider */
static void
test_waiting (void)
{
  static const struct { const char *label; guint n_accepts, n_replaces, n_hang_ups; CuiCallState state; } buttons[] = {
    { "Hold and answer", 1, 0, 0, CUI_CALL_STATE_ACTIVE },
    { "Hang up and answer", 0, 1, 0, CUI_CALL_STATE_ACTIVE },
    { "Decline", 0, 0, 1, CUI_CALL_STATE_DISCONNECTED },
  };

  for (guint i = 0; i < G_N_ELEMENTS (buttons); i++) {
    g_autoptr (CuiDummyCall) call = cui_dummy_call_new ();
    g_autoptr (CuiCallDisplay) display = new_display (call, CUI_CALL_STATE_INCOMING);
    GtkWidget *root = GTK_WIDGET (display);
    GtkWidget *button;

    g_assert_nonnull (find (root, NULL, NULL, CUI_TYPE_ANSWER_SLIDER));
    g_assert_null (find (root, NULL, "Hang up and answer", 0));
    cui_call_display_set_waiting (display, TRUE, TRUE);
    g_assert_null (find (root, NULL, NULL, CUI_TYPE_ANSWER_SLIDER));
    button = gtk_widget_get_ancestor (find (root, NULL, buttons[i].label, 0), GTK_TYPE_BUTTON);
    g_assert_true (is_only_tapped (button));

    /* a finger that was on its way */
    g_signal_emit_by_name (button, "clicked");
    g_assert_cmpint (cui_call_get_state (CUI_CALL (call)), ==, CUI_CALL_STATE_INCOMING);
    spin (550);
    g_signal_emit_by_name (button, "clicked");
    g_assert_cmpint (cui_call_get_state (CUI_CALL (call)), ==, buttons[i].state);
    g_assert_cmpuint (cui_dummy_call_get_n_accepts (call), ==, buttons[i].n_accepts);
    g_assert_cmpuint (cui_dummy_call_get_n_replaces (call), ==, buttons[i].n_replaces);
    g_assert_cmpuint (cui_dummy_call_get_n_hang_ups (call), ==, buttons[i].n_hang_ups);
    g_assert_null (find (root, NULL, "Hang up and answer", 0));
    g_assert_nonnull (find (root, NULL, "Hang up", 0));
  }

  {
    g_autoptr (CuiDummyCall) call = cui_dummy_call_new ();
    g_autoptr (CuiCallDisplay) display = new_display (call, CUI_CALL_STATE_INCOMING);

    /* nothing that cannot be done, and the slider again when the first call ends */
    cui_call_display_set_waiting (display, TRUE, FALSE);
    g_assert_null (find (GTK_WIDGET (display), NULL, "Hold and answer", 0));
    g_assert_nonnull (find (GTK_WIDGET (display), NULL, "Hang up and answer", 0));
    cui_call_display_set_waiting (display, FALSE, FALSE);
    g_assert_null (find (GTK_WIDGET (display), NULL, "Hang up and answer", 0));
    g_assert_nonnull (find (GTK_WIDGET (display), NULL, NULL, CUI_TYPE_ANSWER_SLIDER));
  }
}

/* The keys of the dial pad: all of them inside of what scrolls, and as large as a finger needs */
static void
check_keys (GtkWidget *widget,
            GtkWidget *area,
            guint     *n_keys)
{
  graphene_rect_t bounds;

  if (GTK_IS_BUTTON (widget)) {
    g_assert_true (gtk_widget_compute_bounds (widget, area, &bounds));
    g_assert_cmpfloat (bounds.origin.y, >=, 0);
    g_assert_cmpfloat (bounds.origin.y + bounds.size.height, <=, gtk_widget_get_height (area));
    g_assert_cmpfloat (bounds.size.height, >=, 44);
    g_assert_cmpfloat (bounds.size.width, >=, 44);
    (*n_keys)++;
    return;
  }

  for (GtkWidget *child = gtk_widget_get_first_child (widget); child; child = gtk_widget_get_next_sibling (child))
    check_keys (child, area, n_keys);
}

/* A phone on its side, also with a bar of the shell and another call above, and large text */
static void
test_on_its_side (void)
{
  static const struct { int height; double scale; gboolean scrolls; } sides[] = {
    { 313, 1, FALSE }, { 313, 1.5, FALSE }, { 280, 1.5, FALSE }, { 211, 1.5, TRUE },
  };
  g_autoptr (CuiDummyCall) call = cui_dummy_call_new ();
  g_autoptr (CuiCallDisplay) display = new_display (call, CUI_CALL_STATE_ACTIVE);
  GtkSettings *settings = gtk_settings_get_default ();
  GtkWidget *window = gtk_window_new ();
  GtkWidget *hang_up = button_with (display, "call-stop-symbolic");
  GtkWidget *dial_pad = button_with (display, "input-dialpad-symbolic");
  g_autoptr (GtkCssProvider) provider = gtk_css_provider_new ();
  graphene_rect_t bounds;
  int dpi;

  /* as with libadwaita's style, that the app has */
  gtk_css_provider_load_from_string (provider, "button { border: none; }");
  gtk_style_context_add_provider_for_display (gdk_display_get_default (), GTK_STYLE_PROVIDER (provider),
                                              GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
  g_object_get (settings, "gtk-xft-dpi", &dpi, NULL);
  gtk_window_set_decorated (GTK_WINDOW (window), FALSE);
  gtk_window_set_child (GTK_WINDOW (window), GTK_WIDGET (display));

  for (guint i = 0; i < G_N_ELEMENTS (sides); i++) {
    GtkWidget *keypad, *entry, *scrolled;
    GtkAdjustment *adjustment;
    guint n_keys = 0;
    float x, y;

    g_object_set (settings, "gtk-xft-dpi", (int) (sides[i].scale * 96 * 1024), NULL);
    gtk_window_set_default_size (GTK_WINDOW (window), 780, sides[i].height);
    gtk_window_present (GTK_WINDOW (window));
    spin (300);
    g_assert_cmpint (gtk_widget_get_height (GTK_WIDGET (display)), ==, sides[i].height);
    g_assert_true (gtk_widget_compute_bounds (hang_up, GTK_WIDGET (display), &bounds));
    x = bounds.origin.x;
    y = bounds.origin.y;

    /* who it is and for how long is there without scrolling */
    if (!sides[i].scrolls) {
      scrolled = find (GTK_WIDGET (display), NULL, NULL, GTK_TYPE_SCROLLED_WINDOW);
      adjustment = gtk_scrolled_window_get_vadjustment (GTK_SCROLLED_WINDOW (scrolled));
      g_assert_cmpfloat (gtk_adjustment_get_upper (adjustment), <=, gtk_adjustment_get_page_size (adjustment));
    }

    gtk_toggle_button_set_active (GTK_TOGGLE_BUTTON (dial_pad), TRUE);
    spin (300);
    keypad = find (GTK_WIDGET (display), NULL, NULL, CUI_TYPE_KEYPAD);
    check_keys (keypad, gtk_widget_get_ancestor (keypad, GTK_TYPE_SCROLLED_WINDOW), &n_keys);
    g_assert_cmpuint (n_keys, ==, 12);

    /* a button that ends the call does not come out from under the finger, or under it */
    g_assert_true (gtk_widget_compute_bounds (hang_up, GTK_WIDGET (display), &bounds));
    g_assert_cmpfloat_with_epsilon (bounds.origin.x, x, 0.5);
    g_assert_cmpfloat_with_epsilon (bounds.origin.y, y, 0.5);
    g_assert_cmpfloat (bounds.origin.y + bounds.size.height, <=, sides[i].height);

    /* turned while tones are typed, the entry keeps the focus */
    entry = GTK_WIDGET (cui_keypad_get_entry (CUI_KEYPAD (keypad)));
    g_assert_true (gtk_widget_is_ancestor (gtk_window_get_focus (GTK_WINDOW (window)), entry));
    gtk_window_set_default_size (GTK_WINDOW (window), 360, 700);
    spin (300);
    g_assert_cmpint (gtk_widget_get_width (GTK_WIDGET (display)), ==, 360);
    g_assert_true (gtk_widget_is_ancestor (entry, gtk_widget_get_ancestor (keypad, GTK_TYPE_SCROLLED_WINDOW)));
    g_assert_true (gtk_widget_is_ancestor (gtk_window_get_focus (GTK_WINDOW (window)), entry));
    gtk_toggle_button_set_active (GTK_TOGGLE_BUTTON (dial_pad), FALSE);
  }

  g_object_set (settings, "gtk-xft-dpi", dpi, NULL);
  gtk_style_context_remove_provider_for_display (gdk_display_get_default (), GTK_STYLE_PROVIDER (provider));
  gtk_window_destroy (GTK_WINDOW (window));
}

/* One microphone and one output, whatever number of calls */
static void
test_audio (void)
{
  static const CuiAudioOutputKind plain[] = { CUI_AUDIO_OUTPUT_EARPIECE, CUI_AUDIO_OUTPUT_SPEAKER };
  static const CuiAudioOutputKind headset[] = { CUI_AUDIO_OUTPUT_HEADSET, CUI_AUDIO_OUTPUT_EARPIECE,
                                                CUI_AUDIO_OUTPUT_SPEAKER };
  CuiAudioHandler *handler = cui_get_default_audio_handler ();
  g_autoptr (CuiDummyCall) call_one = cui_dummy_call_new ();
  g_autoptr (CuiDummyCall) call_two = cui_dummy_call_new ();
  g_autoptr (CuiCallDisplay) one = new_display (call_one, CUI_CALL_STATE_HELD);
  g_autoptr (CuiCallDisplay) two = new_display (call_two, CUI_CALL_STATE_ACTIVE);
  GtkWidget *speaker;

  /* muted in one call is muted in the other, and both say so */
  gtk_toggle_button_set_active (GTK_TOGGLE_BUTTON (button_with (one, "microphone-sensitivity-high-symbolic")), TRUE);
  g_assert_true (cui_audio_handler_get_mic_muted (handler));
  g_assert_true (gtk_toggle_button_get_active (GTK_TOGGLE_BUTTON (button_with (two, "microphone-disabled-symbolic"))));

  /* the end of one call does not unmute the other */
  cui_dummy_call_set_state (call_one, CUI_CALL_STATE_DISCONNECTED);
  g_assert_true (cui_audio_handler_get_mic_muted (handler));

  /* two outputs are a toggle */
  cui_audio_handler_dummy_set_outputs (CUI_AUDIO_HANDLER_DUMMY (handler), plain, G_N_ELEMENTS (plain));
  speaker = button_with (two, "audio-volume-high-symbolic");
  g_assert_true (GTK_IS_TOGGLE_BUTTON (speaker));
  gtk_toggle_button_set_active (GTK_TOGGLE_BUTTON (speaker), TRUE);
  g_assert_true (cui_audio_handler_get_speaker (handler));

  /* with a headset there is a choice */
  cui_audio_handler_dummy_set_outputs (CUI_AUDIO_HANDLER_DUMMY (handler), headset, G_N_ELEMENTS (headset));
  g_assert_nonnull (find (GTK_WIDGET (two), NULL, "Headset", 0));
  g_assert_nonnull (find (GTK_WIDGET (two), NULL, NULL, GTK_TYPE_MENU_BUTTON));
  cui_audio_handler_select_output (handler, "2");
  g_assert_true (cui_audio_handler_get_speaker (handler));
  g_assert_nonnull (find (GTK_WIDGET (two), NULL, "Speaker", 0));

  /* and without it the toggle is back */
  cui_audio_handler_dummy_set_outputs (CUI_AUDIO_HANDLER_DUMMY (handler), plain, G_N_ELEMENTS (plain));
  g_assert_null (find (GTK_WIDGET (two), NULL, NULL, GTK_TYPE_MENU_BUTTON));

  /* the next call starts with a microphone that is on */
  cui_dummy_call_set_state (call_two, CUI_CALL_STATE_DISCONNECTED);
  g_assert_false (cui_audio_handler_get_mic_muted (handler));
}


/* Nobody who is muted may be heard because something else ended or another call is shown */
static void
test_stays_muted (void)
{
  CuiAudioHandler *handler = cui_get_default_audio_handler ();
  g_autoptr (CuiDummyCall) cellular = cui_dummy_call_new ();
  g_autoptr (CuiDummyCall) sip = cui_dummy_call_new ();
  g_autoptr (CuiCallDisplay) one = NULL;
  g_autoptr (CuiCallDisplay) two = NULL;

  cui_dummy_call_set_call_type (cellular, CUI_CALL_TYPE_CELLULAR);
  cui_dummy_call_set_call_type (sip, CUI_CALL_TYPE_SIP_VOICE);
  one = new_display (cellular, CUI_CALL_STATE_HELD);
  two = new_display (sip, CUI_CALL_STATE_ACTIVE);

  gtk_toggle_button_set_active (GTK_TOGGLE_BUTTON (button_with (two, "microphone-sensitivity-high-symbolic")), TRUE);
  cui_dummy_call_set_state (cellular, CUI_CALL_STATE_DISCONNECTED);
  g_assert_true (cui_audio_handler_get_mic_muted (handler));
  cui_dummy_call_set_state (sip, CUI_CALL_STATE_DISCONNECTED);
  g_assert_false (cui_audio_handler_get_mic_muted (handler));

  /* one display that shows one call after the other */
  cui_dummy_call_set_state (cellular, CUI_CALL_STATE_ACTIVE);
  cui_dummy_call_set_state (sip, CUI_CALL_STATE_HELD);
  cui_call_display_set_call (two, NULL);
  cui_audio_handler_mute_mic (handler, TRUE);
  cui_call_display_set_call (one, CUI_CALL (sip));
  g_assert_true (cui_audio_handler_get_mic_muted (handler));
  cui_call_display_set_call (one, NULL);
  g_assert_false (cui_audio_handler_get_mic_muted (handler));
}


int
main (int   argc,
      char *argv[])
{
  int retval;

  gtk_test_init (&argc, &argv, NULL);

  cui_init (FALSE);

  g_test_add_func ("/CallUI/display", test_display);
  g_test_add_func ("/CallUI/display/hang-up-fails", test_hang_up_fails);
  g_test_add_func ("/CallUI/display/slider", test_slider);
  g_test_add_func ("/CallUI/display/on-its-side", test_on_its_side);
  g_test_add_func ("/CallUI/display/waiting", test_waiting);
  g_test_add_func ("/CallUI/display/number-direction", test_number_direction);
  g_test_add_func ("/CallUI/display/audio", test_audio);
  g_test_add_func ("/CallUI/display/stays-muted", test_stays_muted);

  retval = g_test_run ();

  cui_uninit ();

  return retval;
}
