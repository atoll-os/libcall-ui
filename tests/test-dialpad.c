#include <call-ui.h>
#include <glib.h>
#include <glib/gi18n.h>
#include <gtk/gtk.h>

static void
on_notify (guint *n)
{
  (*n)++;
}


static void
test_number_changes (void)
{
  g_autoptr (CuiDialpad) dialpad = g_object_ref_sink (cui_dialpad_new ());
  guint n = 0;

  g_signal_connect_swapped (dialpad, "notify::number", G_CALLBACK (on_notify), &n);
  cui_dialpad_set_number (dialpad, "112");
  g_assert_cmpint (n, >, 0);
}


/* With large text it is as wide as a phone, not wider */
static void
test_large_text (void)
{
  g_autoptr (CuiDialpad) dialpad = g_object_ref_sink (cui_dialpad_new ());
  GtkSettings *settings = gtk_settings_get_default ();
  int dpi, min;

  g_object_get (settings, "gtk-xft-dpi", &dpi, NULL);
  g_object_set (settings, "gtk-xft-dpi", 3 * 96 * 1024 / 2, NULL);
  gtk_widget_measure (GTK_WIDGET (dialpad), GTK_ORIENTATION_HORIZONTAL, -1, &min, NULL, NULL, NULL);
  g_object_set (settings, "gtk-xft-dpi", dpi, NULL);
  g_assert_cmpint (min, <=, 360);
}


static GtkText *
find_text (GtkWidget *widget)
{
  if (GTK_IS_TEXT (widget))
    return GTK_TEXT (widget);

  for (GtkWidget *child = gtk_widget_get_first_child (widget); child; child = gtk_widget_get_next_sibling (child)) {
    GtkText *found = find_text (child);

    if (found)
      return found;
  }

  return NULL;
}


/* In a right-to-left language the "+" is still left of the digits */
static void
test_direction (void)
{
  g_autoptr (CuiDialpad) dialpad = NULL;
  GtkTextDirection direction = gtk_widget_get_default_direction ();
  graphene_rect_t plus, end;
  GtkText *text;

  gtk_widget_set_default_direction (GTK_TEXT_DIR_RTL);
  dialpad = g_object_ref_sink (cui_dialpad_new ());
  cui_dialpad_set_number (dialpad, "+4930");
  text = find_text (GTK_WIDGET (dialpad));
  gtk_text_compute_cursor_extents (text, 1, &plus, NULL);
  gtk_text_compute_cursor_extents (text, 5, &end, NULL);
  gtk_widget_set_default_direction (direction);

  g_assert_cmpfloat (plus.origin.x, <, end.origin.x);
  g_assert_cmpstr (cui_dialpad_get_number (dialpad), ==, "+4930");
}


static GtkWidget *
find_dial_button (GtkWidget *widget)
{
  if (GTK_IS_BUTTON (widget) && gtk_widget_has_css_class (widget, "suggested-action"))
    return widget;

  for (GtkWidget *child = gtk_widget_get_first_child (widget); child; child = gtk_widget_get_next_sibling (child)) {
    GtkWidget *found = find_dial_button (child);

    if (found)
      return found;
  }

  return NULL;
}


/* A swipe over the button that calls does not call. There is no touch screen here, so this only checks
 * that the gesture which prevents it is in place */
static void
test_swipe (void)
{
  g_autoptr (CuiDialpad) dialpad = g_object_ref_sink (cui_dialpad_new ());
  GtkWidget *dial = find_dial_button (GTK_WIDGET (dialpad));
  g_autoptr (GListModel) controllers = NULL;
  gboolean found = FALSE;

  g_assert_nonnull (dial);
  controllers = gtk_widget_observe_controllers (dial);
  for (guint i = 0; i < g_list_model_get_n_items (controllers); i++) {
    g_autoptr (GtkEventController) controller = g_list_model_get_item (controllers, i);

    found |= GTK_IS_GESTURE_DRAG (controller) &&
             gtk_gesture_single_get_touch_only (GTK_GESTURE_SINGLE (controller)) &&
             gtk_event_controller_get_propagation_phase (controller) == GTK_PHASE_CAPTURE;
  }
  g_assert_true (found);
}


/* On its side a phone has 230 px or so between the bars. The number, the buttons and what is above them stay
 * in place when the pad turns */
static void
test_wide (void)
{
  g_autoptr (CuiDialpad) dialpad = g_object_ref_sink (cui_dialpad_new ());
  GtkWidget *dial = find_dial_button (GTK_WIDGET (dialpad));
  GtkWidget *extra = gtk_label_new ("Annika Brandt");
  GtkSettings *settings = gtk_settings_get_default ();
  int dpi, upright, width, height;

  cui_dialpad_set_extra_child (dialpad, extra);
  g_assert_true (cui_dialpad_get_extra_child (dialpad) == extra);
  cui_dialpad_set_number (dialpad, "112");
  g_assert_false (cui_dialpad_get_wide (dialpad));
  gtk_widget_measure (GTK_WIDGET (dialpad), GTK_ORIENTATION_VERTICAL, -1, &upright, NULL, NULL, NULL);

  g_object_get (settings, "gtk-xft-dpi", &dpi, NULL);
  g_object_set (settings, "gtk-xft-dpi", 3 * 96 * 1024 / 2, NULL);
  g_object_set (dialpad, "wide", TRUE, NULL);
  gtk_widget_measure (GTK_WIDGET (dialpad), GTK_ORIENTATION_VERTICAL, -1, &height, NULL, NULL, NULL);
  gtk_widget_measure (GTK_WIDGET (dialpad), GTK_ORIENTATION_HORIZONTAL, -1, &width, NULL, NULL, NULL);
  g_object_set (settings, "gtk-xft-dpi", dpi, NULL);
  g_assert_cmpint (height, <=, 235);
  g_assert_cmpint (height, >=, 4 * 44);
  g_assert_cmpint (width, <=, 780);
  g_assert_true (gtk_widget_is_ancestor (dial, GTK_WIDGET (dialpad)));
  g_assert_cmpstr (cui_dialpad_get_number (dialpad), ==, "112");

  cui_dialpad_set_wide (dialpad, FALSE);
  gtk_widget_measure (GTK_WIDGET (dialpad), GTK_ORIENTATION_VERTICAL, -1, &height, NULL, NULL, NULL);
  g_assert_cmpint (height, ==, upright);
  cui_dialpad_set_extra_child (dialpad, NULL);
  g_assert_null (cui_dialpad_get_extra_child (dialpad));
}


static void
test_dialpad (void)
{
  CuiDialpad *dialpad;
  GtkWidget *dialpad_w;
  GValue val = G_VALUE_INIT;

  g_test_expect_message ("Cui", G_LOG_LEVEL_WARNING, "libcallaudio not initialized");

  dialpad = cui_dialpad_new ();

  g_assert_true (CUI_IS_DIALPAD (dialpad));

  /* test number proprietary */
  g_value_init (&val, G_TYPE_STRING);
  g_value_set_string (&val, "+3129877983#*3129877983");

  g_object_set_property (G_OBJECT (dialpad), "number", &val);

  g_value_set_string (&val, "Don't be this string!");

  g_object_get_property (G_OBJECT (dialpad), "number", &val);

  g_assert_cmpstr (g_value_get_string (&val), ==, "+3129877983#*3129877983");
  g_assert_cmpstr (cui_dialpad_get_number (dialpad), ==, "+3129877983#*3129877983");

  /* Clean up */
  g_value_unset (&val);
  dialpad_w = GTK_WIDGET (dialpad);
  g_clear_pointer (&dialpad_w, gtk_widget_unrealize);
}

int
main (int   argc,
      char *argv[])
{
  int retval;

  gtk_test_init (&argc, &argv, NULL);

  cui_init (FALSE);

  g_test_add_func ("/CallUI/dialpad", test_dialpad);
  g_test_add_func ("/CallUI/dialpad/number-changes", test_number_changes);
  g_test_add_func ("/CallUI/dialpad/large-text", test_large_text);
  g_test_add_func ("/CallUI/dialpad/direction", test_direction);
  g_test_add_func ("/CallUI/dialpad/swipe", test_swipe);
  g_test_add_func ("/CallUI/dialpad/wide", test_wide);

  retval = g_test_run ();

  cui_uninit ();

  return retval;
}
