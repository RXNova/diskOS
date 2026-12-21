/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
#include "disc.h"
#include "round.h"
#include "theme.h"
#include "theme_kit.h"
#include "lvgl/src/others/snapshot/lv_snapshot.h"
#include <math.h>
#include <string.h>

#define D      360
#define RIM    2                    /* px: a faint line, so that a black screen still has an edge on a black one */
#define RIM_MIX 60                  /* of 255 */
#define RIM_AT 90                   /* px from rest within which the line fades away */

static lv_obj_t *g_layer, *g_panel, *g_under, *g_scrim;
static lv_draw_buf_t *g_pic, *g_back;     /* the moving screen, the screen beneath */

static int g_arrives;               /* the moving screen is on its way in: its travel starts out of view */

/* The moving screen is cut out by one circle that touches the middle of its leading edge (left for a page, bottom for the
 * drawer). The circle starts so large that this edge is straight and shrinks to the glass's own size, its curvature
 * growing evenly with the slide; for a page going back it is the other way round. In the moving screen's own coordinates: */
static float g_cx, g_cy, g_r;
static void circle(int done, int sideways)
{
    g_r = (D / 2) * (float)D / LV_CLAMP(1, done, D);
    g_cx = sideways ? g_r : D / 2;
    g_cy = sideways ? D / 2 : D - g_r;
}
/* the columns x1 .. x2-1 of row y that lie within r of the centre */
static void span(int y, float r, int *x1, int *x2)
{
    float dy = y + 0.5f - g_cy, h = r * r - dy * dy;
    *x1 = *x2 = D / 2;
    if (h <= 0) return;
    h = sqrtf(h);
    float l = ceilf(g_cx - h - 0.5f), e = floorf(g_cx + h - 0.5f) + 1;
    *x1 = l < 0 ? 0 : l > D ? D : (int)l;
    *x2 = e < *x1 ? *x1 : e > D ? D : (int)e;
}

/* a of 255 from `from` to `to`, two channels at a time */
static inline uint32_t mix(uint32_t from, uint32_t to, uint32_t a)
{
    uint32_t b = 256 - a;
    return 0xFF000000u | ((((from & 0xFF00FF) * b + (to & 0xFF00FF) * a) >> 8) & 0xFF00FF)
                       | ((((from & 0x00FF00) * b + (to & 0x00FF00) * a) >> 8) & 0x00FF00);
}
static void back_run(uint32_t *out, const uint32_t *in, int n, uint32_t scrim, uint32_t dim)
{
    if (n <= 0) return;
    if (!dim) { memcpy(out, in, (size_t)n * 4); return; }
    for (int i = 0; i < n; i++) out[i] = mix(in[i], scrim, dim);
}

/* Nothing beneath is drawn, so this is the first thing in the buffer: the rows go straight in, without a draw task. If
 * they cannot, the plain fill is what shows. */
static void layer_draw(lv_event_t *e)
{
    lv_layer_t *l = lv_event_get_layer(e);
    lv_draw_buf_t *b = l->draw_buf;
    if (!b || !g_pic || !g_back || lv_color_format_get_size(b->header.cf) != 4) return;
    lv_event_stop_processing(e);
    lv_area_t scr = { 0, 0, D - 1, D - 1 }, a;
    if (!_lv_area_intersect(&a, &l->_clip_area, &l->buf_area) || !_lv_area_intersect(&a, &a, &scr)) return;
    int px = lv_obj_get_style_x(g_panel, 0), py = lv_obj_get_style_y(g_panel, 0);
    int gone = LV_ABS(px) + LV_ABS(py), line = LV_MIN(gone, RIM_AT);
    /* How round the edge is, 0 to D. A page is the full circle at rest and straight at the far end, so going back undoes
     * going forward; the drawer grows round on its way out as well. */
    int done = g_arrives || px ? LV_MAX(D - gone, 0) : gone;
    circle(done, px != 0);
    uint32_t dim = !g_scrim || lv_obj_has_flag(g_scrim, LV_OBJ_FLAG_HIDDEN) ? 0
                 : lv_obj_get_style_opa(g_scrim, 0) * lv_obj_get_style_bg_opa(g_scrim, 0) / 255;   /* a slide sets one, a drag the other */
    uint32_t scrim = lv_color_to_u32(TC(SCRIM)), rim = lv_color_to_u32(TC(OUTLINE_BRIGHT));
    for (int y = a.y1; y <= a.y2; y++) {
        uint32_t *out = (uint32_t *)(void *)(b->data + (size_t)(y - l->buf_area.y1) * b->header.stride) - l->buf_area.x1;
        const uint32_t *back = (const uint32_t *)(const void *)(g_back->data + (size_t)y * g_back->header.stride);
        int r = y - py;
        if (r < 0 || r >= D) { back_run(out + a.x1, back + a.x1, a.x2 - a.x1 + 1, scrim, dim); continue; }
        const uint32_t *pic = (const uint32_t *)(const void *)(g_pic->data + (size_t)r * g_pic->header.stride);
        int o1, o2, i1, i2;                                /* the moving screen, and the part of it clear of the edge */
        span(r, g_r + 0.5f, &o1, &o2);
        span(r, g_r - RIM - 1, &i1, &i2);
        if (i2 <= i1) i1 = i2 = o2;                        /* all edge */
        int x1 = LV_MAX(a.x1, px + o1), x2 = LV_MIN(a.x2 + 1, px + o2);
        if (x2 <= x1) { back_run(out + a.x1, back + a.x1, a.x2 - a.x1 + 1, scrim, dim); continue; }
        back_run(out + a.x1, back + a.x1, x1 - a.x1, scrim, dim);
        back_run(out + x2, back + x2, a.x2 + 1 - x2, scrim, dim);
        int s1 = LV_MAX(x1, px + i1), s2 = LV_MIN(x2, px + i2);
        if (s2 > s1) memcpy(out + s1, pic + (s1 - px), (size_t)(s2 - s1) * 4);
        float dy = r + 0.5f - g_cy;
        for (int x = x1; x < x2; x++) {
            if (x >= px + i1 && x < px + i2) { x = px + i2 - 1; continue; }
            float dx = x - px + 0.5f - g_cx, in = g_r - sqrtf(dx * dx + dy * dy);          /* px inside the edge */
            float m = in <= RIM ? RIM_MIX : in < RIM + 1 ? (RIM + 1 - in) * RIM_MIX : 0;
            uint32_t c = mix(pic[x - px], rim, (uint32_t)m * line / RIM_AT);
            uint32_t cov = in >= 0.5f ? 255 : in <= -0.5f ? 0 : (uint32_t)((in + 0.5f) * 255);
            out[x] = cov == 255 ? c : mix(dim ? mix(back[x], scrim, dim) : back[x], c, cov);
        }
    }
}
static void layer_deleted(lv_event_t *e){ (void)e; g_layer = NULL; disc_end(); }

/* A picture of a screen at rest, styled and laid out as it will be on arrival. */
lv_draw_buf_t *disc_picture(lv_obj_t *root)
{
    int x = lv_obj_get_style_x(root, 0), y = lv_obj_get_style_y(root, 0), hidden = lv_obj_has_flag(root, LV_OBJ_FLAG_HIDDEN);
    if (x) lv_obj_set_x(root, 0);
    if (y) lv_obj_set_y(root, 0);
    if (hidden) lv_obj_remove_flag(root, LV_OBJ_FLAG_HIDDEN);
    kit_pass(root);
    lv_obj_update_layout(root);
    round_pass();
    lv_draw_buf_t *b = lv_snapshot_take(root, LV_COLOR_FORMAT_NATIVE);
    if (b && (b->header.w != D || b->header.h != D)) { lv_draw_buf_destroy(b); b = NULL; }
    if (hidden) lv_obj_add_flag(root, LV_OBJ_FLAG_HIDDEN);
    if (x) lv_obj_set_x(root, x);
    if (y) lv_obj_set_y(root, y);
    return b;
}

void disc_picture_free(lv_draw_buf_t *b){ if (b) lv_draw_buf_destroy(b); }
void disc_front(void){ if (g_layer) lv_obj_move_foreground(g_layer); }

void disc_begin(lv_obj_t *panel, lv_obj_t *under, lv_obj_t *scrim, int arrives)
{
    disc_end();
    if (!panel || !under) return;
    lv_draw_buf_t *back = disc_picture(under);
    disc_begin_with(panel, under, scrim, back ? disc_picture(panel) : NULL, back, arrives);
}

void disc_begin_with(lv_obj_t *panel, lv_obj_t *under, lv_obj_t *scrim, lv_draw_buf_t *pic, lv_draw_buf_t *back, int arrives)
{
    disc_end();
    g_arrives = arrives;
    g_pic = pic; g_back = back;
    if (!g_back || !g_pic) { disc_end(); return; }
    g_panel = panel; g_under = under; g_scrim = scrim;
    g_layer = lv_obj_create(lv_obj_get_parent(under));
    lv_obj_remove_style_all(g_layer);
    lv_obj_set_size(g_layer, D, D);
    lv_obj_remove_flag(g_layer, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);   /* touch reaches the real screens */
    /* opaque, so nothing under it is drawn; its own fill never is either (layer_draw comes first and ends the event) */
    lv_obj_set_style_bg_color(g_layer, TC(CANVAS), 0);
    lv_obj_set_style_bg_opa(g_layer, LV_OPA_COVER, 0);
    kit_isolate(g_layer);
    lv_obj_add_event_cb(g_layer, layer_draw, LV_EVENT_DRAW_MAIN | LV_EVENT_PREPROCESS, NULL);
    lv_obj_add_event_cb(g_layer, layer_deleted, LV_EVENT_DELETE, NULL);
}

void disc_end(void)
{
    if (g_layer) { lv_obj_t *o = g_layer; g_layer = NULL; lv_obj_remove_event_cb(o, layer_deleted); lv_obj_delete(o); }
    disc_picture_free(g_pic);
    disc_picture_free(g_back);
    g_back = g_pic = NULL;
    g_panel = g_under = g_scrim = NULL;
}
