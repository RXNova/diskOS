/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
#include "round.h"
#include "theme.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

#define LISTS_MAX  40
#define PARTS_MAX  8
#define ROW_MIN    160      /* narrower than this a row says nothing; the fade takes over */
#define END_Y      210      /* the last row can be scrolled up to about here */
#define FITS_Y     286      /* a list that ends above this needs no scrolling at all */
#define FADE_BOT   296      /* a row whose centre is below this starts to fade ... */
#define FADE_END   344      /* ... and is gone here */
#define FADE_TOP   20       /* the same over this many px under the header */

static lv_obj_t *g_lists[LISTS_MAX];
static unsigned char g_full[LISTS_MAX];

/* What a row looked like before it was shaped. A value that is no longer the one set here was changed by its owner (a
 * recycled row, a rebuilt label), and is the new starting point. */
typedef struct { lv_obj_t *obj; int base, set, x; } part_t;
typedef struct { int w, w_set, x, x_set, opa, opa_set; part_t part[PARTS_MAX]; } row_t;

static void row_deleted(lv_event_t *e){ free(lv_event_get_user_data(e)); }
static row_t *row_of(lv_obj_t *o){
    for(uint32_t i = 0; i < lv_obj_get_event_count(o); i++){
        lv_event_dsc_t *d = lv_obj_get_event_dsc(o, i);
        if(lv_event_dsc_get_cb(d) == row_deleted) return lv_event_dsc_get_user_data(d);
    }
    row_t *r = calloc(1, sizeof *r);
    if(!r) return NULL;
    r->w_set = r->x_set = r->opa_set = -1;
    lv_obj_add_event_cb(o, row_deleted, LV_EVENT_DELETE, r);
    return r;
}

int round_half(int y){
    int dy = y - 180, r = 180 - ROUND_GAP;
    return dy <= -r || dy >= r ? 0 : (int)sqrtf((float)(r * r - dy * dy));
}

/* The parts of a row that has lost d px of its width. Parts aligned to the right or the middle follow by themselves. */
static void parts(lv_obj_t *row, row_t *r, int d){
    uint32_t n = lv_obj_get_child_count(row);
    for(uint32_t i = 0; i < n && i < PARTS_MAX; i++){
        lv_obj_t *c = lv_obj_get_child(row, (int32_t)i);
        part_t *p = &r->part[i];
        if(p->obj != c){ p->obj = c; p->set = -1; }
        lv_align_t al = lv_obj_get_style_align(c, 0);
        if(al != LV_ALIGN_DEFAULT && al != LV_ALIGN_TOP_LEFT && al != LV_ALIGN_LEFT_MID && al != LV_ALIGN_BOTTOM_LEFT) continue;
        int x = lv_obj_get_style_x(c, 0), w = lv_obj_get_style_width(c, 0);
        if(LV_COORD_IS_PCT(x) || LV_COORD_IS_PCT(w)) continue;
        if(x > r->w / 2){                                     /* a value, a chevron: keeps its distance to the right edge */
            if(lv_obj_get_style_translate_x(c, 0) != -d) lv_obj_set_style_translate_x(c, -d, 0);
        } else if(lv_obj_check_type(c, &lv_label_class) && w != LV_SIZE_CONTENT && (w > 60 || w == p->set)){
            if(w != p->set) p->base = w;                      /* text: gives up the width, and is dotted sooner */
            if(d && lv_label_get_long_mode(c) == LV_LABEL_LONG_WRAP &&
               lv_obj_get_height(c) < 2 * lv_font_get_line_height(lv_obj_get_style_text_font(c, 0)))
                theme_label_one_line(c);       /* one line stays one line */
            p->set = LV_MAX(24, p->base - d);
            if(w != p->set) lv_obj_set_width(c, p->set);
        }
    }
}

/* A row of buttons (Play All / Shuffle) keeps its own width and draws its buttons in towards the middle. */
static void buttons(lv_obj_t *row, row_t *r, int room){
    int k = LV_CLAMP(84, room * 100 / r->w, 100);
    uint32_t n = lv_obj_get_child_count(row);
    if(n < 2) return;                                         /* one button in the middle already fits */
    for(uint32_t i = 0; i < n && i < PARTS_MAX; i++){
        lv_obj_t *c = lv_obj_get_child(row, (int32_t)i);
        part_t *p = &r->part[i];
        int w = lv_obj_get_style_width(c, 0);
        if(!lv_obj_has_flag(c, LV_OBJ_FLAG_CLICKABLE) || w == LV_SIZE_CONTENT || LV_COORD_IS_PCT(w)) continue;
        if(p->obj != c || w != p->set){ p->obj = c; p->base = w; p->x = lv_obj_get_style_x(c, 0); }
        p->set = p->base * k / 100;
        if(w == p->set) continue;
        lv_obj_set_width(c, p->set);
        lv_obj_set_x(c, r->w / 2 + (p->x - r->w / 2) * k / 100);
    }
}

static void shape(lv_obj_t *row, int top){
    row_t *r = row_of(row);
    if(!r) return;
    lv_area_t a; lv_obj_get_coords(row, &a);
    int cy = (a.y1 + a.y2) / 2;

    int opa = lv_obj_get_style_opa(row, 0);
    if(opa != r->opa_set) r->opa = opa;
    int f = cy > FADE_BOT ? (FADE_END - cy) * 8 / (FADE_END - FADE_BOT)
          : cy < top + FADE_TOP ? (cy - top + 12) * 8 / (FADE_TOP + 12) : 8;
    f = LV_CLAMP(0, f, 8);
    r->opa_set = r->opa * f / 8;
    if(opa != r->opa_set) lv_obj_set_style_opa(row, r->opa_set, 0);
    if(!f) return;

    int w = lv_obj_get_style_width(row, 0);
    if(w == LV_SIZE_CONTENT || LV_COORD_IS_PCT(w)) return;
    if(w != r->w_set) r->w = w;
    if(r->w < 200) return;                                    /* a button of its own, not a row */
    if(!lv_obj_check_type(row, &lv_label_class)){
        if(lv_obj_get_style_height(row, 0) == LV_SIZE_CONTENT) return;   /* its height depends on its width */
        for(uint32_t i = 0; i < lv_obj_get_child_count(row); i++){
            lv_obj_t *c = lv_obj_get_child(row, (int32_t)i);
            if(lv_obj_has_flag(c, LV_OBJ_FLAG_CLICKABLE) && lv_obj_get_width(c) > 60){ buttons(row, r, 2 * round_half(cy) + 16); return; }
        }
    } else if(lv_label_get_long_mode(row) == LV_LABEL_LONG_WRAP && lv_obj_get_height(row) > 40) return;
    r->w_set = LV_MIN(r->w, LV_MAX(2 * round_half(cy), ROW_MIN)) / 4 * 4;
    if(r->w - r->w_set < 4) r->w_set = r->w;
    int d = r->w - r->w_set;
    if(w != r->w_set) lv_obj_set_width(row, r->w_set);
    if(lv_obj_has_flag(row, LV_OBJ_FLAG_IGNORE_LAYOUT)){      /* placed by hand (rowpool.c), not centred by the list */
        int x = lv_obj_get_style_x(row, 0);
        if(x != r->x_set) r->x = x;
        r->x_set = r->x + d / 2;
        if(x != r->x_set) lv_obj_set_x(row, r->x_set);
    }
    parts(row, r, d);
}

static void list_deleted(lv_event_t *e){
    for(int i = 0; i < LISTS_MAX; i++) if(g_lists[i] == lv_event_get_target(e)) g_lists[i] = NULL;
}
static void add(lv_obj_t *list, int full){
    for(int i = 0; i < LISTS_MAX; i++) if(!g_lists[i]){
        g_lists[i] = list; g_full[i] = (unsigned char)full;
        lv_obj_add_event_cb(list, list_deleted, LV_EVENT_DELETE, NULL);
        return;
    }
}
void round_box(lv_obj_t *list){ add(list, 0); }
void round_list(lv_obj_t *list){
    lv_obj_set_height(list, 360 - lv_obj_get_style_y(list, 0));
    add(list, 1);
}

void round_pass(void){
    for(int i = 0; i < LISTS_MAX; i++){
        lv_obj_t *l = g_lists[i];
        if(!l || !lv_obj_is_visible(l)) continue;
        lv_obj_update_layout(l);
        lv_area_t a; lv_obj_get_coords(l, &a);
        int top = a.y1;
        if(g_full[i]){
            int pad = lv_obj_get_style_pad_bottom(l, 0);
            int end = top + lv_obj_get_scroll_top(l) + lv_obj_get_height(l) + lv_obj_get_scroll_bottom(l) - pad;
            int want = end <= FITS_Y ? 0 : 360 - END_Y - 26;
            if(pad != want) lv_obj_set_style_pad_bottom(l, want, 0);
        }
        uint32_t n = lv_obj_get_child_count(l);
        for(uint32_t k = 0; k < n; k++){
            lv_obj_t *row = lv_obj_get_child(l, (int32_t)k);
            lv_obj_get_coords(row, &a);
            if(lv_obj_has_flag(row, LV_OBJ_FLAG_HIDDEN) || a.y2 < top || a.y1 > 360) continue;
            if(lv_obj_get_height(row) > 110) continue;        /* a page of its own (lyrics, a cover) */
            shape(row, top);
        }
    }
}
