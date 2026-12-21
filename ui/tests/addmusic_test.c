/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
/* addmusic.c and musicman.c over a real socket on 127.0.0.1, with a temporary folder as the card and a real database. */
#include "../addmusic.h"
#include "../musicman.h"
#include "../sqlite3.h"
#include "../sdio.h"
#include <arpa/inet.h>
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <stdarg.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <unistd.h>

static atomic_int allowed = 1, leases, writers;
int  sd_io_begin(void){ if(!allowed) return 0; leases++; return 1; }
void sd_io_end(void){ leases--; }
int  sd_io_allowed(void){ return allowed; }
int  sd_write_begin(void){ writers++; return 1; }
void sd_write_end(void){ writers--; }
static atomic_int scanning;
int  scanner_active(void){ return scanning; }
int  artcache_get_cover_background(const char *track, const char *out){            /* a cover for flac files */
    if(!strstr(track, ".flac")) return -1;
    FILE *f = fopen(out, "w"); fputs("BMcover", f); fclose(f); return 0;
}
/* what musicdb.c needs elsewhere */
int fw_os_ver(void){ return 257; }
int scanner_no_sd(void){ return 0; } int scanner_skipped(void){ return 0; } uint64_t sd_io_generation(void){ return 1; }
unsigned artcache_gen(void){ return 0; } int artcache_key(const char *t, char *o, int c){ (void)t; (void)o; (void)c; return -1; }
int artstore_idle(void){ return 1; } int artstore_maintain_checked(void){ return 0; } int artstore_snapshot_add(void){ return 0; }
int artstore_snapshot_begin(void){ return 0; } int artstore_snapshot_finish(void){ return 0; } unsigned ipc_library_epoch(void){ return 0; }
void jsmn_init(void *p){ (void)p; } int jsmn_parse(void){ return -1; }

static char card[] = "/tmp/addmusicXXXXXX", token[64];
static am_status_t st;
static void nap(int ms){ usleep((useconds_t)ms * 1000); }
static int dial(void){
    addmusic_status(&st);
    struct sockaddr_in a = { .sin_family = AF_INET, .sin_port = htons((uint16_t)st.port) };
    inet_pton(AF_INET, "127.0.0.1", &a.sin_addr);
    int s = socket(AF_INET, SOCK_STREAM, 0); struct timeval tv = { 5, 0 };
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    if(connect(s, (struct sockaddr *)&a, sizeof a)){ close(s); return -1; }
    return s;
}
/* sends head and body, returns the status; the answer's body is in reply */
static char reply[200000];
static int finish(int s){
    size_t n = 0; ssize_t r;
    while(n < sizeof reply - 1 && (r = recv(s, reply + n, sizeof reply - 1 - n, 0)) > 0) n += (size_t)r;
    reply[n] = 0; close(s);
    int status = 0; sscanf(reply, "HTTP/1.1 %d", &status);
    char *b = strstr(reply, "\r\n\r\n");
    if(b) memmove(reply, b + 4, strlen(b + 4) + 1);
    return status;
}
static int ask(const char *body, size_t n, const char *f, ...){
    char head[8000]; va_list ap; va_start(ap, f); int h = vsnprintf(head, sizeof head, f, ap); va_end(ap);
    int s = dial(); assert(s >= 0);
    assert(send(s, head, (size_t)h, 0) == h);
    for(size_t o = 0; o < n; ){ ssize_t w = send(s, body + o, n - o, 0); if(w <= 0) break; o += (size_t)w; }
    return finish(s);
}
static int put(const char *path, const char *body, size_t n){
    return ask(body, n, "PUT /file?p=%s&i=1&n=1&b=0&t=%zu HTTP/1.1\r\nX-Token: %s\r\nContent-Length: %zu\r\n\r\n", path, n, token, n);
}
static int exists(const char *rel, size_t size){
    char p[600]; struct stat s; snprintf(p, sizeof p, "%s/%s", card, rel);
    return !lstat(p, &s) && (size_t)s.st_size == size;
}
static void begin(void){ while(addmusic_running()) nap(5); assert(!addmusic_start("127.0.0.1", card)); }
static void login(void){
    addmusic_status(&st);
    assert(ask(NULL, 0, "POST /login HTTP/1.1\r\nX-Code: %s\r\n\r\n", st.code) == 200);
    assert(strlen(reply) == 32); memcpy(token, reply, 33);
}

static void paths(void){
    char out[700], deep[64] = "", longname[400];
    struct { const char *in, *want; } t[] = {
        { "a.mp3", "a.mp3" }, { "Album/01 a.flac", "Album/01 a.flac" }, { "AC\\DC: Live?/a*b.mp3", "AC_DC_ Live_/a_b.mp3" },
        { "Þoka/林小雨.flac", "Þoka/林小雨.flac" }, { " x /  y.mp3", "x/y.mp3" }, { "Vol. 1./a.mp3", "Vol. 1/a.mp3" },
        { "../a.mp3", NULL }, { "a/../b.mp3", NULL }, { "a/./b.mp3", NULL }, { "/a.mp3", NULL }, { "a//b.mp3", NULL }, { "a/", NULL },
        { "", NULL }, { ".hidden.mp3", NULL }, { ".diskos/a.mp3", NULL }, { "a/ ../b.mp3", NULL }, { "a/.. /b.mp3", NULL }, { "a/...", NULL },
        { "a\nb.mp3", NULL }, { "a\x7f.mp3", NULL }, { "a\xff.mp3", NULL }, { "\xc0\xae\xc0\xae/a.mp3", NULL }, { "a\xe2\x82", NULL }, { "\xed\xa0\x80.mp3", NULL },
    };
    for(unsigned i = 0; i < sizeof t / sizeof *t; i++){
        int r = addmusic_clean_path(t[i].in, out, sizeof out);
        if((r == 0) != (t[i].want != NULL) || (!r && strcmp(out, t[i].want))){ fprintf(stderr, "path %u \"%s\": %d \"%s\"\n", i, t[i].in, r, out); abort(); }
    }
    for(int i = 0; i < 8; i++) strcat(deep, "d/");
    strcat(deep, "a.mp3"); assert(addmusic_clean_path(deep, out, sizeof out) == -1);
    memset(longname, 'a', 256); longname[256] = 0; assert(addmusic_clean_path(longname, out, sizeof out) == -1);
    longname[255] = 0; assert(addmusic_clean_path(longname, out, sizeof out) == 0);
    assert(addmusic_clean_path("abcdef", out, 6) == -1);
    assert(addmusic_type("a.FLAC") == 2 && addmusic_type("cover.jpg") == 1 && !addmusic_type("a.exe") && !addmusic_type("mp3") && !addmusic_type("a.mp3.sh"));
}
static void uploads(void){
    size_t big = 5u << 20; char *b = malloc(big);
    for(size_t i = 0; i < big; i++) b[i] = (char)(i * 31 >> 3);
    begin();
    assert(ask(NULL, 0, "GET / HTTP/1.1\r\n\r\n") == 200 && strstr(reply, "<title>") && strstr(reply, "</script>"));
    /* nothing without the token */
    assert(ask("x", 1, "PUT /file?p=a.mp3 HTTP/1.1\r\nContent-Length: 1\r\n\r\n") == 403);
    assert(ask("x", 1, "PUT /file?p=a.mp3 HTTP/1.1\r\nX-Token: \r\nContent-Length: 1\r\n\r\n") == 403);
    assert(ask(NULL, 0, "GET /check?p=a.mp3&s=1 HTTP/1.1\r\nX-Token: 0123\r\n\r\n") == 403);
    assert(ask(NULL, 0, "POST /done HTTP/1.1\r\n\r\n") == 403 && ask(NULL, 0, "GET /etc/passwd HTTP/1.1\r\n\r\n") == 404);
    login();
    assert(put("Album%2F01%20%C3%9Eoka.flac", b, big) == 200 && exists("Music/Album/01 Þoka.flac", big));
    { char p[300]; snprintf(p, sizeof p, "%s/Music/Album/01 Þoka.flac", card); FILE *f = fopen(p, "r"); char *c = malloc(big);
      assert(f && fread(c, 1, big, f) == big && !memcmp(b, c, big)); fclose(f); free(c); }
    assert(put("a.mp3", b, 10) == 200 && exists("Music/a.mp3", 10));
    char whole[300]; int w = snprintf(whole, sizeof whole, "PUT /file?p=z.mp3 HTTP/1.1\r\nX-Token: %s\r\nContent-Length: 4\r\n\r\n", token);
    memset(whole + w, 0, 4); int z = dial(); assert(send(z, whole, (size_t)w + 4, 0) == w + 4);          /* zero bytes in the header's packet */
    assert(finish(z) == 200 && exists("Music/z.mp3", 4));
    /* never replaced, never outside Music */
    assert(put("a.mp3", b, 20) == 409 && !strcmp(reply, "exists") && exists("Music/a.mp3", 10));
    assert(put("..%2Fb.mp3", b, 1) == 409 && !strcmp(reply, "name") && put("%2Ftmp%2Fb.mp3", b, 1) == 409 && put("a%00.mp3", b, 1) == 409);
    assert(put("run.sh", b, 1) == 409 && !strcmp(reply, "type") && put("e.mp3", b, 0) == 409 && !strcmp(reply, "empty"));
    char p[300], to[300]; snprintf(p, sizeof p, "%s/Music/link", card); snprintf(to, sizeof to, "%s", card);
    assert(!symlink(to, p) && put("link%2Fc.mp3", b, 1) == 409 && !exists("c.mp3", 1));
    assert(ask(NULL, 0, "GET /check?p=big.wav&s=900000000000000000 HTTP/1.1\r\nX-Token: %s\r\n\r\n", token) == 409 && !strcmp(reply, "full"));
    assert(ask(NULL, 0, "GET /check?p=ok.wav&s=5 HTTP/1.1\r\nX-Token: %s\r\n\r\n", token) == 200);
    assert(ask(NULL, 0, "PUT /file?p=l.mp3 HTTP/1.1\r\nX-Token: %s\r\nContent-Length: 2\r\n\r\nabcd", token) == 400);
    assert(ask(b, 4, "PUT /file?p=l.mp3 HTTP/1.1\r\nX-Token: %s\r\nContent-Length: -2\r\n\r\n", token) == 400);
    addmusic_status(&st); assert(st.added == 3 && st.changes == 3 && !st.receiving && st.busy);
    assert(ask(NULL, 0, "POST /done HTTP/1.1\r\nX-Token: %s\r\n\r\n", token) == 200); addmusic_status(&st); assert(!st.busy);
    assert(put("cover.jpg", b, 9) == 200); addmusic_status(&st); assert(st.added == 3 && st.changes == 4);

    /* an upload that stops half way leaves nothing; meanwhile others can ask, but not send */
    int s = dial(); char h[300]; int n = snprintf(h, sizeof h, "PUT /file?p=half.mp3&i=3&n=9&b=0&t=100 HTTP/1.1\r\nX-Token: %s\r\nContent-Length: 100\r\n\r\n0123456789", token);
    assert(send(s, h, (size_t)n, 0) == n); nap(100);
    addmusic_status(&st); assert(st.receiving && st.index == 3 && st.count == 9 && st.percent == 10 && !strcmp(st.name, "half.mp3") && leases == 1 && writers == 1);
    assert(put("second.mp3", b, 5) == 409 && !strcmp(reply, "busy") && ask(NULL, 0, "GET / HTTP/1.1\r\n\r\n") == 200);
    close(s); nap(100);
    addmusic_status(&st); assert(!st.receiving && !exists("Music/half.mp3", 10) && !exists(".diskos/addmusic.part", 10) && !leases && !writers);
    /* the card is wanted elsewhere: let go at once */
    s = dial(); assert(send(s, h, (size_t)n, 0) == n); nap(100); assert(leases == 1);
    allowed = 0; nap(400); assert(!leases && !writers && finish(s) == 409 && !strcmp(reply, "card") && !exists(".diskos/addmusic.part", 10));
    assert(put("c.mp3", b, 5) == 409 && !strcmp(reply, "card")); allowed = 1;
    assert(put("c.mp3", b, 5) == 200);
    /* stopping in the middle of one */
    s = dial(); assert(send(s, h, (size_t)n, 0) == n); nap(100);
    addmusic_stop(); while(addmusic_running()) nap(5);
    close(s); assert(!leases && !writers && !exists(".diskos/addmusic.part", 10) && dial() < 0);
    addmusic_status(&st); assert(st.state == AM_OFF && !st.busy && !st.code[0]);
    free(b);
}
/* ---- the manager ---- */
static sqlite3 *db;
static void sql(const char *f, ...){
    char q[3000], *e = NULL; va_list ap; va_start(ap, f); vsnprintf(q, sizeof q, f, ap); va_end(ap);
    if(sqlite3_exec(db, q, 0, 0, &e) != SQLITE_OK){ fprintf(stderr, "%s\n%s\n", q, e); abort(); }
}
static const char *one(const char *f, ...){                                                      /* the rows of a one-column query, joined */
    static char out[4000]; char q[2000]; sqlite3_stmt *s; va_list ap; va_start(ap, f); vsnprintf(q, sizeof q, f, ap); va_end(ap);
    if(sqlite3_prepare_v2(db, q, -1, &s, NULL) != SQLITE_OK){ fprintf(stderr, "%s\n%s\n", q, sqlite3_errmsg(db)); abort(); }
    out[0] = 0;
    while(sqlite3_step(s) == SQLITE_ROW){ if(out[0]) strcat(out, "|"); const char *t = (const char *)sqlite3_column_text(s, 0); strcat(out, t ? t : "-"); }
    sqlite3_finalize(s); return out;
}
#define SAME(got, want) do { const char *g_ = (got); if(strcmp(g_, want)){ fprintf(stderr, "line %d: \"%s\" is not \"%s\"\n", __LINE__, g_, want); abort(); } } while(0)
static int get(const char *f, ...){
    char q[3000]; va_list ap; va_start(ap, f); vsnprintf(q, sizeof q, f, ap); va_end(ap);
    return ask(NULL, 0, "GET /api/%s HTTP/1.1\r\nX-Token: %s\r\n\r\n", q, token);
}
static int post(const char *f, ...){
    char q[3000]; va_list ap; va_start(ap, f); vsnprintf(q, sizeof q, f, ap); va_end(ap);
    return ask(NULL, 0, "POST /api/%s HTTP/1.1\r\nX-Token: %s\r\n\r\n", q, token);
}
#define OK(...) do { if(post(__VA_ARGS__) != 200){ fprintf(stderr, "line %d: %s\n", __LINE__, reply); abort(); } } while(0)
#define NO(why, ...) do { int r_ = post(__VA_ARGS__); if(r_ != 409 || strcmp(reply, why)){ fprintf(stderr, "line %d: %d %s\n", __LINE__, r_, reply); abort(); } } while(0)
#define COLS "PATH TEXT,NAME TEXT,TITLE TEXT,ALBUM TEXT,ARTIST TEXT,GENRE TEXT,DISC INT,TRACK INT,IS_CUE INT,IS_ISO INT,IS_DSD INT,OFFSET BIGINT," \
    "DURATION BIGINT,NAME_CODE INT,TITLE_CODE INT,ALBUM_CODE INT,ARTIST_CODE INT,GENRE_CODE INT,ADD_TIME INT8,SAMPLE_RATE INT,BIT_PER_SAMPLE INT," \
    "CHANNELS INT,BIT_RATE INT,SONG_MIMETYPE TEXT,SONG_PRODUCTION_YEAR TEXT,IS_SELECT INT,ALBUM_ARTIST TEXT,ALBUM_ARTIST_CODE INT"
static void file(const char *rel, const char *body){
    char p[600]; snprintf(p, sizeof p, "%s/%s", card, rel);
    for(char *s = p + strlen(card) + 1; (s = strchr(s, '/')); *s++ = '/'){ *s = 0; mkdir(p, 0755); }
    FILE *f = fopen(p, "w"); assert(f); fputs(body, f); fclose(f);
}
static void track(int id, const char *rel, int no, int cue){
    char q[400]; snprintf(q, sizeof q, "%s", rel); if(!cue || no == 1) file(rel, "music");
    sql("INSERT INTO SONG (ID,PATH,NAME,TITLE,ALBUM,ARTIST,DISC,TRACK,IS_CUE,IS_ISO,DURATION) VALUES (%d,'%s/%s','n','T%d','A \"q\"','X',1,%d,%d,0,1000);", id, card, rel, id, no, cue);
}
static const char *paths_of(const char *table){ static char b[4000]; snprintf(b, sizeof b, "%s", one("SELECT substr(PATH,%d) FROM %s ORDER BY ID;", (int)strlen(card) + 2, table)); return b; }
static void library(void){
    remove(DB_PATH); assert(sqlite3_open(DB_PATH, &db) == SQLITE_OK); sqlite3_busy_timeout(db, 1000);
    sql("CREATE TABLE SONG (ID INTEGER PRIMARY KEY AUTOINCREMENT," COLS ",IS_M3U INT DEFAULT 0,M3U_PATH TEXT DEFAULT '');"
        "CREATE TABLE MY_LOVE (ID INTEGER PRIMARY KEY AUTOINCREMENT," COLS ");"
        "CREATE TABLE CUSTOM_PLAYLIST (ID INTEGER PRIMARY KEY AUTOINCREMENT,PLAYLIST_ID INT," COLS ",UNIQUE(PLAYLIST_ID,PATH,TRACK));"
        "CREATE TABLE CUSTOM_PLAYLIST_INDEX (LIST_ID INTEGER PRIMARY KEY,LIST_NAME TEXT);"
        "CREATE TABLE LIST_SONG_0 (ID INTEGER PRIMARY KEY," COLS ");"
        "CREATE TABLE PLAY_STATS (PATH TEXT PRIMARY KEY,PLAYS INT,LAST_PLAYED INT);"
        "CREATE TABLE BOOKS (ID INTEGER PRIMARY KEY AUTOINCREMENT,PATH TEXT UNIQUE,NAME TEXT);"
        "CREATE TABLE BOOK_PROGRESS (BOOK_KEY TEXT PRIMARY KEY,MEMBER_PATH TEXT,POSITION_MS INT);");
    track(1, "Music/A/1.mp3", 1, 0); track(2, "Music/A/2.flac", 2, 0); track(3, "Music/AB/3.mp3", 3, 0); track(4, "Music/A/4.mp3", 4, 0);
    track(5, "Music/C/c.flac", 1, 1); track(6, "Music/C/c.flac", 2, 1);
    sql("INSERT INTO MY_LOVE (PATH,TRACK) VALUES ('%s/Music/A/1.mp3',1);INSERT INTO PLAY_STATS VALUES ('%s/Music/A/1.mp3',7,0),('%s/Music/Z/1.mp3',1,0);", card, card, card);
    sql("INSERT INTO LIST_SONG_0 (PATH) SELECT PATH FROM SONG;INSERT INTO BOOKS (PATH) VALUES ('%s/Books/b.m4b');INSERT INTO BOOK_PROGRESS VALUES ('%s/Books/b.m4b','%s/Books/b.m4b',5);", card, card, card);
    file("Books/b.m4b", "book"); file("Music/A/1.lrc", "la"); file("Music/A/cover.jpg", "jpg");
}
static void pictures(void){
    char p[300]; snprintf(p, sizeof p, "%s/pic", card); long long at; unsigned long long n; const char *t;
    static const char JPG[] = "\xFF\xD8\xFF----------------", FLAC[] = "fLaC\0\0\0\2xx\x86\0\0\x3e\0\0\0\3\0\0\0\x0aimage/jpeg\0\0\0\1d................\0\0\0\x13",
        ID3[] = "ID3\3\0\0\0\0\0\x7fTIT2\0\0\0\2\0\0xxAPIC\0\0\0\x26\0\0\1image/jpeg\0\3a\0b\0\0\0";
    struct { const char *h; size_t n; } f[] = { { FLAC, sizeof FLAC - 1 }, { ID3, sizeof ID3 - 1 }, { "", 0 } };
    unsigned seed = 3;
    for(int k = 0; k < 3; k++) for(int round = 0; round < 3000; round++){
        unsigned char b[400]; size_t len = f[k].n + sizeof JPG - 1; memcpy(b, f[k].h, f[k].n); memcpy(b + f[k].n, JPG, sizeof JPG - 1);
        if(k == 1){ memset(b + len, 0, 100); len += 100; }
        if(round) for(int i = rand_r(&seed) % 4; i >= 0; i--) b[(size_t)rand_r(&seed) % len] = (unsigned char)rand_r(&seed);
        if(round % 3 == 2) len = (size_t)rand_r(&seed) % len;                                       /* damaged and cut short */
        int fd = open(p, O_RDWR | O_CREAT | O_TRUNC, 0644); assert(write(fd, b, len) == (ssize_t)len);
        t = musicman_picture(fd, &at, &n);
        if(!round) assert(t && !strcmp(t, "image/jpeg") && at == (long long)f[k].n && n == sizeof JPG - 1);
        if(t) assert(at >= 0 && n && at + (long long)n <= (long long)len);
        close(fd);
    }
    unlink(p);
}
static void manager(void){
    char id[40], q[200];
    library(); begin();
    assert(get("songs") == 403 && ask(NULL, 0, "GET /get/x HTTP/1.1\r\n\r\n") == 404 && ask(NULL, 0, "GET /get/ HTTP/1.1\r\n\r\n") == 404);
    login();
    /* reading needs only the code */
    assert(get("songs?after=0") == 200 && strstr(reply, "[2,\"Music/A/2.flac\",\"T2\",\"X\",\"A \\u0022q\\u0022\",\"\",1,2,1000,\"\",0]") && strstr(reply, "\"next\":0}"));
    assert(get("dir?p=Music%%2FA&o=0") == 200); SAME(reply, "{\"total\":5,\"files\":[[1,\"1.lrc\",2],[2,\"1.mp3\",5],[2,\"2.flac\",5],[2,\"4.mp3\",5],[1,\"cover.jpg\",3]],\"next\":0}");
    assert(get("dir?p=") == 200 && strstr(reply, "[0,\"Music\",0]") && !strstr(reply, "diskos"));
    assert(get("dir?p=..") == 409 && get("dir?p=.diskos") == 409 && get("dir?p=%%2Fetc") == 409 && get("dir?p=Music%%2Flink") == 409 && get("dir?p=nope") == 409);
    assert(get("cover?p=Music%%2FA%%2F2.flac") == 200 && !strcmp(reply, "BMcover") && get("cover?p=Music%%2FA%%2F1.mp3") == 404 && !leases);
    assert(get("state") == 200 && strstr(reply, "\"allowed\":0,\"asking\":0") && get("trash") == 200 && !strcmp(reply, "[]") && get("playlists") == 200 && !strcmp(reply, "[]"));
    /* a download: a ticket works once, and only for what it names */
    assert(post("ticket?p=..%%2Fx") == 409 && post("ticket?p=Music%%2FA%%2F1.mp3") == 200); snprintf(q, sizeof q, "%s", reply);
    assert(ask(NULL, 0, "GET /get/%s HTTP/1.1\r\n\r\n", q) == 200 && !strcmp(reply, "music") && ask(NULL, 0, "GET /get/%s HTTP/1.1\r\n\r\n", q) == 404);
    assert(post("ticket?p=Music%%2Flink") == 200 && ask(NULL, 0, "GET /get/%.32s HTTP/1.1\r\n\r\n", strcpy(q, reply)) == 404 && !leases);
    /* a change asks on the Disc first, and GET never changes anything */
    NO("ask", "trash/add?p=Music%%2FA%%2F1.mp3"); addmusic_status(&st); assert(st.asking && !st.allowed && exists("Music/A/1.mp3", 5));
    addmusic_allow(0); NO("ask", "mkdir?p=New"); addmusic_allow(1);
    assert(post("allow") == 200 && !strcmp(reply, "yes") && get("trash/add?p=Music%%2FA%%2F1.mp3") == 404 && get("mkdir?p=New") == 404 && post("songs") == 404);
    scanning = 1; NO("scan", "move?p=Music%%2FA&to=Music%%2FB"); scanning = 0;
    /* a folder moves with everything that names its songs */
    OK("move?p=Music%%2FA&to=Music%%2F%%C3%%9E");
    assert(exists("Music/Þ/1.mp3", 5) && !exists("Music/A/1.mp3", 5));
    SAME(paths_of("SONG"), "Music/Þ/1.mp3|Music/Þ/2.flac|Music/AB/3.mp3|Music/Þ/4.mp3|Music/C/c.flac|Music/C/c.flac");
    SAME(paths_of("LIST_SONG_0"), "Music/Þ/1.mp3|Music/Þ/2.flac|Music/AB/3.mp3|Music/Þ/4.mp3|Music/C/c.flac|Music/C/c.flac");
    SAME(paths_of("MY_LOVE"), "Music/Þ/1.mp3"); SAME(one("SELECT PLAYS FROM PLAY_STATS WHERE PATH='%s/Music/Þ/1.mp3';", card), "7");
    addmusic_status(&st); assert(st.edits == 1 && st.editing);
    OK("move?p=Music%%2F%%C3%%9E&to=Music%%2FA");
    /* a song takes its lyrics along; old play counts of the new name give way */
    OK("mkdir?p=Music%%2FZ"); NO("exists", "mkdir?p=Music%%2FZ"); OK("move?p=Music%%2FA%%2F1.mp3&to=Music%%2FZ%%2F1.mp3");
    assert(exists("Music/Z/1.lrc", 2) && !exists("Music/A/1.lrc", 2)); SAME(one("SELECT PLAYS FROM PLAY_STATS;"), "7");
    OK("move?p=Books&to=Audio"); SAME(one("SELECT COUNT(*) FROM BOOK_PROGRESS WHERE BOOK_KEY=MEMBER_PATH AND MEMBER_PATH LIKE '%%/Audio/b.m4b';"), "1"); SAME(paths_of("BOOKS"), "Audio/b.m4b");
    NO("exists", "move?p=Music%%2FA%%2F2.flac&to=Music%%2FC%%2Fc.flac"); NO("type", "move?p=Music%%2FA%%2F2.flac&to=Music%%2FA%%2F2.mp3");
    NO("name", "move?p=Music&to=Music%%2FA%%2FMusic"); NO("name", "move?p=Music%%2FA&to=.diskos%%2FA"); NO("name", "move?p=Music%%2FA&to=Music%%2F..%%2FB"); NO("name", "move?p=.diskos&to=x");
    NO("name", "move?p=Music%%2FA&to=Music%%2Fa%%3Ab"); NO("gone", "move?p=Music%%2Fno&to=Music%%2Fyes"); NO("gone", "move?p=Music%%2FA&to=No%%2FA"); NO("cue", "move?p=Music%%2FC%%2Fc.flac&to=Music%%2FC%%2Fd.flac");
    OK("move?p=Music%%2FC&to=Music%%2FD"); SAME(one("SELECT COUNT(*) FROM SONG WHERE PATH LIKE '%%/Music/D/c.flac';"), "2");
    /* another program holds the database: nothing moves */
    sql("BEGIN IMMEDIATE;"); NO("busy", "move?p=Music%%2FAB&to=Music%%2FBB"); sql("ROLLBACK;"); assert(exists("Music/AB/3.mp3", 5));

    /* playlists */
    OK("playlist/new?name=Road%%20trip%%20%%3F"); snprintf(id, sizeof id, "%s", reply); NO("exists", "playlist/new?name=road%%20TRIP%%20%%3F"); NO("name", "playlist/new?name="); NO("name", "playlist/new?name=%%01x");
    OK("playlist/add?id=%s&songs=4,2,3,1,4", id); SAME(reply, "4");
    SAME(one("SELECT LIST_NAME FROM CUSTOM_PLAYLIST_INDEX;"), "Road trip ?");
#define ORDER one("SELECT substr(TITLE,2) FROM CUSTOM_PLAYLIST WHERE PLAYLIST_ID=%s ORDER BY ID;", id)
    SAME(ORDER, "4|2|3|1");
#define ROW(t) atoi(one("SELECT ID FROM CUSTOM_PLAYLIST WHERE PLAYLIST_ID=%s AND TITLE='T%d';", id, t))
    OK("playlist/move?id=%s&row=%d&to=3", id, ROW(4)); SAME(ORDER, "2|3|1|4"); OK("playlist/move?id=%s&row=%d&to=0", id, ROW(1)); SAME(ORDER, "1|2|3|4");
    OK("playlist/move?id=%s&row=%d&to=2", id, ROW(3)); OK("playlist/move?id=%s&row=%d&to=1", id, ROW(3)); SAME(ORDER, "1|3|2|4");
    NO("gone", "playlist/move?id=%s&row=%d&to=4", id, ROW(3)); NO("gone", "playlist/move?id=%s&row=999&to=0", id); NO("gone", "playlist/move?id=99&row=1&to=0"); SAME(ORDER, "1|3|2|4");
    SAME(one("SELECT MIN(ID)>0 FROM CUSTOM_PLAYLIST;"), "1");
    assert(get("playlist?id=%s", id) == 200 && strstr(reply, "\"Music/Z/1.mp3\",\"T1\",\"X\",1000]"));
    OK("playlist/name?id=%s&name=ROAD%%20TRIP%%20%%3F", id); OK("playlist/name?id=%s&name=Other", id); assert(get("playlists") == 200); snprintf(q, sizeof q, "[[%s,\"Other\",4,4000]]", id); SAME(reply, q);
    sql("INSERT INTO CUSTOM_PLAYLIST (PLAYLIST_ID,PATH,TRACK) VALUES (-1000,'%s/Music/AB/3.mp3',3);", card);           /* the player's queue copy */

    /* deleting puts the file and its places aside; putting it back restores both */
    NO("name", "trash/add?p="); NO("name", "trash/add?p=.diskos"); NO("gone", "trash/add?p=Music%%2Fno.mp3");
    OK("trash/add?p=Music%%2FAB"); OK("trash/add?p=Music%%2FZ%%2F1.mp3");
    assert(!exists("Music/AB/3.mp3", 5) && !exists("Music/Z/1.mp3", 5)); SAME(ORDER, "2|4"); SAME(paths_of("SONG"), "Music/A/2.flac|Music/A/4.mp3|Music/D/c.flac|Music/D/c.flac"); SAME(paths_of("MY_LOVE"), "");
    SAME(one("SELECT COUNT(*) FROM CUSTOM_PLAYLIST WHERE PLAYLIST_ID=-1000;"), "1");
    assert(get("trash") == 200 && strstr(reply, "\"Music/AB\",0,0]") && strstr(reply, "\"Music/Z/1.mp3\",1,5]"));
    char ab[24], z[24]; const char *a_ = strstr(reply, "\"Music/AB\""), *z_ = strstr(reply, "\"Music/Z/1.mp3\""); snprintf(ab, sizeof ab, "%.13s", a_ - 15); snprintf(z, sizeof z, "%.13s", z_ - 15);
    NO("gone", "trash/back?id=123"); NO("gone", "trash/back?id=..%%2F..%%2FMusic"); NO("gone", "trash/drop?id=.."); NO("gone", "trash/drop?id=");
    file("Music/Z/1.mp3", "another"); NO("exists", "trash/back?id=%s", z); assert(exists("Music/Z/1.mp3", 7)); SAME(ORDER, "2|4");
    OK("trash/add?p=Music%%2FZ"); OK("trash/back?id=%s", z); assert(exists("Music/Z/1.mp3", 5)); SAME(ORDER, "1|2|4"); SAME(paths_of("MY_LOVE"), "Music/Z/1.mp3");    /* its folder is made again */
    sql("ALTER TABLE SONG ADD COLUMN NEWER INT DEFAULT 3;");
    OK("trash/back?id=%s", ab); SAME(ORDER, "1|3|2|4"); SAME(one("SELECT ID FROM SONG WHERE TITLE='T3';"), "3"); assert(!exists(".diskos/trash", 0));
    OK("trash/add?p=Music%%2FD"); assert(get("trash") == 200); z_ = strstr(reply, "\"Music/D\""); snprintf(z, sizeof z, "%.13s", z_ - 15);
    OK("trash/drop?id=%s", z); SAME(one("SELECT COUNT(*) FROM DISKOS_TRASH_SONG WHERE TRASH_ID='%s';", z), "0"); assert(get("trash") == 200 && !strstr(reply, "Music/D"));
    /* a playlist deleted meanwhile stays deleted */
    OK("trash/add?p=Music%%2FA"); assert(get("trash") == 200); z_ = strstr(reply, "\"Music/A\""); snprintf(z, sizeof z, "%.13s", z_ - 15);
    OK("playlist/remove?id=%s&row=%d", id, ROW(3)); SAME(ORDER, "1"); OK("playlist/delete?id=%s", id); NO("gone", "playlist/name?id=%s&name=x", id); OK("trash/back?id=%s", z);
    SAME(one("SELECT COUNT(*) FROM CUSTOM_PLAYLIST WHERE PLAYLIST_ID>0;"), "0"); assert(exists("Music/A/2.flac", 5) && exists("Music/A/cover.jpg", 3));
    /* sending into a folder, and the card's own top */
    assert(ask("x", 1, "PUT /file?d=Audio&p=n.mp3 HTTP/1.1\r\nX-Token: %s\r\nContent-Length: 1\r\n\r\n", token) == 200 && exists("Audio/n.mp3", 1));
    assert(ask("x", 1, "PUT /file?d=&p=n.mp3 HTTP/1.1\r\nX-Token: %s\r\nContent-Length: 1\r\n\r\n", token) == 200 && exists("n.mp3", 1));
    assert(ask("x", 1, "PUT /file?d=.diskos&p=n.mp3 HTTP/1.1\r\nX-Token: %s\r\nContent-Length: 1\r\n\r\n", token) == 409 && ask("x", 1, "PUT /file?d=..&p=n.mp3 HTTP/1.1\r\nX-Token: %s\r\nContent-Length: 1\r\n\r\n", token) == 409);
    allowed = 0; assert(get("songs") == 409 && !strcmp(reply, "card")); allowed = 1;
    /* a big download lets the card go when it is wanted elsewhere */
    char big[300]; snprintf(big, sizeof big, "%s/big.wav", card); FILE *f = fopen(big, "w"); assert(!fseek(f, 80 << 20, SEEK_SET)); fputc(1, f); fclose(f);
    assert(post("ticket?p=big.wav") == 200); int s = dial(), n = snprintf(q, sizeof q, "GET /get/%s HTTP/1.1\r\n\r\n", reply);
    assert(send(s, q, (size_t)n, 0) == n); nap(200); assert(leases == 1 && get("state") == 200); allowed = 0; nap(400); assert(!leases); allowed = 1; close(s);
    /* the permission ends with the run */
    addmusic_stop(); while(addmusic_running()) nap(5); begin(); login(); NO("ask", "mkdir?p=New2"); addmusic_stop(); while(addmusic_running()) nap(5);
    assert(!leases && !writers); sqlite3_close(db); remove(DB_PATH);
}
static void hostile(void){
    char *b = calloc(1, 9000), old[64]; snprintf(old, sizeof old, "%s", token);
    begin();
    assert(ask(NULL, 0, "GET /check?p=a.mp3&s=1 HTTP/1.1\r\nX-Token: %s\r\n\r\n", old) == 403);      /* a new run, a new token */
    memset(b, 'a', 8999);
    int s = dial(); (void)!send(s, b, 8999, 0); int r = finish(s); assert(r == 400 || r == 0);          /* no end of header */
    s = dial(); (void)!send(s, "GET / HT\0TP", 11, 0); assert(finish(s) == 0);
    assert(ask(NULL, 0, "\r\n\r\n") == 400);
    int idle[8]; for(int i = 0; i < 8; i++){ idle[i] = dial(); nap(20); }                               /* browsers open spare connections */
    assert(ask(NULL, 0, "GET / HTTP/1.1\r\n\r\n") == 200);
    for(int i = 0; i < 8; i++) close(idle[i]);
    unsigned seed = 7;                                                                                  /* noise with some structure */
    static const char *const bits[] = { "GET ", "PUT ", "POST ", "/file?p=", "/check?", "/login", "%", "%2", "%2F", "&", "=", " HTTP/1.1", "\r\n", "\r\n\r\n",
                                        "X-Token:", "/api/", "/get/", "dir?p=", "X-Code: ", "Content-Length: ", "99999999999999999999", "Expect: 100-continue", "\xff\xfe", ".." };
    for(int i = 0; i < 1500; i++){
        size_t n = 0;
        for(int k = rand_r(&seed) % 14; k >= 0; k--){ const char *w = bits[(unsigned)rand_r(&seed) % (sizeof bits / sizeof *bits)]; memcpy(b + n, w, strlen(w)); n += strlen(w); }
        s = dial(); if(s < 0) break;                                                                    /* it may have ended on wrong codes */
        (void)!send(s, b, n, 0); shutdown(s, SHUT_WR); finish(s);
    }
    addmusic_stop(); begin();
    /* guessing: a new code after 5, the end after 20 */
    addmusic_status(&st); snprintf(old, sizeof old, "%s", st.code);
    for(int i = 1; i <= 20; i++){
        addmusic_status(&st);
        assert(ask(NULL, 0, "POST /login HTTP/1.1\r\nX-Code: %s\r\n\r\n", "00000x") == 403);
        addmusic_status(&st); if(i == 4) assert(!strcmp(st.code, old)); if(i == 5) assert(strcmp(st.code, old));
    }
    while(addmusic_running()) nap(5);
    addmusic_status(&st); assert(st.state == AM_ENDED_CODES && !leases && !writers);
    begin(); nap(AM_IDLE_MS + 500); assert(!addmusic_running()); addmusic_status(&st); assert(st.state == AM_ENDED_IDLE);
    free(b);
}
int main(void){
    signal(SIGPIPE, SIG_IGN);
    assert(mkdtemp(card));
    paths(); uploads(); pictures(); manager(); hostile();
    char rm[80]; snprintf(rm, sizeof rm, "rm -r '%s'", card); assert(!system(rm));
    puts("addmusic: all tests passed");
    return 0;
}
