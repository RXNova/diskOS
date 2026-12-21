/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
/* addmusic.c over a real socket on 127.0.0.1, with a temporary folder as the card. */
#include "../addmusic.h"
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
static char reply[70000];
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
    assert(ask(NULL, 0, "GET / HTTP/1.1\r\n\r\n") == 200 && strstr(reply, "Add music to your Disc") && strstr(reply, "</script>"));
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
                                        "X-Token:", "X-Code: ", "Content-Length: ", "99999999999999999999", "Expect: 100-continue", "\xff\xfe", ".." };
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
    paths(); uploads(); hostile();
    char rm[80]; snprintf(rm, sizeof rm, "rm -r '%s'", card); assert(!system(rm));
    puts("addmusic: all tests passed");
    return 0;
}
