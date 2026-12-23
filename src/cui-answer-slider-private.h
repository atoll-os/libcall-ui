/*
 * Copyright (C) 2026 The Atoll authors
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */

#pragma once

#include <gtk/gtk.h>

G_BEGIN_DECLS

#define CUI_TYPE_ANSWER_SLIDER (cui_answer_slider_get_type ())

G_DECLARE_FINAL_TYPE (CuiAnswerSlider, cui_answer_slider, CUI, ANSWER_SLIDER, GtkWidget)

void     cui_answer_slider_reset       (CuiAnswerSlider *self);
void     cui_answer_slider_set_compact (CuiAnswerSlider *self, gboolean compact);

/* What the gesture does, for the gesture and for the tests. Positions are in the slider's
 * coordinates, @time is in microseconds */
gboolean cui_answer_slider_drag_begin  (CuiAnswerSlider *self, double x, double y, gboolean touch, gint64 time);
void     cui_answer_slider_drag_update (CuiAnswerSlider *self, double dx, double dy);
void     cui_answer_slider_drag_end    (CuiAnswerSlider *self, double dx, double dy, gint64 time);

G_END_DECLS
