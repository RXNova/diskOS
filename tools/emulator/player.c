/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Stands in for the stock mq_player, without the sound. It keeps the queue in the tables the stock player uses, runs a
 * clock in place of the decoder, owns the side buttons, and answers the UI with the same frames: track and play state
 * (a202), position (a103), volume (a714), source (a607), screen sleep and wake (aa23) and power-off (aa03).
 * docs/COMMAND_MAP.md lists the commands. The UI's own launcher starts it as /usr/bin/mq_player, so the startup checks
 * that open the card run as on the Disc. */
#include <errno.h>
#include <fcntl.h>
#include <linux/input.h>
#include <mqueue.h>
#include <poll.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include "sqlite3.h"

#define EMU "/run/emu"
#define BRIGHTNESS EMU "/sys/class/backlight/backlight/brightness"
#define SAVED_VOLUME "/usr/data/fiio/emulator_volume"
#define DB "/usr/data/fiio/db/"
#define PLAYLIST_SLOT "-1000"                /* the playlist diskOS fills before it plays list type 5 */
#define COUNT(a) (int)(sizeof(a) / sizeof *(a))
enum { X_PLAY = 250, X_UP = 251, X_DOWN = 252, X_DOWN_HELD = 262, X_UP_HELD = 263, X_OFF = 264, X_SCREEN = 265,
       VOLUME_STEP = 2, REPORT_MS = 500, SAVE_MS = 10000 };

/* what the UI sets and the player keeps in SYSCONFIG */
enum { KEY_SINGLE, KEY_DOUBLE, KEY_LONG, MODE, RESUME, ARTIST_CLASS, GAP, JUMP, MAX_VOLUME };
static struct { const char *tag, *column; int value; } settings[] = {
    [KEY_SINGLE] = { "0820", "KEY_SINGLE_CLICK_SLE", 1 },   /* 1 = change the volume, else = change track */
    [KEY_DOUBLE] = { "0821", "KEY_DOUBLE_CLICK_SLE", 1 }, [KEY_LONG] = { "0822", "KEY_LONG_PRESS_SLE", 1 },
    [MODE] = { "0102", "PLAY_MODE", 0 },
    [RESUME] = { "0684", "MEMORY_PLAY", 0 },                /* 1 = the song and its position, 2 = the song */
    [ARTIST_CLASS] = { "0648", "ARTIST_CLASS_TYPE", 0 }, [GAP] = { "0647", "PLAY_GAP", 0 },
    [JUMP] = { "0687", "FOLDER_JUMP", 0 }, [MAX_VOLUME] = { "0711", "MAX_VOL", 120 },
};
enum { IN_ORDER, SHUFFLE, REPEAT_ONE, REPEAT_ALL, ONE_SONG };

static sqlite3 *songs, *config;
static int volume = 40, awake = 1, source = 8;   /* 8 = local playback */
/* the queue: LIST_SONG_0 row IDs in order, and the same IDs in LIST_SONG_3's shuffled order */
static int *queue, *shuffled, length, current;
static struct { int song, row, loved; long duration; char num[24]; } track;
static int loaded, playing;
static long position; static long long position_at, reported_at, saved_at, off_at;

static long long now_ms(void){
    struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000LL + t.tv_nsec / 1000000;
}
static void send_ui(const char *frame){
    mqd_t q = mq_open("/ui", O_WRONLY | O_NONBLOCK);
    int sent = q != (mqd_t)-1 && !mq_send(q, frame, strlen(frame), 0);
    if(!sent && errno != ENOENT && errno != EAGAIN) perror("player: /ui queue");   /* those two: the UI is starting */
    if(q != (mqd_t)-1) mq_close(q);
}
static void tell_ui(const char *tag, int value){
    char frame[16]; snprintf(frame, sizeof frame, "%s000C%04X", tag, (unsigned)value);
    send_ui(frame);
}
static int read_number(const char *path, int otherwise){
    FILE *f = fopen(path, "r"); int v = otherwise;
    if(f){ if(fscanf(f, "%d", &v) != 1) v = otherwise; fclose(f); }
    return v;
}
static void write_number(const char *path, int v){
    FILE *f = fopen(path, "w");
    if(f){ fprintf(f, "%d\n", v); fclose(f); }
}

/* ---- database: parameters are ints (i) or strings (s) ---- */
static sqlite3_stmt *prepare(sqlite3 *db, const char *sql, const char *types, va_list ap){
    sqlite3_stmt *q = NULL;
    if(sqlite3_prepare_v2(db, sql, -1, &q, NULL) != SQLITE_OK) fprintf(stderr, "player: %s: %s\n", sqlite3_errmsg(db), sql);
    for(int i = 0; q && types[i]; i++){
        if(types[i] == 'i') sqlite3_bind_int(q, i + 1, va_arg(ap, int));
        else sqlite3_bind_text(q, i + 1, va_arg(ap, const char *), -1, SQLITE_TRANSIENT);
    }
    return q;
}
static sqlite3_stmt *query(sqlite3 *db, const char *sql, const char *types, ...){
    va_list ap; va_start(ap, types); sqlite3_stmt *q = prepare(db, sql, types, ap); va_end(ap);
    return q;
}
static int run(sqlite3 *db, const char *sql, const char *types, ...){
    va_list ap; va_start(ap, types); sqlite3_stmt *q = prepare(db, sql, types, ap); va_end(ap);
    int ok = q && sqlite3_step(q) == SQLITE_DONE;
    if(q && !ok) fprintf(stderr, "player: %s: %s\n", sqlite3_errmsg(db), sql);
    sqlite3_finalize(q);
    return ok;
}

/* ---- playback ---- */
static long position_now(void){
    long at = position + (playing ? (long)(now_ms() - position_at) : 0);
    return track.duration > 0 && at > track.duration ? track.duration : at;
}
static void set_position(long ms){ position = ms; position_at = now_ms(); }
static void report_position(void){
    char frame[24]; snprintf(frame, sizeof frame, "a1030010%08lX", position_now());
    reported_at = now_ms();
    send_ui(frame);
}
static int sample_rate(const char *path){    /* the library does not store it; a FLAC file says it at a fixed place */
    unsigned char b[21] = { 0 };
    FILE *f = fopen(path, "rb");
    size_t n = f ? fread(b, 1, sizeof b, f) : 0;
    if(f) fclose(f);
    return n == sizeof b && !memcmp(b, "fLaC", 4) ? b[18] << 12 | b[19] << 4 | b[20] >> 4 : 0;
}
static void report_track(void){
    static char json[8192], frame[8192];
    const char *truth[] = { "false", "true" };
    int n = 0;
    sqlite3_stmt *q = loaded ? query(songs, "SELECT IFNULL(TITLE,NAME),PATH,IFNULL(ARTIST,''),IFNULL(ALBUM,''),IFNULL(GENRE,''),"
        "IFNULL(TRACK,0),IFNULL(IS_CUE,0),IFNULL(IS_ISO,0),IFNULL(IS_DSD,0) FROM LIST_SONG_0 WHERE ID=?", "i", track.row) : NULL;
    if(q && sqlite3_step(q) == SQLITE_ROW){  /* the stock layout: fixed order, and texts are not escaped */
        #define T(i) (const char *)sqlite3_column_text(q, i)
        #define B(i) truth[sqlite3_column_int(q, i) != 0]
        n = snprintf(json, sizeof json, "{\"song\":\"{\\\"id\\\":%d,\\\"pos_id\\\":%d,\\\"song_name\\\":\\\"%s\\\",\\\"song_duration_time\\\":%ld,"
            "\\\"song_file_path\\\":\\\"%s\\\",\\\"song_sample_rate\\\":%d,\\\"song_encoding_rate\\\":16,\\\"song_bit_rate\\\":0,"
            "\\\"song_artist_name\\\":\\\"%s\\\",\\\"song_album_name\\\":\\\"%s\\\",\\\"song_style_name\\\":\\\"%s\\\",\\\"song_track\\\":%d,"
            "\\\"song_channel\\\":2,\\\"is_sacd\\\":%s,\\\"is_cue\\\":%s,\\\"is_dsd\\\":%s,\\\"is_m3u\\\":false,\\\"m3u_file_path\\\":\\\"\\\"}\","
            "\"love\":%s,\"playerflag\":0,\"state\":%d,\"playing_num\":\"%s\",\"work_mode\":\"LOCAL\"}",
            track.song, track.row, T(0), track.duration, T(1), sample_rate(T(1)), T(2), T(3), T(4), sqlite3_column_int(q, 5),
            B(7), B(6), B(8), truth[track.loved], playing ? 0 : 1, track.num);
    } else
        n = snprintf(json, sizeof json, "{\"song\":\"\",\"love\":false,\"playerflag\":0,\"state\":2,\"playing_num\":\"\",\"work_mode\":\"LOCAL\"}");
    sqlite3_finalize(q);
    if(n + 8 >= (int)sizeof frame){ fprintf(stderr, "player: this song's texts are too long to report\n"); return; }
    snprintf(frame, sizeof frame, "a202%04X%s", (unsigned)n + 8, json);
    send_ui(frame);
}
static void save_place(void){
    saved_at = now_ms();
    if(loaded) run(songs, "INSERT OR REPLACE INTO MEMORY_PLAY (ID,MUSIC_ID,POSITION,IS_PLAYING) VALUES (1,?,?,?)", "iii",
                   track.song, (int)position_now(), playing);
}
static void set_playing(int on){
    set_position(position_now());
    playing = on;
    report_track(); report_position();
    save_place();
}
static void unload(void){
    loaded = playing = 0; set_position(0);
    report_track();
}
static void load(int index, long ms, int play){   /* index: in LIST_SONG_0's order */
    loaded = 0;
    if(index < 0 || index >= length){ unload(); return; }
    sqlite3_stmt *q = query(songs, "SELECT IFNULL(POS_ID,0),IFNULL(DURATION,0),EXISTS(SELECT 1 FROM MY_LOVE M WHERE M.PATH=L.PATH "
        "AND IFNULL(M.TRACK,0)=IFNULL(L.TRACK,0)) FROM LIST_SONG_0 L WHERE ID=?", "i", queue[index]);
    if(q && sqlite3_step(q) == SQLITE_ROW){
        loaded = 1; current = index;
        track.row = queue[index]; track.song = sqlite3_column_int(q, 0);
        track.duration = sqlite3_column_int(q, 1); track.loved = sqlite3_column_int(q, 2);
        snprintf(track.num, sizeof track.num, "%d/%d", index + 1, length);
    }
    sqlite3_finalize(q);
    if(!loaded){ unload(); return; }
    playing = play; set_position(ms);
    report_track(); report_position();
    save_place();
}

static int *read_ids(const char *sql, int *count){
    sqlite3_stmt *q = query(songs, sql, "");
    int *ids = NULL, n = 0, room = 0;
    while(q && sqlite3_step(q) == SQLITE_ROW){
        if(n == room){
            int *more = realloc(ids, (size_t)(room = room ? room * 2 : 256) * sizeof *ids);
            if(!more) break;
            ids = more;
        }
        ids[n++] = sqlite3_column_int(q, 0);
    }
    sqlite3_finalize(q);
    *count = n;
    return ids;
}
/* LIST_SONG_3: the queue shuffled, starting from the row that plays now */
static void shuffle(int first){
    free(shuffled); shuffled = NULL;
    if(!length || !(shuffled = malloc((size_t)length * sizeof *shuffled))) return;
    memcpy(shuffled, queue, (size_t)length * sizeof *shuffled);
    if(first >= 0 && first < length){ shuffled[0] = queue[first]; shuffled[first] = queue[0]; }
    for(int i = length - 1; i > 1; i--){
        int j = 1 + rand() % i, t = shuffled[i];
        shuffled[i] = shuffled[j]; shuffled[j] = t;
    }
    run(songs, "BEGIN IMMEDIATE", "");
    run(songs, "DELETE FROM LIST_SONG_3", "");
    sqlite3_stmt *q = query(songs, "INSERT INTO LIST_SONG_3 (ID,POS_ID) VALUES (?,?)", "");
    for(int i = 0; q && i < length; i++){
        sqlite3_bind_int(q, 1, i + 1); sqlite3_bind_int(q, 2, shuffled[i]);
        sqlite3_step(q); sqlite3_reset(q);
    }
    sqlite3_finalize(q);
    run(songs, "COMMIT", "");
}
static void read_queue(void){
    free(queue);
    queue = read_ids("SELECT ID FROM LIST_SONG_0 ORDER BY ID", &length);
}

#define COLUMNS "PATH,NAME,TITLE,ALBUM,ARTIST,GENRE,DISC,TRACK,IS_CUE,IS_ISO,IS_DSD,OFFSET,DURATION,ALBUM_ARTIST"
/* the stock player's orders, as ui/musicdb.c describes them (MDB_ALBUM_ORDER, MDB_ORDER_TAIL) */
#define BY_TRACK "CASE WHEN DISC=0 THEN 1 ELSE 0 END,DISC,CASE WHEN TRACK=0 THEN 1 ELSE 0 END,TRACK," \
                 "CASE WHEN TITLE IS NOT NULL THEN TITLE_CODE ELSE NAME_CODE END"
#define SHEET "(IS_CUE=1 OR IS_ISO=1)"
#define BY_TITLE "CASE WHEN IS_CUE=0 AND IS_ISO=0 THEN 1 WHEN " SHEET " THEN 2 END," \
                 "CASE WHEN (IS_CUE=0 AND IS_ISO=0) THEN CASE WHEN TITLE IS NOT NULL THEN TITLE_CODE ELSE NAME_CODE END END," \
                 "CASE WHEN " SHEET " THEN NAME_CODE END,CASE WHEN " SHEET " THEN ID END,CASE WHEN " SHEET " THEN TRACK END"
#define SONG_ID "(SELECT S.ID FROM SONG S WHERE S.PATH=X.PATH AND IFNULL(S.TRACK,0)=IFNULL(X.TRACK,0) LIMIT 1)"

/* 0100: build the queue for a list and play from `start`. Type 0 stays in the queue that is there. */
static void play_list(int type, int start, const char *name){
    static char a[1024], b[1024];
    const char *artist = settings[ARTIST_CLASS].value ? "COALESCE(ALBUM_ARTIST,ARTIST)" : "ARTIST";
    char what[1600], where[160] = "", sql[2400];
    const char *order = BY_TITLE;
    a[0] = b[0] = 0;
    snprintf(a, sizeof a, "%s", name);
    switch(type){
    case 0: load(start, 0, 1); return;
    case 1: break;
    case 2: snprintf(where, sizeof where, "WHERE %s=?1", artist); break;
    case 3: snprintf(where, sizeof where, "WHERE ALBUM=?1"); order = BY_TRACK; break;
    case 10: snprintf(where, sizeof where, "WHERE GENRE=?1"); break;
    case 5: case 6: break;
    case 7: case 8:
        if(sscanf(name, type == 7 ? "{\"artist\":\"%1023[^\"]\", \"album\":\"%1023[^\"]\"}"
                                  : "{\"style\":\"%1023[^\"]\", \"album\":\"%1023[^\"]\"}", a, b) != 2) return;
        snprintf(where, sizeof where, "WHERE %s=?1 AND ALBUM=?2", type == 7 ? artist : "GENRE"); order = BY_TRACK; break;
    default: fprintf(stderr, "player: list type %d is not in the emulator\n", type); return;
    }
    if(type == 5) snprintf(what, sizeof what, "SELECT " SONG_ID "," COLUMNS " FROM CUSTOM_PLAYLIST X WHERE PLAYLIST_ID=" PLAYLIST_SLOT);
    else if(type == 6) snprintf(what, sizeof what, "SELECT " SONG_ID "," COLUMNS " FROM MY_LOVE X ORDER BY " BY_TITLE);
    else snprintf(what, sizeof what, "SELECT ID," COLUMNS " FROM SONG %s ORDER BY %s", where, order);
    if(type == 6){                           /* favourites start at a MY_LOVE.ID, the others at a place in the list */
        int n, *ids = read_ids("SELECT ID FROM MY_LOVE ORDER BY " BY_TITLE, &n), at = -1;
        for(int i = 0; i < n; i++) if(ids[i] == start) at = i;
        free(ids);
        if((start = at) < 0) return;
    }
    snprintf(sql, sizeof sql, "INSERT INTO LIST_SONG_0 (POS_ID," COLUMNS ") %s", what);
    if(!run(songs, "BEGIN IMMEDIATE", "")) return;
    int ok = run(songs, "DELETE FROM LIST_SONG_0", "") &&
             (type == 7 || type == 8 ? run(songs, sql, "ss", a, b) : where[0] ? run(songs, sql, "s", a) : run(songs, sql, ""));
    if(!run(songs, ok ? "COMMIT" : "ROLLBACK", "") || !ok) return;
    read_queue();
    shuffle(start);
    load(start, 0, 1);
}
/* step: 1 next, -1 previous. ended: the song played to its end, so the play mode decides. */
static void step(int by, int ended){
    int mode = settings[MODE].value;
    if(!length) return;
    if(ended && mode == REPEAT_ONE){ load(current, 0, 1); return; }
    if(ended && mode == ONE_SONG){ unload(); return; }
    if(mode == SHUFFLE && shuffled){
        int at = 0;
        while(at < length - 1 && shuffled[at] != queue[current]) at++;
        int id = shuffled[(at + by + length) % length], index = 0;
        while(index < length - 1 && queue[index] != id) index++;
        load(index, 0, 1);
        return;
    }
    if(ended && mode == IN_ORDER && current == length - 1){ current = 0; unload(); return; }
    load((current + by + length) % length, 0, 1);
}
static void toggle(void){
    if(loaded) set_playing(!playing);
    else if(length) load(current, 0, 1);
    else play_list(1, 0, "");
}
static void set_loved(int on){
    if(!loaded || on == track.loved) return;
    if(on) run(songs, "INSERT INTO MY_LOVE (PATH,NAME,TITLE,ALBUM,ARTIST,GENRE,DISC,TRACK,IS_CUE,IS_ISO,IS_DSD,OFFSET,DURATION,NAME_CODE,"
        "TITLE_CODE,ALBUM_CODE,ARTIST_CODE,GENRE_CODE,ALBUM_ARTIST,ALBUM_ARTIST_CODE,ADD_TIME) SELECT PATH,NAME,TITLE,ALBUM,ARTIST,GENRE,"
        "DISC,TRACK,IS_CUE,IS_ISO,IS_DSD,OFFSET,DURATION,NAME_CODE,TITLE_CODE,ALBUM_CODE,ARTIST_CODE,GENRE_CODE,ALBUM_ARTIST,"
        "ALBUM_ARTIST_CODE,strftime('%s','now') FROM SONG WHERE ID=?", "i", track.song);
    else run(songs, "DELETE FROM MY_LOVE WHERE EXISTS (SELECT 1 FROM LIST_SONG_0 L WHERE L.ID=? AND L.PATH=MY_LOVE.PATH "
        "AND IFNULL(L.TRACK,0)=IFNULL(MY_LOVE.TRACK,0))", "i", track.row);
    track.loved = on;
    report_track();
}

/* ---- side buttons, screen and power ---- */
static void set_volume(int v){
    int most = settings[MAX_VOLUME].value;
    volume = v < 0 ? 0 : v > most ? most : v;
    write_number(SAVED_VOLUME, volume);
    tell_ui("a714", volume);
}
static void toggle_screen(void){
    awake = !awake;
    tell_ui("aa23", awake);
    usleep(awake ? 50000 : 240000);          /* the real one is this far behind its own frame */
    write_number(BRIGHTNESS, awake ? 9 : 0);
}
static void power_off(void){
    tell_ui("aa03", 0);
    save_place();
    sleep(3);                                /* the UI closes the card in this time */
    write_number(EMU "/off", 1);             /* entry.sh starts the Disc again when this file goes */
    if(system("pkill -9 -f ^mq_ui")) fprintf(stderr, "player: the UI was not running\n");
    mq_unlink("/ui"); mq_unlink("/player");
    exit(0);
}
static void key(int code, int value){
    static long long pressed; static int last;
    if(!value) return;
    if(code == X_OFF) power_off();
    if(code == X_SCREEN) toggle_screen();
    if(code == X_PLAY) toggle();
    int up = code == X_UP || code == X_UP_HELD, press = KEY_LONG;
    if(!up && code != X_DOWN && code != X_DOWN_HELD) return;
    if(code == X_UP || code == X_DOWN){
        press = code == last && now_ms() - pressed < 300 ? KEY_DOUBLE : KEY_SINGLE;
        pressed = now_ms(); last = code;
    }
    if(settings[press].value == 1) set_volume(volume + (up ? VOLUME_STEP : -VOLUME_STEP));
    else if(press != KEY_LONG || now_ms() - pressed < 1000){   /* a held key changes track once, not at every repeat */
        if(press == KEY_LONG) pressed = 0;
        step(up ? 1 : -1, 0);
    }
}

static void command(char *msg, int n){
    if(n < 8) return;
    char length_field[5] = ""; memcpy(length_field, msg + 4, 4);
    if((int)strtol(length_field, NULL, 16) != n) return;
    if(!memcmp(msg, "0202", 4)){ report_track(); if(loaded) report_position(); return; }
    if(!memcmp(msg, "0103", 4) && n == 16){
        long to = strtol(msg + 8, NULL, 16);
        if(loaded){ set_position(track.duration > 0 && to > track.duration ? track.duration : to); report_position(); save_place(); }
        return;
    }
    if(!memcmp(msg, "0100", 4) && n >= 16){
        char first[5] = "", type[5] = ""; memcpy(first, msg + 8, 4); memcpy(type, msg + 12, 4);
        play_list((int)strtol(type, NULL, 16), (int)strtol(first, NULL, 16), msg + 16);
        return;
    }
    if(n != 12) return;
    int value = (int)strtol(msg + 8, NULL, 16);
    if(!memcmp(msg, "0201", 4)){ if(value == 0) toggle(); else if(value <= 2) step(value == 1 ? 1 : -1, 0); }
    if(!memcmp(msg, "0104", 4)) set_loved(value == 1);
    if(!memcmp(msg, "0715", 4)) set_volume(value);
    if(!memcmp(msg, "0806", 4)) off_at = value ? now_ms() + value * 1000LL : 0;   /* the sleep timer; 0 cancels it */
    if(!memcmp(msg, "0666", 4) && playing) set_playing(0);   /* a new output closes the stream */
    if(!memcmp(msg, "0657", 4) && value != source){
        source = value;
        if(source != 8 && playing) set_playing(0);
        tell_ui("a607", source);
    }
    for(int i = 0; i < COUNT(settings); i++) if(!memcmp(msg, settings[i].tag, 4)){
        char sql[96]; snprintf(sql, sizeof sql, "UPDATE SYSCONFIG SET %s=?", settings[i].column);
        settings[i].value = value;
        run(config, sql, "i", value);
        if(i == MODE && value == SHUFFLE) shuffle(current);
        if(i == MAX_VOLUME && volume > value) set_volume(value);
    }
}

static int open_databases(void){
    if(sqlite3_open(DB "song.db", &songs) || sqlite3_open(DB "sysconfig.db", &config)) return -1;
    sqlite3_busy_timeout(songs, 5000); sqlite3_busy_timeout(config, 5000);
    run(songs, "CREATE TABLE IF NOT EXISTS LIST_SONG_0 (ID INTEGER PRIMARY KEY,POS_ID," COLUMNS ")", "");
    run(songs, "CREATE TABLE IF NOT EXISTS LIST_SONG_3 (ID INTEGER PRIMARY KEY,POS_ID INT)", "");
    for(int i = 0; i < COUNT(settings); i++){
        char sql[96]; snprintf(sql, sizeof sql, "SELECT %s FROM SYSCONFIG", settings[i].column);
        sqlite3_stmt *q = query(config, sql, "");
        if(q && sqlite3_step(q) == SQLITE_ROW) settings[i].value = sqlite3_column_int(q, 0);
        sqlite3_finalize(q);
    }
    return 0;
}
static void resume(void){                    /* Settings > Playback > Resume Playback: back where it was, paused */
    if(!settings[RESUME].value) return;
    read_queue();
    int row = 0, at = 0;
    sqlite3_stmt *q = query(songs, "SELECT L.ID,M.POSITION FROM MEMORY_PLAY M JOIN LIST_SONG_0 L ON L.POS_ID=M.MUSIC_ID LIMIT 1", "");
    if(q && sqlite3_step(q) == SQLITE_ROW){ row = sqlite3_column_int(q, 0); at = sqlite3_column_int(q, 1); }
    sqlite3_finalize(q);
    for(int i = 0; row && i < length; i++) if(queue[i] == row){
        shuffle(i);
        load(i, settings[RESUME].value == 1 ? at : 0, 0);
    }
}

int main(void){
    struct mq_attr a = { .mq_maxmsg = 10, .mq_msgsize = 8192 };
    char *msg = malloc((size_t)a.mq_msgsize + 1);
    mqd_t q = mq_open("/player", O_RDONLY | O_CREAT | O_NONBLOCK, 0666, &a);
    int keys = open(EMU "/keys", O_RDWR | O_NONBLOCK);
    if(q == (mqd_t)-1 || keys < 0 || !msg || open_databases()){ perror("player: start"); return 1; }
    int log = getenv("EMU_LOG_PLAYER") != NULL;
    srand((unsigned)time(NULL));
    volume = read_number(SAVED_VOLUME, volume);
    resume();
    for(;;){
        struct pollfd wait[] = { { .fd = q, .events = POLLIN }, { .fd = keys, .events = POLLIN } };   /* a queue is a file on Linux */
        poll(wait, 2, playing || off_at ? 50 : -1);
        if(off_at && now_ms() >= off_at) power_off();
        if(playing && track.duration > 0 && position_now() >= track.duration) step(1, 1);
        if(playing && now_ms() - reported_at >= REPORT_MS) report_position();
        if(playing && now_ms() - saved_at >= SAVE_MS) save_place();
        struct input_event e;
        while(read(keys, &e, sizeof e) == sizeof e) if(e.type == EV_KEY) key(e.code, e.value);
        for(ssize_t n; (n = mq_receive(q, msg, (size_t)a.mq_msgsize, NULL)) >= 0;){
            msg[n] = 0;
            if(log) fprintf(stderr, "player <- %s\n", msg);
            command(msg, (int)n);
        }
    }
}
