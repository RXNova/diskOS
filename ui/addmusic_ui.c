/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
/* Apps > Music Manager (SCR_ADDMUSIC): the address and code to open on a phone or computer, then the progress,
 * and the question whether that browser may change things. The server (addmusic.c) runs only while this screen is open; the saver, a dark panel and Quick Settings over it count
 * as open. The timer lives as long as there is something to watch, including the scan that follows. */
#include "addmusic.h"
#include "ipc.h"
#include "power.h"
#include "round.h"
#include "scanner.h"
#include "screens.h"
#include "sdio.h"
#include "theme.h"
#include "theme_kit.h"
#include "i18n.h"
#include <arpa/inet.h>
#include <net/if.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <unistd.h>

#define CARD "/tmp/sdcard"
int ui_screen_backlight_on(void);

enum { V_NONE, V_WIFI, V_SOURCE, V_CARD, V_STARTING, V_INVITE, V_JOINED, V_ASK, V_BUSY, V_DONE, V_IDLE, V_CODES };
static lv_obj_t *g_body, *g_ring, *g_big, *g_count, *g_name, *g_note;
static lv_timer_t *g_timer;
static int g_view, g_paused, g_was_busy;
static unsigned g_scanned, g_scanned_edits;   /* the additions and changes the last scan has seen */
static char g_shown[64], g_ip[16];       /* what the invitation shows */

static int wlan_ip(char *out, int n){
    int s = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0); if(s < 0) return 0;
    struct ifreq r; memset(&r, 0, sizeof r); snprintf(r.ifr_name, sizeof r.ifr_name, "wlan0");
    int ok = ioctl(s, SIOCGIFADDR, &r) == 0;
    if(ok) snprintf(out, (size_t)n, "%s", inet_ntoa(((struct sockaddr_in *)(void *)&r.ifr_addr)->sin_addr));
    close(s);
    return ok && strcmp(out, "0.0.0.0");
}
static int open_here(void){ int s = screen_current(); return s == SCR_ADDMUSIC || s == SCR_SAVER || s == SCR_QUICK; }

static lv_obj_t *text(const char *s, const lv_font_t *font, theme_color_role_t color){
    lv_obj_t *l = lv_label_create(g_body);
    lv_label_set_text(l, s);
    lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(l, 260);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, theme_color(color), 0);
    return l;
}
static void button(const char *s, lv_event_cb_t cb, const char *action, int main){
    lv_obj_t *b = lv_button_create(g_body);
    lv_color_t accent = main ? ui_current_accent() : TC(SURFACE_STRONG);
    lv_obj_set_size(b, 190, 48);
    lv_obj_set_style_radius(b, 24, 0);
    lv_obj_set_style_shadow_width(b, 0, 0);
    lv_obj_set_style_bg_color(b, accent, 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    ui_on(b, cb, LV_EVENT_CLICKED, NULL, action, UI_CORE);
    lv_obj_t *l = lv_label_create(b);
    lv_label_set_text(l, s);
    lv_obj_set_style_text_font(l, TF(UI_18), 0);
    lv_obj_set_style_text_color(l, theme_on_color(accent), 0);
    lv_obj_center(l);
}
static void wifi_cb(lv_event_t *e){ (void)e; wifi_open(); }
static int start(void){ return wlan_ip(g_ip, sizeof g_ip) && addmusic_start(g_ip, CARD) == 0; }
static void allow_cb(lv_event_t *e){ (void)e; addmusic_allow(1); g_view = V_NONE; }
static void refuse_cb(lv_event_t *e){ (void)e; addmusic_allow(0); g_view = V_NONE; }
static void again_cb(lv_event_t *e){ (void)e; start(); g_view = V_NONE; }

static void songs(char *b, size_t n, int count){
    if(count == 1) snprintf(b, n, "%s", tr("1 song added")); else snprintf(b, n, tr("%d songs added"), count);
}
static void build(int view, const am_status_t *st){
    char b[96];
    lv_obj_clean(g_body);
    lv_obj_scroll_to_y(g_body, 0, LV_ANIM_OFF);
    g_big = g_count = g_name = g_note = NULL;
    if(view == V_BUSY) lv_obj_remove_flag(g_ring, LV_OBJ_FLAG_HIDDEN); else lv_obj_add_flag(g_ring, LV_OBJ_FLAG_HIDDEN);
    /* the invitation fills the screen; the others are a few lines, in the middle of it */
    lv_obj_set_flex_align(g_body, view == V_INVITE ? LV_FLEX_ALIGN_START : LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    switch(view){
    case V_WIFI:
        text(tr("Connect to Wi-Fi to manage music from a phone or computer"), TF(UI_18), THEME_CLR_TEXT_PRIMARY);
        button(tr("Wi-Fi"), wifi_cb, "addmusic.wifi", 1);
        break;
    case V_SOURCE: text(tr("Return to local playback to manage music"), TF(UI_18), THEME_CLR_TEXT_PRIMARY); break;
    case V_CARD: text(tr("SD card is not ready"), TF(UI_18), THEME_CLR_TEXT_PRIMARY); break;
    case V_STARTING: text(tr("Starting..."), TF(UI_18), THEME_CLR_TEXT_SECONDARY); break;
    case V_INVITE: {
        char address[32], url[64];
        if(st->port == 80) snprintf(address, sizeof address, "%s", g_ip);
        else snprintf(address, sizeof address, "%s:%d", g_ip, st->port);
        snprintf(url, sizeof url, "http://%s/#%s", address, st->code);    /* the part after # stays in the browser */
        lv_obj_t *qr = lv_qrcode_create(g_body);
        lv_qrcode_set_size(qr, 116);
        lv_qrcode_set_dark_color(qr, TC(FIXED_QR_DARK));
        lv_qrcode_set_light_color(qr, TC(FIXED_QR_LIGHT));
        lv_qrcode_update(qr, url, (uint32_t)strlen(url));
        lv_obj_set_style_border_width(qr, 5, 0);
        lv_obj_set_style_border_color(qr, TC(FIXED_QR_LIGHT), 0);
        text(tr("Scan, or open in a browser"), TF(UI_14), THEME_CLR_TEXT_MUTED);
        text(address, TF(UI_18), THEME_CLR_TEXT_PRIMARY);
        snprintf(b, sizeof b, "%.3s %.3s", st->code, st->code + 3);
        lv_obj_set_style_text_color(text(b, TF(UI_28), THEME_CLR_TEXT_PRIMARY), ui_current_accent(), 0);
        break; }
    case V_JOINED:
        text(tr("Connected"), TF(UI_24), THEME_CLR_TEXT_PRIMARY);
        text(tr("Go on in the browser"), TF(UI_16), THEME_CLR_TEXT_SECONDARY);
        if(st->allowed) text(tr("Changes allowed until you leave this screen"), TF(UI_14), THEME_CLR_TEXT_MUTED);
        break;
    case V_ASK:
        text(tr("Allow changes?"), TF(UI_24), THEME_CLR_TEXT_PRIMARY);
        text(tr("Let the browser move, rename and delete music"), TF(UI_16), THEME_CLR_TEXT_SECONDARY);
        button(tr("Allow"), allow_cb, "addmusic.allow", 1);
        button(tr("Not now"), refuse_cb, "addmusic.refuse", 0);
        break;
    case V_BUSY:
        g_big = text("", TF(UI_40), THEME_CLR_TEXT_PRIMARY);
        g_count = text("", TF(UI_16), THEME_CLR_TEXT_SECONDARY);
        g_name = text("", ui_font_cjk(16), THEME_CLR_TEXT_PRIMARY);
        lv_label_set_long_mode(g_name, LV_LABEL_LONG_DOT);
        lv_obj_set_height(g_name, lv_font_get_line_height(ui_font_cjk(16)));
        g_note = text("", TF(UI_14), THEME_CLR_TEXT_MUTED);
        break;
    case V_DONE:
        g_big = text("", TF(UI_24), THEME_CLR_TEXT_PRIMARY);
        g_note = text("", TF(UI_16), THEME_CLR_TEXT_SECONDARY);
        break;
    case V_IDLE:
        text(tr("Turned off after 10 minutes without use"), TF(UI_18), THEME_CLR_TEXT_PRIMARY);
        button(tr("Turn on"), again_cb, "addmusic.again", 1);
        break;
    case V_CODES:
        text(tr("Turned off: too many wrong codes"), TF(UI_18), THEME_CLR_TEXT_PRIMARY);
        button(tr("Turn on"), again_cb, "addmusic.again", 1);
        break;
    }
}
static void set(lv_obj_t *l, const char *s){ if(l && strcmp(lv_label_get_text(l), s)) lv_label_set_text(l, s); }
static void update(const am_status_t *st){
    char b[160];
    if(g_view == V_BUSY){
        snprintf(b, sizeof b, "%d%%", st->percent); set(g_big, b);
        snprintf(b, sizeof b, tr("%d of %d"), st->index, st->count); set(g_count, b);
        set(g_name, st->name);
        b[0] = 0;
        if(st->rate) snprintf(b, sizeof b, "%u.%u MB/s", st->rate / 1000000u, st->rate / 100000u % 10u);
        set(g_note, b);
        if(lv_arc_get_value(g_ring) != st->percent) lv_arc_set_value(g_ring, st->percent);
    } else if(g_view == V_DONE){
        songs(b, sizeof b, st->added); set(g_big, b);
        set(g_note, scanner_active() || st->changes != g_scanned || st->edits != g_scanned_edits ? tr("Updating the library...") : tr("Send more, or go back"));
    }
}
static void tick(lv_timer_t *t){
    am_status_t st; addmusic_status(&st);
    int here = open_here(), on = st.state == AM_ON;
    if(!here && on && addmusic_running()){
        addmusic_stop();
        if(st.busy) ui_toast(tr("Stopped receiving music"));
    }
    /* the card is busy enough: hold playback, once per batch (Play still works) */
    if(st.receiving && !g_paused){ g_paused = 1; if(ui_is_playing()){ ui_note_transport_sent(); ipc_send_cmd("0201000C0000"); } }
    if(!st.busy) g_paused = 0;
    if(st.busy != g_was_busy){ g_was_busy = st.busy; power_set_hold(POWER_HOLD_ADDMUSIC, st.busy); }
    int due = st.changes != g_scanned || st.edits != g_scanned_edits;
    if(due && !st.busy && !st.editing && !scanner_active() && sd_io_allowed() && scanner_start() == 0){ g_scanned = st.changes; g_scanned_edits = st.edits; }
    if(!here){
        if(!addmusic_running() && !st.busy && !due){ lv_timer_delete(t); g_timer = NULL; g_view = V_NONE; }
        return;
    }
    if(screen_current() != SCR_ADDMUSIC || !ui_screen_backlight_on()) return;       /* nothing to draw */
    char ip[16]; int view;
    if(on && addmusic_running()) view = st.asking ? V_ASK : st.busy ? V_BUSY : st.added ? V_DONE : st.joined ? V_JOINED : V_INVITE;
    else if(!wlan_ip(ip, sizeof ip)) view = V_WIFI;
    else if(!ui_local_playback_allowed()) view = V_SOURCE;
    else if(!sd_io_allowed()) view = V_CARD;
    else if(st.state == AM_ENDED_IDLE) view = V_IDLE;
    else if(st.state == AM_ENDED_CODES) view = V_CODES;
    else { start(); view = V_STARTING; }                 /* the last run is still closing, or it starts now */
    char shown[64] = "";
    if(view == V_JOINED && st.allowed) snprintf(shown, sizeof shown, "allowed");
    if(view == V_INVITE) snprintf(shown, sizeof shown, "%s:%d %s", g_ip, st.port, st.code);
    if(view != g_view || strcmp(shown, g_shown)){
        g_view = view; snprintf(g_shown, sizeof g_shown, "%s", shown);
        build(view, &st);
    }
    update(&st);
}

void addmusic_create(lv_obj_t *root){
    g_ring = lv_arc_create(root);
    lv_obj_set_size(g_ring, 344, 344); lv_obj_center(g_ring);
    lv_arc_set_bg_angles(g_ring, 0, 360); lv_arc_set_range(g_ring, 0, 100); lv_arc_set_rotation(g_ring, 270);
    lv_obj_set_style_arc_color(g_ring, TC(CONTROL_TRACK), LV_PART_MAIN);
    lv_obj_set_style_arc_width(g_ring, 8, LV_PART_MAIN);
    lv_obj_set_style_arc_color(g_ring, ui_current_accent(), LV_PART_INDICATOR);
    lv_obj_set_style_arc_width(g_ring, 8, LV_PART_INDICATOR);
    lv_obj_remove_style(g_ring, NULL, LV_PART_KNOB);
    lv_obj_remove_flag(g_ring, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(g_ring, LV_OBJ_FLAG_HIDDEN);
    ui_header(root, tr("Manager"));                      /* on two lines it would push the code off the screen in some themes */
    g_body = lv_obj_create(root);
    lv_obj_remove_style_all(g_body);
    lv_obj_set_size(g_body, 300, 250);
    lv_obj_align(g_body, LV_ALIGN_TOP_MID, 0, 74);
    lv_obj_set_flex_flow(g_body, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(g_body, 8, 0);
    lv_obj_set_scroll_dir(g_body, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(g_body, LV_SCROLLBAR_MODE_OFF);
}
void addmusic_open(void){
    screen_show(SCR_ADDMUSIC);
    if(!g_timer) g_timer = lv_timer_create(tick, 250, NULL);
    g_view = V_NONE;
    /* a fresh visit starts again, whatever ended the last one; a run that is still closing is started by the tick */
    lv_obj_set_style_arc_color(g_ring, ui_current_accent(), LV_PART_INDICATOR);
    if(ui_local_playback_allowed() && sd_io_allowed()) start();
    tick(g_timer);
}
