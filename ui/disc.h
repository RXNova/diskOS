/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
/* disc.h - screens slide with a round edge.
 *
 * A screen is a square whose corners the glass hides. While one slides, a layer over everything draws it from a picture,
 * on a picture of the screen beneath. Its edge is one circle: so large at first that it looks straight, shrinking as the
 * slide goes on, and the size of the glass at the end. A page going back starts as that circle and straightens out. The real screens keep moving under the
 * layer, so touch, the finger and the animations work exactly as without it; if there is no memory for the pictures
 * (0.5 MB each), the square screens are what you see. Pictures stand still: live text catches up when the slide ends. */
#ifndef DISC_H
#define DISC_H
#include "lvgl/lvgl.h"

/* Picture both screens (each at rest, whatever its position is now) and cover them. scrim: its opacity dims `under`.
 * arrives: `panel` comes into view (else it leaves). */
void disc_begin(lv_obj_t *panel, lv_obj_t *under, lv_obj_t *scrim, int arrives);
/* The same with pictures from disc_picture(), which it frees; without both it does nothing. */
void disc_begin_with(lv_obj_t *panel, lv_obj_t *under, lv_obj_t *scrim, lv_draw_buf_t *pic, lv_draw_buf_t *back, int arrives);
lv_draw_buf_t *disc_picture(lv_obj_t *root);         /* NULL when there is no memory for it */
void disc_picture_free(lv_draw_buf_t *b);
void disc_front(void);              /* back above the screens after one was raised */
void disc_end(void);
#endif
