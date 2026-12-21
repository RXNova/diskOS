/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
#include "addmusic.h"
#include "addmusic_page.h"
#include "artcache.h"
#include "musicman.h"
#include "scanner.h"
#include "sdio.h"
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/ioctl.h>
#include <net/if.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <time.h>
#include <unistd.h>
#ifdef __linux__
#include <sys/vfs.h>
#endif
#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0
#endif

#ifndef AM_PORTS
#define AM_PORTS 80, 8080            /* 80 keeps the address short; the other if something already has it */
#endif
#ifndef AM_IDLE_MS
#define AM_IDLE_MS (10 * 60 * 1000)  /* stop when nobody has used it for this long */
#endif
#define AM_CLIENTS 6
#define AM_HEAD 4096                 /* request line and headers */
#define AM_CHUNK 65536
#define AM_QUIET_MS 15000            /* a client that neither sends nor takes anything */
#define AM_BATCH_MS 30000            /* a batch whose page went away */
#define AM_EDIT_MS 8000               /* the library is scanned this long after the last change */
#define AM_TICKET_MS 60000           /* a download must begin by then */
#define AM_TICKETS 32
#define AM_SPARE (16ull << 20)       /* card space left alone */
#define AM_PATH MM_PATH              /* bytes */
#define AM_DEPTH 8
#define AM_TRIES 5                   /* wrong codes before a new one is shown */
#define AM_TRIES_ALL 20              /* ... before the server stops */
#define PART_DIR ".diskos"
#define PART "addmusic.part"

static pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;
static am_status_t g_st;             /* under g_mu */
static atomic_int g_run, g_live;
static char g_card[256], g_ip[16], g_token[33];
static int g_wrong;

typedef struct {
    int fd;
    enum { C_HEAD, C_BODY, C_SEND, C_DRAIN } st;
    int64_t last;
    char head[AM_HEAD + 1]; int n;
    char small[1100];
    const char *out; size_t len, off;       /* the answer: its header from small[], then body */
    const char *body; size_t blen;
    char *heap;                             /* the body, when it was made for this answer */
    int file; uint64_t left;                /* or a file (-1 = none), sent in pieces of heap[] */
    int leased;                             /* ... from the card */
    int owns;                               /* this client's upload holds the card */
} client;

/* the one upload */
static struct {
    client *by;
    int dir, fd;                            /* .diskos, and the part in it */
    uint64_t size, got, before, total;
    char path[AM_PATH];
    int64_t rate_at; uint64_t rate_got;
} U = { .dir = -1, .fd = -1 };
static struct { char id[33]; char path[AM_PATH]; int64_t at; } T[AM_TICKETS];
static int g_ticket;
static int64_t g_batch_at, g_used_at;
static int64_t g_edit_at;            /* under g_mu */
static char *g_chunk;

static int64_t now_ms(void){ struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000ll + t.tv_nsec / 1000000; }

/* ---- names ---- */
int addmusic_type(const char *name){
    static const char *const SONG[] = { "mp3", "flac", "wav", "m4a", "m4b", "aac", "ogg", "oga", "opus", "ape", "aif", "aiff",
                                        "wma", "dsf", "dff", "dts", "iso" };
    static const char *const WITH[] = { "cue", "lrc", "jpg", "jpeg", "png", "m3u", "m3u8" };
    const char *dot = strrchr(name, '.');
    if(!dot || dot == name) return 0;
    for(unsigned i = 0; i < sizeof SONG / sizeof *SONG; i++) if(!strcasecmp(dot + 1, SONG[i])) return 2;
    for(unsigned i = 0; i < sizeof WITH / sizeof *WITH; i++) if(!strcasecmp(dot + 1, WITH[i])) return 1;
    return 0;
}
int addmusic_clean_path(const char *in, char *out, int cap){
    int o = 0, depth = 0;
    if(!*in) return -1;
    while(*in){
        int start = o;
        if(depth++ == AM_DEPTH) return -1;
        while(*in == ' ') in++;
        while(*in && *in != '/'){
            int n = utf8_len((const unsigned char *)in);
            if(!n || o + n + 2 > cap) return -1;
            unsigned char c = (unsigned char)*in;
            if(c < 0x20 || c == 0x7F) return -1;
            if(strchr("\\:*?\"<>|", c)) out[o++] = '_';
            else { memcpy(out + o, in, (size_t)n); o += n; }
            in += n;
        }
        while(o > start && (out[o-1] == ' ' || out[o-1] == '.')) o--;      /* FAT drops these: "." and ".." end up empty */
        if(o == start || out[start] == '.' || o - start > 255) return -1;  /* empty, hidden, too long */
        if(*in == '/'){ in++; if(!*in) return -1; out[o++] = '/'; }
    }
    out[o] = 0;
    return 0;
}
static int number(const char *s, uint64_t *v){
    if(!*s || strlen(s) > 18) return -1;
    for(*v = 0; *s; s++){ if(*s < '0' || *s > '9') return -1; *v = *v * 10 + (uint64_t)(*s - '0'); }
    return 0;
}
static uint64_t query_number(const char *q, const char *key){
    char b[24]; uint64_t v;
    return query_value(q, key, b, sizeof b) || number(b, &v) ? 0 : v;
}

/* ---- the card ---- */
static void lease_end(void){ sd_write_end(); sd_io_end(); }
static int lease_begin(void){
    if(!sd_io_begin()) return 0;
    if(!sd_write_begin()){ sd_io_end(); return 0; }
    return 1;
}
static int dir_open(int at, const char *name, int make){
    int fd = openat(at, name, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    if(fd < 0 && errno == ENOENT && make && (!mkdirat(at, name, 0755) || errno == EEXIST))
        fd = openat(at, name, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    return fd;
}
/* NULL = it may be sent. With the lease held. */
static const char *refusal(const char *path, uint64_t size){
    struct statvfs v; struct stat st; const char *leaf;
    if(!addmusic_type(path)) return "type";
    if(!size) return "empty";
    int d = musicman_dir_of(g_card, path, 0, &leaf);
    if(d >= 0){
        int there = !fstatat(d, leaf, &st, AT_SYMLINK_NOFOLLOW), e = errno;
        close(d);
        if(there) return "exists";
        if(e != ENOENT) return "card";
    } else if(errno != ENOENT) return "card";
#ifdef __linux__
    struct statfs f;
    if(!statfs(g_card, &f) && f.f_type == 0x4d44 && size > 0xFFFFFFFFull) return "big";    /* FAT32 */
#endif
    if(statvfs(g_card, &v)) return "card";
    return (uint64_t)v.f_bavail * v.f_frsize < size + AM_SPARE ? "full" : NULL;
}
static void upload_end(void){
    if(!U.by) return;
    if(U.fd >= 0) close(U.fd);
    if(U.dir >= 0){ unlinkat(U.dir, PART, 0); close(U.dir); }
    U.fd = U.dir = -1;
    U.by->owns = 0; U.by = NULL;
    lease_end();
    g_batch_at = now_ms();
    pthread_mutex_lock(&g_mu); g_st.receiving = 0; g_st.rate = 0; pthread_mutex_unlock(&g_mu);
}
static const char *upload_begin(client *c, const char *path, uint64_t size, const char *q){
    if(U.by) return "busy";
    if(!lease_begin()) return "card";
    const char *no = refusal(path, size);
    int root = -1;
    if(!no){
        root = open(g_card, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
        U.dir = root < 0 ? -1 : dir_open(root, PART_DIR, 1);
        if(root >= 0) close(root);
        U.fd = U.dir < 0 ? -1 : openat(U.dir, PART, O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW | O_CLOEXEC, 0644);
        if(U.fd < 0) no = "card";
    }
    if(no){ if(U.dir >= 0) close(U.dir); U.dir = -1; lease_end(); return no; }
    U.by = c; c->owns = 1;
    snprintf(U.path, sizeof U.path, "%s", path);
    U.size = size; U.got = U.rate_got = 0; U.rate_at = now_ms();
    U.before = query_number(q, "b"); U.total = query_number(q, "t");
    if(U.total < size || U.total >> 50) U.total = size;                       /* the page's own numbers only drive the ring */
    if(U.before > U.total - size) U.before = U.total - size;
    uint64_t i = query_number(q, "i"), n = query_number(q, "n");
    const char *name = strrchr(path, '/'); name = name ? name + 1 : path;
    pthread_mutex_lock(&g_mu);
    g_st.receiving = g_st.busy = 1;
    g_st.count = n > 0 && n < 100000 ? (int)n : 1;
    g_st.index = i > 0 && i <= (uint64_t)g_st.count ? (int)i : 1;
    g_st.percent = (int)(U.before * 100 / U.total);
    int o = 0;
    for(int k; name[o] && (k = utf8_len((const unsigned char *)name + o)) && o + k < (int)sizeof g_st.name; o += k) memcpy(g_st.name + o, name + o, (size_t)k);
    g_st.name[o] = 0;
    pthread_mutex_unlock(&g_mu);
    return NULL;
}
static const char *upload_write(const char *b, size_t n){
    if(!sd_io_allowed()) return "card";                      /* the card is wanted elsewhere */
    while(n){
        ssize_t w = write(U.fd, b, n);
        if(w < 0 && errno == EINTR) continue;
        if(w <= 0) return w < 0 && (errno == ENOSPC || errno == EDQUOT) ? "full" : w < 0 && errno == EFBIG ? "big" : "card";
        b += w; n -= (size_t)w; U.got += (uint64_t)w;
    }
    int64_t t = now_ms();
    pthread_mutex_lock(&g_mu);
    g_st.percent = (int)((U.before + U.got) * 100 / U.total);
    if(t - U.rate_at >= 1000){
        unsigned r = (unsigned)((U.got - U.rate_got) * 1000 / (uint64_t)(t - U.rate_at));
        g_st.rate = g_st.rate ? (g_st.rate * 3u + r) / 4u : r;
        U.rate_at = t; U.rate_got = U.got;
    }
    pthread_mutex_unlock(&g_mu);
    return NULL;
}
/* Every byte is here: make sure the card has them, then give the file its name. */
static const char *upload_finish(void){
    struct stat st; const char *leaf, *no = NULL;
    int bad = fsync(U.fd); bad |= close(U.fd); U.fd = -1;
    int d = bad ? -1 : musicman_dir_of(g_card, U.path, 1, &leaf);
    if(d < 0) no = "card";
    else if(!fstatat(d, leaf, &st, AT_SYMLINK_NOFOLLOW)) no = "exists";
    else if(errno != ENOENT || renameat(U.dir, PART, d, leaf)) no = "card";
    else fsync(d);
    if(d >= 0) close(d);
    if(!no){
        pthread_mutex_lock(&g_mu);
        g_st.changes++; g_st.added += addmusic_type(U.path) == 2;
        pthread_mutex_unlock(&g_mu);
    }
    return no;
}

/* ---- HTTP ---- */
static void answer(client *c, int status, const char *type, const char *body, size_t n){
    const char *word = status == 200 ? "OK" : status == 403 ? "Forbidden" : status == 404 ? "Not Found" : status == 409 ? "Conflict" : "Bad Request";
    int h = snprintf(c->small, sizeof c->small,
        "HTTP/1.1 %d %s\r\nContent-Type: %s\r\nContent-Length: %zu\r\nCache-Control: no-store\r\n"
        "X-Content-Type-Options: nosniff\r\nX-Frame-Options: DENY\r\nReferrer-Policy: no-referrer\r\nConnection: close\r\n\r\n",
        status, word, type, n);
    c->out = c->small; c->len = (size_t)h; c->off = 0;
    c->body = body; c->blen = n;
    c->st = C_SEND;
}
static void say(client *c, int status, const char *word){ answer(c, status, "text/plain", word, strlen(word)); }
static void hand(client *c, char *json, size_t n){ c->heap = json; answer(c, 200, "application/json", json, n); }
/* sends size bytes of an open file from where it stands and closes it; as an attachment when it has a name */
static void send_file(client *c, int fd, unsigned long long size, const char *type, const char *name){
    int o;
    if( !(c->heap = malloc(AM_CHUNK))){ close(fd); say(c, 409, "card"); return; }
    o = snprintf(c->small, sizeof c->small, "HTTP/1.1 200 OK\r\nContent-Type: %s\r\nContent-Length: %llu\r\nCache-Control: no-store\r\n"
        "X-Content-Type-Options: nosniff\r\nReferrer-Policy: no-referrer\r\nConnection: close\r\n", type, size);
    if(name){
        o += snprintf(c->small + o, sizeof c->small - (size_t)o, "Content-Disposition: attachment; filename*=UTF-8''");
        for(const unsigned char *s = (const unsigned char *)name; *s && o < (int)sizeof c->small - 10; s++)
            o += snprintf(c->small + o, sizeof c->small - (size_t)o, strchr("-_.", *s) || (unsigned)(*s | 32) - 'a' < 26 || (unsigned)*s - '0' < 10 ? "%c" : "%%%02X", *s);
        o += snprintf(c->small + o, sizeof c->small - (size_t)o, "\r\n");
    }
    o += snprintf(c->small + o, sizeof c->small - (size_t)o, "\r\n");
    c->out = c->small; c->len = (size_t)o; c->off = 0; c->body = NULL;
    c->file = fd; c->left = size; c->st = C_SEND;
}
static void refuse(client *c, const char *why){
    if(!strcmp(why, "card")){ pthread_mutex_lock(&g_mu); g_st.failed++; pthread_mutex_unlock(&g_mu); }
    say(c, 409, why);
}
static int header(const char *head, const char *name, char *out, int cap){
    size_t k = strlen(name);
    for(const char *l = strstr(head, "\r\n"); l && l[2]; l = strstr(l + 2, "\r\n")){
        const char *s = l + 2;
        if(strncasecmp(s, name, k) || s[k] != ':') continue;
        s += k + 1; while(*s == ' ' || *s == '\t') s++;
        int n = (int)strcspn(s, "\r\n");
        while(n && (s[n-1] == ' ' || s[n-1] == '\t')) n--;
        if(n >= cap) return -1;
        memcpy(out, s, (size_t)n); out[n] = 0;
        return 0;
    }
    return -1;
}
static int same(const char *a, const char *b){       /* no early exit: the time says nothing about the match */
    size_t n = strlen(b); unsigned d = strlen(a) != n;
    for(size_t i = 0; i < n && a[i]; i++) d |= (unsigned)(a[i] ^ b[i]);
    return !d;
}
static int randomness(void *out, size_t n){
    int fd = open("/dev/urandom", O_RDONLY | O_CLOEXEC);
    ssize_t r = fd < 0 ? -1 : read(fd, out, n);
    if(fd >= 0) close(fd);
    return r == (ssize_t)n ? 0 : -1;
}
static int new_code(void){
    uint32_t r;
    if(randomness(&r, sizeof r)) return -1;
    pthread_mutex_lock(&g_mu); snprintf(g_st.code, sizeof g_st.code, "%06u", (unsigned)(r % 1000000u)); pthread_mutex_unlock(&g_mu);
    return 0;
}
static void login(client *c){
    char given[16], code[8];
    pthread_mutex_lock(&g_mu); snprintf(code, sizeof code, "%s", g_st.code); pthread_mutex_unlock(&g_mu);
    if(!header(c->head, "X-Code", given, sizeof given) && same(given, code)){
        pthread_mutex_lock(&g_mu); g_st.joined = 1; pthread_mutex_unlock(&g_mu);
        g_used_at = now_ms();
        say(c, 200, g_token);
        return;
    }
    say(c, 403, "code");
    if(++g_wrong >= AM_TRIES_ALL || (g_wrong % AM_TRIES == 0 && new_code())){
        pthread_mutex_lock(&g_mu); g_st.state = AM_ENDED_CODES; pthread_mutex_unlock(&g_mu);
        atomic_store(&g_run, 0);
    }
}
static void edited(void){ pthread_mutex_lock(&g_mu); g_edit_at = now_ms(); g_st.edits++; pthread_mutex_unlock(&g_mu); }
/* asks on the Disc, unless it was allowed already */
static int may_change(void){
    pthread_mutex_lock(&g_mu);
    int ok = g_st.allowed; if(!ok) g_st.asking = 1;
    pthread_mutex_unlock(&g_mu);
    return ok;
}
static void state(client *c){
    struct statvfs v; am_status_t s; char *b = malloc(200);
    if(!b){ say(c, 409, "failed"); return; }
    int card = sd_io_begin(); if(card){ card = !statvfs(g_card, &v); sd_io_end(); }
    addmusic_status(&s);
    int n = snprintf(b, 200, "{\"free\":%llu,\"size\":%llu,\"allowed\":%d,\"asking\":%d,\"scanning\":%d,\"changes\":%u}",
        card ? (unsigned long long)v.f_bavail * v.f_frsize : 0ull, card ? (unsigned long long)v.f_blocks * v.f_frsize : 0ull,
        s.allowed, s.asking, scanner_active() ? 1 : 0, s.changes + s.edits);
    hand(c, b, (size_t)n);
}
static void cover(client *c, const char *path){                  /* the small picture the Disc has made for this song; else the one it came with */
    const char *leaf, *type = NULL; struct stat st; long long at = 0; unsigned long long size = 0;
    char abs[1024], tmp[] = "/tmp/diskos-web-XXXXXX"; int fd = mkstemp(tmp);
    if(fd < 0){ say(c, 409, "failed"); return; }
    close(fd); snprintf(abs, sizeof abs, "%s/%s", g_card, path);
    fd = artcache_get_cover_background(abs, tmp) ? -1 : open(tmp, O_RDONLY | O_CLOEXEC);
    unlink(tmp);
    if(fd >= 0 && !fstat(fd, &st)){ send_file(c, fd, (unsigned long long)st.st_size, "image/bmp", NULL); return; }
    if(!sd_io_begin()){ say(c, 409, "card"); return; }
    for(int i = 0; i < 2 && !type; i++){
        if(fd >= 0) close(fd);
        int d = i ? -1 : musicman_dir_of(g_card, path, 0, &leaf);
        fd = i ? musicman_folder_cover(g_card, path) : d < 0 ? -1 : openat(d, leaf, O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
        if(d >= 0) close(d);
        if(fd >= 0) type = musicman_picture(fd, &at, &size);
    }
    if(type && lseek(fd, (off_t)at, SEEK_SET) >= 0){
        send_file(c, fd, size, type, NULL);
        if(c->file >= 0){ c->leased = 1; return; }
    } else { if(fd >= 0) close(fd); say(c, 404, "missing"); }
    sd_io_end();
}
/* a download is a plain link, which cannot carry the token: it gets a ticket that works once */
static void ticket(client *c, const char *path){
    unsigned char r[16]; int i = g_ticket++ % AM_TICKETS;
    if(randomness(r, sizeof r)){ say(c, 409, "failed"); return; }
    for(int k = 0; k < 16; k++) snprintf(T[i].id + 2 * k, 3, "%02x", r[k]);
    snprintf(T[i].path, sizeof T[i].path, "%s", path); T[i].at = now_ms();
    say(c, 200, T[i].id);                                        /* answered long before 32 more are asked for */
}
static void download(client *c, const char *id){
    int i = 0; struct stat st; const char *leaf;
    while(i < AM_TICKETS && (!T[i].id[0] || !same(id, T[i].id) || now_ms() - T[i].at > AM_TICKET_MS)) i++;
    if(i == AM_TICKETS){ say(c, 404, "missing"); return; }
    T[i].id[0] = 0; g_used_at = now_ms();
    if(!sd_io_begin()){ say(c, 409, "card"); return; }
    int d = musicman_dir_of(g_card, T[i].path, 0, &leaf), fd = d < 0 ? -1 : openat(d, leaf, O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
    if(d >= 0) close(d);
    if(fd < 0 || fstat(fd, &st) || !S_ISREG(st.st_mode)){ if(fd >= 0) close(fd); sd_io_end(); say(c, 404, "missing"); return; }
    send_file(c, fd, (unsigned long long)st.st_size, "application/octet-stream", leaf);
    if(c->file >= 0) c->leased = 1; else sd_io_end();
}
static void manage(client *c, const char *method, const char *what, const char *q){
    int kind = musicman_kind(what); char *json; size_t n;
    if(!kind || strcmp(method, kind == MM_CHANGE ? "POST" : "GET")){ say(c, 404, "missing"); return; }
    if(kind == MM_CHANGE && !may_change()){ say(c, 409, "ask"); return; }
    if(U.by && kind == MM_CHANGE){ say(c, 409, "busy"); return; }
    if(!lease_begin()){ say(c, 409, "card"); return; }
    const char *no = musicman(g_card, what, q, &json, &n);
    lease_end();
    /* moving rows also drops their sort names, which a scan reads again */
    if(!no && (!strcmp(what, "move") || !strcmp(what, "trash/add") || !strcmp(what, "trash/back"))) edited();
    if(no) say(c, 409, no); else hand(c, json, n);
}
/* the header is complete: c->head, terminated, with `extra` body bytes after it */
static void request(client *c, const char *extra, size_t have){
    char method[8], target[AM_HEAD], value[40], raw[AM_PATH], in[AM_PATH], path[AM_PATH];
    if(sscanf(c->head, "%7s %4095s", method, target) != 2){ say(c, 400, "request"); return; }
    _Static_assert(sizeof target >= 4096, "sscanf width");
    char *q = strchr(target, '?');
    if(q) *q++ = 0;
    if(!strcmp(method, "GET") && !strcmp(target, "/")){ answer(c, 200, "text/html; charset=utf-8", AM_PAGE, sizeof AM_PAGE - 1); return; }
    if(!strcmp(method, "POST") && !strcmp(target, "/login")){ login(c); return; }
    if(!strcmp(method, "GET") && !strncmp(target, "/get/", 5)){ download(c, target + 5); return; }
    int api = !strncmp(target, "/api/", 5);
    int check = !strcmp(method, "GET") && !strcmp(target, "/check"), put = !strcmp(method, "PUT") && !strcmp(target, "/file");
    int done = !strcmp(method, "POST") && !strcmp(target, "/done");
    if(!check && !put && !done && !api){ say(c, 404, "missing"); return; }
    if(header(c->head, "X-Token", value, sizeof value) || !same(value, g_token)){ say(c, 403, "token"); return; }
    if(!strcmp(target, "/api/state") && !strcmp(method, "GET")){ state(c); return; }      /* a waiting page is not use */
    g_used_at = now_ms();
    if(api){
        const char *what = target + 5; int get = !strcmp(method, "GET");
        if(!get && !strcmp(what, "allow")) say(c, 200, may_change() ? "yes" : "ask");
        else if((get && !strcmp(what, "cover")) || (!get && !strcmp(what, "ticket"))){
            if(!q || query_value(q, "p", path, sizeof path) || !musicman_path_ok(path)) say(c, 409, "name");
            else if(get) cover(c, path); else ticket(c, path);
        } else manage(c, method, what, q ? q : "");
        return;
    }
    g_batch_at = now_ms();
    if(done){
        pthread_mutex_lock(&g_mu); if(!g_st.receiving) g_st.busy = 0; pthread_mutex_unlock(&g_mu);
        say(c, 200, "ok");
        return;
    }
    uint64_t size = 0;
    /* into Music, or the folder d as a listing named it */
    if(query_value(q, "d", in, sizeof in)) snprintf(in, sizeof in, "Music");
    int o = in[0] ? snprintf(path, sizeof path, "%s/", in) : 0;
    if((in[0] && !musicman_path_ok(in)) || o >= AM_PATH || query_value(q, "p", raw, sizeof raw) || addmusic_clean_path(raw, path + o, AM_PATH - o)
       || !musicman_path_ok(path)){ say(c, 409, "name"); return; }
    if(check){
        const char *no = "card";
        size = query_number(q, "s");
        if(lease_begin()){ no = refusal(path, size); lease_end(); }
        if(no) say(c, 409, no); else say(c, 200, "ok");
        return;
    }
    if(header(c->head, "Content-Length", value, sizeof value) || number(value, &size)){ say(c, 400, "length"); return; }
    if(have > size){ say(c, 400, "length"); return; }
    const char *no = upload_begin(c, path, size, q);
    if(!no && have) no = upload_write(extra, have);
    if(!no && U.got == U.size){ no = upload_finish(); if(!no) say(c, 200, "ok"); upload_end(); if(!no) return; }
    if(no){ if(c->owns) upload_end(); refuse(c, no); return; }
    c->st = C_BODY;
    if(!header(c->head, "Expect", value, sizeof value) && !strcasecmp(value, "100-continue"))
        (void)!send(c->fd, "HTTP/1.1 100 Continue\r\n\r\n", 25, MSG_NOSIGNAL);
}
static void client_close(client *c){
    if(c->owns) upload_end();
    if(c->file >= 0) close(c->file);
    if(c->leased) sd_io_end();
    free(c->heap);
    close(c->fd); memset(c, 0, sizeof *c); c->fd = c->file = -1;
}
static void client_step(client *c, int64_t t){
    if(c->st == C_HEAD){
        ssize_t r = recv(c->fd, c->head + c->n, (size_t)(AM_HEAD - c->n), 0);
        if(r <= 0){ if(r == 0 || (errno != EAGAIN && errno != EINTR)) client_close(c); return; }
        c->n += (int)r;                                       /* `last` stays: the header has one deadline as a whole */
        char *end = memmem(c->head, (size_t)c->n, "\r\n\r\n", 4);
        if(memchr(c->head, 0, (size_t)(end ? end - c->head : c->n))){ client_close(c); return; }    /* the file after it may have any byte */
        if(!end){ if(c->n == AM_HEAD) say(c, 400, "header"); return; }
        size_t have = (size_t)(c->head + c->n - (end + 4));
        end[2] = 0; c->last = t;
        request(c, end + 4, have);
    } else if(c->st == C_BODY){
        uint64_t left = U.size - U.got;
        ssize_t r = recv(c->fd, g_chunk, left < AM_CHUNK ? (size_t)left : AM_CHUNK, 0);
        if(r <= 0){ if(r == 0 || (errno != EAGAIN && errno != EINTR)) client_close(c); return; }
        const char *no = upload_write(g_chunk, (size_t)r);
        if(!no && U.got == U.size){ no = upload_finish(); if(!no) say(c, 200, "ok"); }
        c->last = g_used_at = now_ms();
        if(no){ upload_end(); refuse(c, no); }
        else if(c->st == C_SEND) upload_end();
    } else if(c->st == C_SEND){
        ssize_t w = send(c->fd, c->out + c->off, c->len - c->off, MSG_NOSIGNAL);
        if(w < 0){ if(errno != EAGAIN && errno != EINTR) client_close(c); return; }
        c->off += (size_t)w; c->last = t;
        if(c->off < c->len) return;
        if(c->body){ c->out = c->body; c->len = c->blen; c->off = 0; c->body = NULL; return; }
        if(c->left){                                              /* the next piece of a file */
            ssize_t r = c->leased && !sd_io_allowed() ? -1 : read(c->file, c->heap, c->left < AM_CHUNK ? (size_t)c->left : AM_CHUNK);
            if(r <= 0){ client_close(c); return; }                /* too short: the browser sees a failed download */
            c->left -= (uint64_t)r; c->out = c->heap; c->len = (size_t)r; c->off = 0;
            if(c->leased) g_used_at = t;
            return;
        }
        shutdown(c->fd, SHUT_WR); c->st = C_DRAIN;            /* closing on unread bytes would lose the answer */
    } else {
        ssize_t r = recv(c->fd, g_chunk, AM_CHUNK, 0);
        if(r == 0 || (r < 0 && errno != EAGAIN && errno != EINTR)) client_close(c);
    }
}
static int address_gone(void){
#ifdef __linux__
    if(!strcmp(g_ip, "127.0.0.1")) return 0;                  /* tests */
    struct ifreq r; memset(&r, 0, sizeof r); snprintf(r.ifr_name, sizeof r.ifr_name, "wlan0");
    int s = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0); if(s < 0) return 0;
    int gone = ioctl(s, SIOCGIFADDR, &r) != 0 || ((struct sockaddr_in *)(void *)&r.ifr_addr)->sin_addr.s_addr != inet_addr(g_ip);
    close(s);
    return gone;
#else
    return 0;
#endif
}
static void *serve(void *arg){
    int lfd = (int)(intptr_t)arg;
    client *cs = calloc(AM_CLIENTS, sizeof *cs);
    g_chunk = malloc(AM_CHUNK);
    int64_t net_at = now_ms();
    am_state_t why = AM_OFF;
    for(int i = 0; cs && i < AM_CLIENTS; i++) cs[i].fd = cs[i].file = -1;
    if(cs && g_chunk && lease_begin()){                       /* a part left by a lost power supply */
        int root = open(g_card, O_RDONLY | O_DIRECTORY | O_CLOEXEC), d = root < 0 ? -1 : dir_open(root, PART_DIR, 0);
        if(d >= 0){ unlinkat(d, PART, 0); close(d); }
        if(root >= 0) close(root);
        lease_end();
    }
    while(cs && g_chunk && atomic_load(&g_run)){
        struct pollfd p[AM_CLIENTS + 1]; client *of[AM_CLIENTS + 1]; int n = 1;
        p[0] = (struct pollfd){ .fd = lfd, .events = POLLIN };
        for(int i = 0; i < AM_CLIENTS; i++) if(cs[i].fd >= 0){
            of[n] = &cs[i]; p[n++] = (struct pollfd){ .fd = cs[i].fd, .events = cs[i].st == C_SEND ? POLLOUT : POLLIN };
        }
        int ready = poll(p, (nfds_t)n, 250);
        int64_t t = now_ms();
        for(int i = 1; ready > 0 && i < n; i++) if(p[i].revents) client_step(of[i], t);
        if(ready > 0 && p[0].revents & POLLIN){
            int fd = accept(lfd, NULL, NULL); client *c = NULL;
            for(int i = 0; i < AM_CLIENTS && fd >= 0; i++) if(cs[i].fd < 0) c = &cs[i];
            for(int i = 0; i < AM_CLIENTS && fd >= 0 && !c; i++) if(cs[i].st == C_HEAD && !cs[i].n){ client_close(&cs[i]); c = &cs[i]; }
            if(fd >= 0 && !c) close(fd);
            else if(fd >= 0){
                fcntl(fd, F_SETFD, FD_CLOEXEC); fcntl(fd, F_SETFL, O_NONBLOCK);
                memset(c, 0, sizeof *c); c->fd = fd; c->file = -1; c->last = t;
            }
        }
        for(int i = 0; i < AM_CLIENTS; i++)
            if(cs[i].fd >= 0 && t - cs[i].last > (cs[i].st == C_DRAIN ? 2000 : AM_QUIET_MS)) client_close(&cs[i]);
        for(int i = 0; i < AM_CLIENTS; i++) if(cs[i].fd >= 0 && cs[i].leased && !sd_io_allowed()) client_close(&cs[i]);
        if(U.by && !sd_io_allowed()){ client *c = U.by; upload_end(); refuse(c, "card"); }
        if(!U.by && t - g_batch_at > AM_BATCH_MS){ pthread_mutex_lock(&g_mu); g_st.busy = 0; pthread_mutex_unlock(&g_mu); }
        if(t - g_used_at > AM_IDLE_MS){ why = AM_ENDED_IDLE; break; }
        if(t - net_at > 2000){ net_at = t; if(address_gone()){ why = AM_ENDED_NET; break; } }
    }
    for(int i = 0; cs && i < AM_CLIENTS; i++) if(cs[i].fd >= 0){
        if(cs[i].st == C_SEND && (!cs[i].body || cs[i].blen < 64)){              /* a last word, e.g. "code" */
            (void)!send(cs[i].fd, cs[i].out + cs[i].off, cs[i].len - cs[i].off, MSG_NOSIGNAL);
            if(cs[i].body) (void)!send(cs[i].fd, cs[i].body, cs[i].blen, MSG_NOSIGNAL);
        }
        client_close(&cs[i]);
    }
    close(lfd);
    free(cs); free(g_chunk); g_chunk = NULL;
    memset(g_token, 0, sizeof g_token); memset(T, 0, sizeof T);
    musicman_end();
    pthread_mutex_lock(&g_mu);
    if(g_st.state != AM_ENDED_CODES) g_st.state = why;
    g_st.busy = g_st.joined = g_st.receiving = g_st.asking = g_st.allowed = 0; g_st.code[0] = 0;
    pthread_mutex_unlock(&g_mu);
    atomic_store(&g_live, 0);
    return NULL;
}

int addmusic_start(const char *ipv4, const char *card){
    static const int PORTS[] = { AM_PORTS };
    struct sockaddr_in a = { .sin_family = AF_INET };
    unsigned char r[16]; int fd = -1, port = 0, one = 1;
    if(atomic_load(&g_live)) return -1;
    if(inet_pton(AF_INET, ipv4, &a.sin_addr) != 1 || !a.sin_addr.s_addr || randomness(r, sizeof r)) return -1;
    snprintf(g_ip, sizeof g_ip, "%s", ipv4); snprintf(g_card, sizeof g_card, "%s", card);
    for(int i = 0; i < 16; i++) snprintf(g_token + 2 * i, 3, "%02x", r[i]);
    for(unsigned i = 0; i < sizeof PORTS / sizeof *PORTS && fd < 0; i++){
        fd = socket(AF_INET, SOCK_STREAM, 0); if(fd < 0) return -1;
        fcntl(fd, F_SETFD, FD_CLOEXEC); fcntl(fd, F_SETFL, O_NONBLOCK);
        setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
        port = PORTS[i]; a.sin_port = htons((uint16_t)port);
        if(bind(fd, (struct sockaddr *)(void *)&a, sizeof a) || listen(fd, 8)){ close(fd); fd = -1; }
    }
    if(fd < 0) return -1;
    unsigned changes = g_st.changes, edits = g_st.edits;      /* the thread is gone: nobody else writes these */
    pthread_mutex_lock(&g_mu);
    memset(&g_st, 0, sizeof g_st); g_st.changes = changes; g_st.edits = edits; g_st.state = AM_ON; g_st.port = port;
    pthread_mutex_unlock(&g_mu);
    g_wrong = 0; g_used_at = g_batch_at = now_ms(); g_edit_at = 0;
    atomic_store(&g_run, 1); atomic_store(&g_live, 1);
    pthread_t th;
    if(new_code() || pthread_create(&th, NULL, serve, (void *)(intptr_t)fd)){
        close(fd); atomic_store(&g_run, 0); atomic_store(&g_live, 0);
        pthread_mutex_lock(&g_mu); g_st.state = AM_OFF; pthread_mutex_unlock(&g_mu);
        return -1;
    }
    pthread_detach(th);
    return 0;
}
void addmusic_stop(void){ atomic_store(&g_run, 0); }
int  addmusic_running(void){ return atomic_load(&g_live); }
void addmusic_status(am_status_t *out){
    pthread_mutex_lock(&g_mu); *out = g_st; int64_t at = g_edit_at; pthread_mutex_unlock(&g_mu);
    out->editing = out->state == AM_ON && at && now_ms() - at < AM_EDIT_MS;
}
void addmusic_allow(int yes){ pthread_mutex_lock(&g_mu); g_st.allowed = yes && g_st.state == AM_ON; g_st.asking = 0; pthread_mutex_unlock(&g_mu); }
