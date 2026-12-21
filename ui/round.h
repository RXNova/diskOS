/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
/* round.h - lists that follow the round glass.
 *
 * A list runs down to the bottom of the screen. Its rows keep their full width across the middle, then narrow along an
 * arc that stays ROUND_GAP px inside the rim, and fade where the glass ends. Text on the left moves in with the row's
 * left edge and anything on the right with its right edge, so nothing is cut off by the bezel. */
#ifndef ROUND_H
#define ROUND_H
#include "lvgl/lvgl.h"

#define ROUND_GAP 30                      /* px between the arc the rows follow and the rim */

void round_list(lv_obj_t *list);          /* give a vertical list the whole height below its top, and shape its rows */
void round_box(lv_obj_t *list);           /* shape the rows only: something else sits below this list */
int  round_half(int y);                   /* half the width of that arc at screen height y (0 past its end) */
void round_pass(void);                    /* before each redraw: shape the rows in view (theme_kit.c) */
#endif
