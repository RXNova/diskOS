/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
#include "screens.h"
#include "i18n.h"
#include "theme.h"
#include "theme_kit.h"
#include "theme_engine.h"
#include <stdio.h>
#include <string.h>

/* On-screen keyboard shaped to the 360px round panel: the natural QWERTY taper
 * (10/9/7 keys) follows the circle's narrowing chord, so each row is centred and
 * sized to the chord it sits on. The field and Cancel share one line above it.
 * The keys are drawn as buttons, but one touch layer over all of them takes the
 * finger: a touch in a gap or past a row's end goes to the nearest key, a slide
 * moves to the letter under the finger, and the letter is typed on release. */

/* ---- semicircle keyboard ------------------------------------------------- */
#define SKB_W 360
#define SKB_Y 130            /* keyboard occupies y 130..360                    */
#define SKB_H 230
#define SKB_REACH 26         /* a touch this far outside every key still finds the nearest */
#define SKB_STICK 6          /* a finger leaves its key only this far past the edge: a rolling tap stays put */
#define SKB_POP 44           /* the letter preview above the finger */
#define SKB_MAX_KEYS 31

typedef enum { SKB_LOWER, SKB_UPPER, SKB_NUM, SKB_SYM } skb_mode_t;
typedef enum { SKB_CHAR, SKB_SHIFT, SKB_MODE, SKB_SPACE, SKB_BKSP, SKB_OK } skb_kind_t;

typedef struct skb_s skb_t;
typedef struct { skb_t *ctx; skb_kind_t kind; uint8_t row, col; lv_obj_t *btn, *label; } skb_key_t;
struct skb_s {
    lv_obj_t *kb, *ta;
    void (*submit)(void);
    skb_mode_t mode;
    skb_key_t keys[SKB_MAX_KEYS];
    uint8_t key_count;
    skb_key_t *down;             /* the key under the finger, NULL = none (a release types nothing) */
    uint8_t typing;              /* the touch began on a letter or space: it may slide to another one */
    uint8_t repeats;             /* held backspace: deletes so far */
    lv_obj_t *pop, *pop_label;
};

static const char skb_lower[3][11] = { "qwertyuiop", "asdfghjkl", "zxcvbnm" };
static const char skb_upper[3][11] = { "QWERTYUIOP", "ASDFGHJKL", "ZXCVBNM" };
static const char skb_numr [3][11] = { "1234567890", "-/:;()$&@", ".,?!'\"+" };
/* second symbol page (iOS "#+=" style) - the chars not on the number page,
 * incl. the ones Wi-Fi passwords commonly need: _ # % = * ^ etc. All printable
 * ASCII, so montserrat renders them. Row lengths must match skb_rows (10/9/7). */
static const char skb_syms [3][11] = { "[]{}#%^*+=", "_\\|~<>/-:", ";()&$!?" };

typedef struct { int16_t y; uint8_t h, count, gap, key_w; const uint8_t *widths; } skb_rowl_t;
static const uint8_t skb_util_w[5] = { 32, 32, 73, 34, 34 };  /* Aa 123 space bksp OK */
/* chord = the circle's width at the row's narrower edge; the keys' rounded corners keep clear of it */
static const skb_rowl_t skb_rows[4] = {
    {134, 45, 10, 3, 32, NULL},          /* qwertyuiop  total 347 (chord 348) */
    {183, 45,  9, 3, 35, NULL},          /* asdfghjkl   total 339 (chord 347) */
    {232, 45,  7, 4, 39, NULL},          /* zxcvbnm     total 297 (chord 303) */
    {281, 40,  5, 3,  0, skb_util_w},    /* utility     total 217 (chord 223) */
};

static int16_t skb_row_w(const skb_rowl_t *r){
    int16_t w = 0;
    for(uint8_t i=0;i<r->count;i++) w += r->widths ? r->widths[i] : r->key_w;
    if(r->count>1) w += (int16_t)(r->count-1)*r->gap;
    return w;
}
static char skb_char(const skb_t *c, uint8_t row, uint8_t col){
    if(c->mode==SKB_SYM)   return skb_syms [row][col];
    if(c->mode==SKB_NUM)   return skb_numr [row][col];
    if(c->mode==SKB_UPPER) return skb_upper[row][col];
    return skb_lower[row][col];
}
static void skb_refresh(skb_t *c){
    for(uint8_t i=0;i<c->key_count;i++){
        skb_key_t *k=&c->keys[i];
        switch(k->kind){
        case SKB_CHAR: { char s[2]={ skb_char(c,k->row,k->col), 0 }; lv_label_set_text(k->label,s); break; }
        case SKB_SHIFT:
            /* on letter pages = case shift; on number/symbol pages = toggle the
             * two symbol pages (NUM <-> SYM), iOS "#+=" / "123" style. */
            if(c->mode==SKB_NUM){      lv_label_set_text(k->label,"#+="); lv_obj_remove_state(k->btn,LV_STATE_CHECKED); }
            else if(c->mode==SKB_SYM){ lv_label_set_text(k->label,"123"); lv_obj_remove_state(k->btn,LV_STATE_CHECKED); }
            else {
                lv_label_set_text(k->label,"Aa");
                if(c->mode==SKB_UPPER) lv_obj_add_state(k->btn,LV_STATE_CHECKED);
                else                   lv_obj_remove_state(k->btn,LV_STATE_CHECKED);
            }
            break;
        case SKB_MODE:  lv_label_set_text(k->label,
                            (c->mode==SKB_NUM||c->mode==SKB_SYM)?"abc":"123"); break;
        case SKB_SPACE: lv_label_set_text(k->label,tr("space")); break;
        case SKB_BKSP:  lv_label_set_text(k->label,LV_SYMBOL_BACKSPACE); break;
        case SKB_OK:    lv_label_set_text(k->label,LV_SYMBOL_OK); break;
        }
        lv_obj_center(k->label);
    }
}
static void skb_act(skb_key_t *k){
    skb_t *c=k->ctx;
    switch(k->kind){
    case SKB_CHAR: {
        char s[2]={ skb_char(c,k->row,k->col), 0 };
        lv_textarea_add_text(c->ta,s);
        if(c->mode==SKB_UPPER){ c->mode=SKB_LOWER; skb_refresh(c); }
        break; }
    case SKB_SHIFT:
        if(c->mode==SKB_NUM)      c->mode = SKB_SYM;            /* number page -> symbol page */
        else if(c->mode==SKB_SYM) c->mode = SKB_NUM;            /* symbol page -> number page */
        else c->mode = (c->mode==SKB_UPPER)?SKB_LOWER:SKB_UPPER;/* letter case shift */
        skb_refresh(c); break;
    case SKB_MODE:  /* "123"/"abc": jump between letters and the number/symbol pages */
        c->mode = (c->mode==SKB_NUM||c->mode==SKB_SYM)?SKB_LOWER:SKB_NUM; skb_refresh(c); break;
    case SKB_SPACE: lv_textarea_add_text(c->ta," "); break;
    case SKB_BKSP:  lv_textarea_delete_char(c->ta); break;
    case SKB_OK:    if(c->submit) c->submit(); break;
    }
}
/* a click sent to the key itself; a finger never gets here, the touch layer above the keys takes it */
static void skb_key_cb(lv_event_t *e){
    if(lv_event_get_code(e)==LV_EVENT_CLICKED) skb_act(lv_event_get_user_data(e));
}

/* ---- touch: nearest key, slide to correct, type on release ---- */
static int skb_types(const skb_key_t *k){ return k->kind==SKB_CHAR || k->kind==SKB_SPACE; }
/* how far the point is outside the key (0,0 = on it) */
static void skb_outside(const skb_key_t *k, const lv_point_t *p, int32_t *dx, int32_t *dy){
    lv_area_t a; lv_obj_get_coords(k->btn,&a);
    *dx = p->x<a.x1 ? a.x1-p->x : p->x>a.x2 ? p->x-a.x2 : 0;
    *dy = p->y<a.y1 ? a.y1-p->y : p->y>a.y2 ? p->y-a.y2 : 0;
}
static skb_key_t *skb_nearest(skb_t *c, const lv_point_t *p, int typing_only){
    skb_key_t *best=NULL; int32_t best_d=SKB_REACH*SKB_REACH+1;
    for(uint8_t i=0;i<c->key_count;i++){
        skb_key_t *k=&c->keys[i]; int32_t dx,dy;
        if(typing_only && !skb_types(k)) continue;
        skb_outside(k,p,&dx,&dy);
        if(dx*dx+dy*dy<best_d){ best_d=dx*dx+dy*dy; best=k; }
    }
    return best;
}
static void skb_set_down(skb_t *c, skb_key_t *k){
    if(k==c->down) return;
    if(c->down) lv_obj_remove_state(c->down->btn,LV_STATE_PRESSED);
    c->down=k;
    if(k) lv_obj_add_state(k->btn,LV_STATE_PRESSED);
    if(!k || k->kind!=SKB_CHAR){ lv_obj_add_flag(c->pop,LV_OBJ_FLAG_HIDDEN); return; }
    char s[2]={ skb_char(c,k->row,k->col), 0 };
    lv_label_set_text(c->pop_label,s);
    /* above the key, moved in where the circle is narrower than the row */
    lv_area_t a; lv_obj_get_coords(k->btn,&a);
    int32_t y=a.y1-SKB_POP-2, dy=180-y;
    int32_t half=lv_sqrt32((uint32_t)(180*180-dy*dy))-2;
    int32_t x=LV_CLAMP(180-half,(a.x1+a.x2+1-SKB_POP)/2,180+half-SKB_POP);
    lv_obj_set_pos(c->pop,x,y);
    lv_obj_remove_flag(c->pop,LV_OBJ_FLAG_HIDDEN);
}
static void skb_touch_cb(lv_event_t *e){
    skb_t *c=lv_event_get_user_data(e);
    lv_indev_t *in=lv_indev_active();
    lv_point_t p;
    if(!in) return;
    lv_indev_get_point(in,&p);
    switch(lv_event_get_code(e)){
    case LV_EVENT_PRESSED:
        skb_set_down(c,skb_nearest(c,&p,0));
        c->typing = c->down && skb_types(c->down);
        c->repeats = 0;
        if(c->down && c->down->kind==SKB_BKSP) skb_act(c->down);   /* deletes at once, then repeats while held */
        break;
    case LV_EVENT_PRESSING:
        if(c->down){
            int32_t dx,dy; skb_outside(c->down,&p,&dx,&dy);
            if(dx<=SKB_STICK && dy<=SKB_STICK) break;
            /* the function keys do not slide: off the key cancels it, so a slide can never save or delete */
            if(!c->typing){ if(dx>SKB_REACH || dy>SKB_REACH) skb_set_down(c,NULL); break; }
        }
        if(c->typing) skb_set_down(c,skb_nearest(c,&p,1));         /* NULL up in the field: lifting there types nothing */
        break;
    case LV_EVENT_LONG_PRESSED_REPEAT:
        if(c->down && c->down->kind==SKB_BKSP){
            skb_act(c->down);
            if(c->repeats<10) c->repeats++;
            else skb_act(c->down);                                 /* a long hold goes twice as fast */
        }
        break;
    case LV_EVENT_RELEASED: {
        skb_key_t *k=c->down;
        skb_set_down(c,NULL);
        if(k && k->kind!=SKB_BKSP) skb_act(k);                     /* last: OK may close the keyboard */
        break; }
    case LV_EVENT_PRESS_LOST: skb_set_down(c,NULL); break;
    default: break;
    }
}
static void skb_del_cb(lv_event_t *e){ lv_free(lv_event_get_user_data(e)); }
static void skb_add(skb_t *c, skb_kind_t kind, uint8_t row, uint8_t col,
                    int16_t x, int16_t y, int16_t w, int16_t h){
    if(c->key_count>=SKB_MAX_KEYS) return;
    skb_key_t *k=&c->keys[c->key_count++];
    memset(k,0,sizeof *k);
    k->ctx=c; k->kind=kind; k->row=row; k->col=col;
    k->btn=lv_button_create(c->kb);
    kit_tag_fill(k->btn, kind == SKB_BKSP || kind == SKB_OK ? KIT_ICON_BUTTON : KIT_BUTTON, KIT_FILL_NEUTRAL);
    lv_obj_set_pos(k->btn,x,y);
    lv_obj_set_size(k->btn,w,h);
    lv_obj_remove_flag(k->btn,LV_OBJ_FLAG_SCROLLABLE);
    ui_on(k->btn, skb_key_cb, LV_EVENT_CLICKED, k, "kbinput.skb_key", UI_CORE);
    lv_obj_set_style_radius(k->btn,7,0);
    lv_obj_set_style_border_width(k->btn,1,0);
    lv_obj_set_style_border_color(k->btn,TC(BORDER_STRONG),0);
    lv_obj_set_style_bg_color(k->btn,TC(KEY_SURFACE),0);
    lv_obj_set_style_bg_color(k->btn,TC(KEY_PRESSED),LV_STATE_PRESSED);
    lv_obj_set_style_bg_color(k->btn,TC(KEY_SELECTED),LV_STATE_CHECKED);
    lv_obj_set_style_pad_all(k->btn,0,0);
    k->label=lv_label_create(k->btn);
    lv_obj_set_style_text_font(k->label,kind==SKB_CHAR ? TF(UI_20) : TF(UI_16),0);
    lv_obj_set_style_text_color(k->label,kind!=SKB_OK ? TC(KEY_TEXT) :
        theme_def() ? TC(ACCENT_PRIMARY) : TC(STATUS_SUCCESS),0);   /* confirm: go colour */
}
static lv_obj_t *skb_create(lv_obj_t *parent, lv_obj_t *ta, void (*submit)(void)){
    skb_t *c=lv_malloc(sizeof *c);
    if(!c) return NULL;
    memset(c,0,sizeof *c);
    c->ta=ta; c->submit=submit; c->mode=SKB_LOWER;
    c->kb=lv_obj_create(parent);
    lv_obj_set_size(c->kb,SKB_W,SKB_H);
    lv_obj_set_pos(c->kb,0,SKB_Y);
    lv_obj_remove_flag(c->kb,LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_opa(c->kb,LV_OPA_TRANSP,0);
    lv_obj_set_style_border_width(c->kb,0,0);
    lv_obj_set_style_pad_all(c->kb,0,0);
    lv_obj_add_event_cb(c->kb,skb_del_cb,LV_EVENT_DELETE,c);
    for(uint8_t row=0;row<4;row++){
        const skb_rowl_t *r=&skb_rows[row];
        int16_t x=(SKB_W - skb_row_w(r))/2;
        int16_t y=r->y - SKB_Y;
        for(uint8_t col=0;col<r->count;col++){
            int16_t w = r->widths ? r->widths[col] : r->key_w;
            skb_kind_t kind=SKB_CHAR;
            if(row==3){
                switch(col){ case 0:kind=SKB_SHIFT;break; case 1:kind=SKB_MODE;break;
                             case 2:kind=SKB_SPACE;break; case 3:kind=SKB_BKSP;break;
                             default:kind=SKB_OK; }
            }
            skb_add(c,kind,row,col,x,y,w,r->h);
            x += w + r->gap;
        }
    }
    skb_refresh(c);

    lv_obj_t *touch=lv_obj_create(c->kb);          /* over every key: see skb_touch_cb */
    lv_obj_remove_style_all(touch);
    lv_obj_set_size(touch,SKB_W,SKB_H);
    lv_obj_remove_flag(touch,LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(touch,skb_touch_cb,LV_EVENT_ALL,c);

    c->pop=lv_obj_create(parent);
    lv_obj_remove_style_all(c->pop);
    kit_isolate(c->pop);
    lv_obj_remove_flag(c->pop,LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(c->pop,LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_size(c->pop,SKB_POP,SKB_POP);
    lv_obj_set_style_radius(c->pop,10,0);
    lv_obj_set_style_bg_color(c->pop,TC(KEY_PRESSED),0);
    lv_obj_set_style_bg_opa(c->pop,LV_OPA_COVER,0);
    lv_obj_set_style_border_width(c->pop,1,0);
    lv_obj_set_style_border_color(c->pop,TC(BORDER_STRONG),0);
    c->pop_label=lv_label_create(c->pop);
    lv_obj_set_style_text_font(c->pop_label,TF(UI_24),0);
    lv_obj_set_style_text_color(c->pop_label,TC(KEY_TEXT),0);
    lv_obj_center(c->pop_label);
    return c->kb;
}

/* ---- modal wrapper ------------------------------------------------------- */
static lv_obj_t *g_modal, *g_ta, *g_cancel;
static kbinput_done_cb_t g_done;
static kbinput_validator_t g_validate;
static lv_obj_t *g_reason;
static size_t g_max_bytes = 159;
void kbinput_set_byte_limit(size_t bytes){ g_max_bytes=bytes; }
static int g_keep_spaces;   /* password entry: trailing spaces are part of the secret, never stripped */

int kbinput_active(void){ return g_modal != NULL; }

static void finish(const char *result){
    kbinput_done_cb_t cb = g_done; g_done = NULL;
    if(g_modal){ lv_obj_delete_async(g_modal); g_modal = NULL; g_ta = NULL; g_cancel = NULL; }
    g_validate = NULL;
    g_reason = NULL;
    if(cb) cb(result);
}
static void do_save(void){
    const char *text = g_ta ? lv_textarea_get_text(g_ta) : "";
    if(strlen(text) > g_max_bytes){ lv_label_set_text(g_reason, tr("Text too long")); return; }
    char *buf = lv_strdup(text);
    if(!buf){ lv_label_set_text(g_reason, tr("Try saving again")); return; }
    int n = (int)strlen(buf);
    while(!g_keep_spaces && n > 0 && buf[n-1]==' ') buf[--n] = 0;
    finish(buf);
    lv_free(buf);
}
/* Validate the full raw entry before any trimming or callback. */
static void validated_save(void){
    if(!g_modal) return;
    if(g_validate){
        const char *text = lv_textarea_get_text(g_ta);
        if(strlen(text) > g_max_bytes){ lv_label_set_text(g_reason, tr("Text too long")); return; }
        char *copy = lv_strdup(text);
        if(!copy){ lv_label_set_text(g_reason, tr("Try saving again")); return; }
        /* Validation may persist the entry. Allocate before it so a successful
         * write cannot be followed by an allocation failure and a duplicate retry. */
        const char *reason = g_validate(copy);
        if(reason){ lv_label_set_text(g_reason, tr(reason)); lv_free(copy); return; }
        finish(copy);
        lv_free(copy);
    } else do_save();
}
static void cancel_btn(lv_event_t *e){ if(lv_event_get_code(e)==LV_EVENT_CLICKED) finish(NULL); }

static void clear_reason(lv_event_t *e){
    if(lv_event_get_target(e) == g_ta && g_reason)
        lv_label_set_text(g_reason, "");
}

/* Cancel, the field and the validation line move together (the validated form has a heading above them) */
#define ENTRY_X 54              /* the line spans x 54..306, inside the circle from y 54 down */
#define ENTRY_H 40
static void entry_place(int y){
    lv_obj_set_pos(g_cancel, ENTRY_X, y);
    lv_obj_set_pos(g_ta, ENTRY_X + ENTRY_H + 8, y);
    lv_obj_align(g_reason, LV_ALIGN_TOP_MID, 0, y + ENTRY_H + 4);
}
static lv_obj_t *cancel_create(lv_obj_t *parent){
    lv_obj_t *b = lv_button_create(parent);
    kit_tag_fill(b, KIT_ICON_BUTTON, KIT_FILL_NEUTRAL);
    lv_obj_remove_style_all(b);
    lv_obj_set_size(b, ENTRY_H, ENTRY_H);
    lv_obj_set_ext_click_area(b, 8);
    lv_obj_set_style_radius(b, ENTRY_H/2, 0);
    lv_obj_set_style_bg_color(b, TC(SURFACE_RAISED), 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(b, TC(RAISED_PRESSED), LV_STATE_PRESSED);
    ui_on(b, cancel_btn, LV_EVENT_CLICKED, NULL, "kbinput.cb", UI_CORE);
    lv_obj_t *l = lv_label_create(b);
    lv_label_set_text(l, LV_SYMBOL_CLOSE);
    lv_obj_set_style_text_color(l, TC(TEXT_SECONDARY), 0);
    lv_obj_center(l);
    return b;
}

/* set by kbinput_open_password() for the next open only, then consumed/reset. */
static int g_mask_next = 0;
void kbinput_open_password(const char *title, const char *initial, kbinput_done_cb_t cb){
    g_mask_next = 1;
    kbinput_open_limited(title, initial, cb, 63);
}
void kbinput_open(const char *title, const char *initial, kbinput_done_cb_t cb){
    if(g_modal) finish(NULL);
    g_done = cb;
    g_max_bytes = 159;
    g_validate = NULL;
    g_reason = NULL;

    g_modal = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(g_modal);
    lv_obj_set_size(g_modal, 360, 360);
    lv_obj_center(g_modal);
    theme_screen_bg(g_modal);                     /* a full screen: canvas plus the theme's texture, like any other */
    lv_obj_clear_flag(g_modal, LV_OBJ_FLAG_SCROLLABLE);

    g_ta = lv_textarea_create(g_modal);
    lv_textarea_set_one_line(g_ta, true);
    lv_obj_set_scroll_dir(g_ta, LV_DIR_HOR);   /* one line: allow only the cursor-follow HORIZONTAL scroll - no vertical jitter */
    lv_obj_set_scrollbar_mode(g_ta, LV_SCROLLBAR_MODE_OFF);
    if(title && title[0]) lv_textarea_set_placeholder_text(g_ta, tr(title));
    if(initial && initial[0]) lv_textarea_set_text(g_ta, initial);
    g_keep_spaces = g_mask_next;
    if(g_mask_next){ lv_textarea_set_password_mode(g_ta, true); g_mask_next = 0; }  /* masked secret entry */
    lv_obj_set_size(g_ta, 360 - 2*ENTRY_X - ENTRY_H - 8, ENTRY_H);
    lv_obj_set_style_bg_color(g_ta, TC(SURFACE), 0);
    lv_obj_set_style_text_color(g_ta, TC(TEXT_PRIMARY), 0);
    /* typed text and the placeholder ("Password for <SSID>", a playlist name on Rename) are user
     * data: route both parts through the chain so Cyrillic/CJK don't tofu (issue #3). */
    lv_obj_set_style_text_font(g_ta, TF(USER_16), 0);
    lv_obj_set_style_text_font(g_ta, TF(USER_16), LV_PART_TEXTAREA_PLACEHOLDER);
    lv_obj_set_style_border_width(g_ta, 0, 0);
    /* Pin the internal label to a FIXED one-line height so the textarea's vertical centering can't drift
     * as the measured text extent (ascenders/descenders/cursor) changes per keystroke -> no vertical bounce. */
    lv_obj_set_style_pad_top(g_ta, 8, 0); lv_obj_set_style_pad_bottom(g_ta, 8, 0);   /* 40 - 24 line = 16 -> 8/8 centres one full line */
    { lv_obj_t *ta_lbl = lv_textarea_get_label(g_ta);   /* pin to the FONT's 24px line height so the text can't clip and centring can't drift */
      if(ta_lbl){ lv_obj_set_style_min_height(ta_lbl, 24, 0); lv_obj_set_style_max_height(ta_lbl, 24, 0); } }

    g_cancel = cancel_create(g_modal);   /* the keyboard's OK key saves */

    g_reason = lv_label_create(g_modal);
    lv_label_set_text(g_reason, "");
    lv_obj_set_width(g_reason, 280);
    lv_label_set_long_mode(g_reason, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_align(g_reason, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_font(g_reason, TF(UI_14), 0);
    lv_obj_set_style_text_color(g_reason, TC(TEXT_SECONDARY), 0);
    lv_obj_add_event_cb(g_ta, clear_reason, LV_EVENT_VALUE_CHANGED, NULL);

    entry_place(54);

    skb_create(g_modal, g_ta, validated_save);
}

/* Keep caption fitting inside its band; the keyboard and validation line have
 * fixed positions in the remaining space, as on the PIN entry screen. */
static void validated_heading(const char *title){
    lv_obj_t *area=lv_obj_create(g_modal);
    lv_obj_remove_style_all(area);
    lv_obj_remove_flag(area,LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_pos(area,0,0); lv_obj_set_size(area,360,60);
    lv_obj_t *heading=ui_title_label(area,title,TF(UI_16));
    theme_title_text(heading,tr(title));
    const theme_engine_t *engine = theme_engine_active();
    if(engine && engine->title_rule){
        lv_obj_update_layout(heading);
        theme_engine_style_widget(heading, KIT_TITLE, KIT_FILL_UNKNOWN);
        lv_obj_set_style_text_letter_space(heading, engine->other_title_tracking, 0);
    } else if(theme_kit()->style) theme_kit()->style(heading,KIT_TITLE);
    if(engine && engine->block_cursor && !engine->title_rule) kit_tag(heading, KIT_TITLE);
    else kit_keep(heading);
    ui_headers_fit(area);
    lv_obj_update_layout(area);
    int bottom=lv_obj_get_y(heading)+lv_obj_get_height(heading);
    int lift=bottom>60 ? bottom-60 : 0;
    lv_obj_set_style_translate_y(heading,-lift,0);
    lv_obj_update_layout(area);
    if(theme_kit()->title_placed) theme_kit()->title_placed(heading);
}

void kbinput_open_limited(const char *title, const char *initial,
                          kbinput_done_cb_t cb, unsigned max_bytes){
    kbinput_open(title, initial, cb);
    kbinput_set_byte_limit(max_bytes);
}

void kbinput_open_validated(const char *title, const char *initial,
                            kbinput_done_cb_t cb, kbinput_validator_t validator){
    kbinput_open(title, initial, cb);
    g_validate = validator;
    if(!validator) return;
    entry_place(64);
    validated_heading(title);
}

