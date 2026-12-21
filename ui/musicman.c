/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
#include "musicman.h"
#include "addmusic.h"
#include "musicdb.h"
#include "scanner.h"
#include "sdio.h"
#include "sqlite3.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <stdint.h>
#include <time.h>
#include <unistd.h>

#define SONGS 400
#define ENTRIES 300
#define ENTRIES_ALL 20000
#define DEPTH 16                                    /* folders in a path; the scanner goes 24 deep */
#define TRASH ".diskos/trash"
#define FROM ".from"                                /* in a trash folder: the path it came from */

static const char *g_card;                          /* for one request; single thread */

/* ---- text ---- */
int utf8_len(const unsigned char *s){
    int n = s[0] < 0x80 ? 1 : s[0] >= 0xC2 && s[0] <= 0xDF ? 2 : (s[0] & 0xF0) == 0xE0 ? 3 : s[0] >= 0xF0 && s[0] <= 0xF4 ? 4 : 0;
    for(int i = 1; i < n; i++) if((s[i] & 0xC0) != 0x80) return 0;
    if((s[0] == 0xE0 && s[1] < 0xA0) || (s[0] == 0xED && s[1] > 0x9F) || (s[0] == 0xF0 && s[1] < 0x90) || (s[0] == 0xF4 && s[1] > 0x8F)) return 0;
    return n;
}
static int hex(char c){ return c >= '0' && c <= '9' ? c - '0' : (c |= 32) >= 'a' && c <= 'f' ? c - 'a' + 10 : -1; }
int query_value(const char *q, const char *key, char *out, int cap){
    size_t k = strlen(key); int o = 0;
    for(; q && *q; q = strchr(q, '&'), q = q ? q + 1 : NULL){
        if(strncmp(q, key, k) || q[k] != '=') continue;
        for(q += k + 1; *q && *q != '&'; q++){
            int c = (unsigned char)*q;
            if(c == '%'){
                int a = hex(q[1]), b = a < 0 ? -1 : hex(q[2]);
                if(b < 0 || !(c = a << 4 | b)) return -1;
                q += 2;
            }
            if(o >= cap - 1) return -1;
            out[o++] = (char)c;
        }
        out[o] = 0;
        return 0;
    }
    return -1;
}
static long long query_id(const char *q, const char *key){       /* -1 = not a number */
    char b[20]; long long v = 0;
    if(query_value(q, key, b, sizeof b) || !b[0] || strlen(b) > 17) return -1;
    for(const char *s = b; *s; s++){ if(*s < '0' || *s > '9') return -1; v = v * 10 + (*s - '0'); }
    return v;
}
typedef struct { char *b; size_t n, cap; int bad; } buf;
static void put(buf *o, const char *s, size_t n){
    if(o->bad) return;
    if(o->n + n + 1 > o->cap){
        size_t cap = (o->n + n + 1) * 2; char *b = realloc(o->b, cap);
        if(!b){ o->bad = 1; return; }
        o->b = b; o->cap = cap;
    }
    memcpy(o->b + o->n, s, n); o->n += n; o->b[o->n] = 0;
}
__attribute__((format(printf, 2, 3))) static void putf(buf *o, const char *f, ...){
    char b[160]; va_list a; va_start(a, f); int n = vsnprintf(b, sizeof b, f, a); va_end(a);
    put(o, b, (size_t)n);
}
static void put_text(buf *o, const char *s){                     /* tags can hold anything: what is not a character becomes ? */
    put(o, "\"", 1);
    for(const unsigned char *p = (const unsigned char *)(s ? s : ""); *p; ){
        int n = utf8_len(p);
        if(!n){ put(o, "?", 1); p++; continue; }
        if(*p < 0x20 || *p == '"' || *p == '\\') putf(o, "\\u%04x", *p); else put(o, (const char *)p, (size_t)n);
        p += n;
    }
    put(o, "\"", 1);
}
static const char *col(sqlite3_stmt *s, int i){ const char *t = (const char *)sqlite3_column_text(s, i); return t ? t : ""; }
/* a database path as the page knows it; NULL if it is not on the card */
static const char *on_card(const char *path){
    size_t n = strlen(g_card);
    return !strncmp(path, g_card, n) && path[n] == '/' ? path + n + 1 : NULL;
}

/* ---- files ---- */
int musicman_path_ok(const char *p){
    int depth = 1;
    size_t n = strlen(p);
    if(!n || n >= MM_PATH || p[0] == '.' || p[0] == '/' || p[n-1] == '/') return 0;
    for(const unsigned char *s = (const unsigned char *)p; *s; ){
        int k = utf8_len(s);
        if(!k || *s < 0x20 || *s == 0x7F) return 0;
        if(*s == '/' && (s[1] == '.' || s[1] == '/' || ++depth > DEPTH)) return 0;
        s += k;
    }
    return 1;
}
static int dir_open(int at, const char *name, int make){
    int fd = openat(at, name, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    if(fd < 0 && errno == ENOENT && make && (!mkdirat(at, name, 0755) || errno == EEXIST))
        fd = openat(at, name, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    return fd;
}
int musicman_dir_of(const char *card, const char *path, int make, const char **leaf){
    char part[256];
    int d = open(card, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    for(const char *s; d >= 0 && (s = strchr(path, '/')); path = s + 1){
        if(s - path >= (int)sizeof part){ close(d); errno = ENAMETOOLONG; return -1; }
        snprintf(part, sizeof part, "%.*s", (int)(s - path), path);
        int in = dir_open(d, part, make), e = errno;
        close(d); d = in; errno = e;
    }
    *leaf = path;
    return d;
}
static int folder(const char *path, int make){                   /* the folder itself; "" = the card */
    const char *leaf; int d = musicman_dir_of(g_card, path, make, &leaf);
    if(d < 0 || !*leaf) return d;
    int in = dir_open(d, leaf, make), e = errno;
    close(d); errno = e;
    return in;
}
/* removes what is named, without following links. 0 = all of it is gone */
static int remove_all(int at, const char *name, int depth){
    struct stat st;
    if(!sd_io_allowed() || fstatat(at, name, &st, AT_SYMLINK_NOFOLLOW)) return -1;
    if(!S_ISDIR(st.st_mode)) return unlinkat(at, name, 0);
    int fd = depth > 32 ? -1 : openat(at, name, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC), bad = 0;
    DIR *d = fd < 0 ? NULL : fdopendir(fd);
    if(!d){ if(fd >= 0) close(fd); return -1; }
    for(int again = 1; again && !bad; ){                         /* removing while reading may skip entries: look again */
        again = 0; rewinddir(d);
        for(struct dirent *e; !bad && (e = readdir(d)); )
            if(strcmp(e->d_name, ".") && strcmp(e->d_name, "..")){ again = 1; bad = remove_all(dirfd(d), e->d_name, depth + 1); }
    }
    closedir(d);
    return bad ? -1 : unlinkat(at, name, AT_REMOVEDIR);
}

/* ---- rows that name a file ---- */
static int run(sqlite3 *d, const char *sql, const char *a, const char *b){
    sqlite3_stmt *st;
    if(sqlite3_prepare_v2(d, sql, -1, &st, NULL) != SQLITE_OK) return -1;
    if(a) sqlite3_bind_text(st, 1, a, -1, SQLITE_STATIC);
    if(b) sqlite3_bind_text(st, 2, b, -1, SQLITE_STATIC);
    int rc = sqlite3_step(st); sqlite3_finalize(st);
    return rc == SQLITE_DONE || rc == SQLITE_ROW ? 0 : -1;
}
/* the column names of a table, quoted, those also in `other` if given. Empty = no such table */
static void columns(sqlite3 *d, const char *table, const char *other, buf *o){
    char q[200]; sqlite3_stmt *st;
    if(other) snprintf(q, sizeof q, "SELECT name FROM pragma_table_info('%s') WHERE name IN (SELECT name FROM pragma_table_info('%s'));", table, other);
    else snprintf(q, sizeof q, "SELECT name FROM pragma_table_info('%s');", table);
    if(sqlite3_prepare_v2(d, q, -1, &st, NULL) != SQLITE_OK) return;
    while(sqlite3_step(st) == SQLITE_ROW){ if(o->n) put(o, ",", 1); put(o, "\"", 1); put(o, col(st, 0), strlen(col(st, 0))); put(o, "\"", 1); }
    sqlite3_finalize(st);
}
static int has(sqlite3 *d, const char *table, const char *name){
    char q[160]; sqlite3_stmt *st; int r = 0;
    snprintf(q, sizeof q, "SELECT 1 FROM pragma_table_info('%s') WHERE name='%s' COLLATE NOCASE;", table, name);
    if(sqlite3_prepare_v2(d, q, -1, &st, NULL) == SQLITE_OK) r = sqlite3_step(st) == SQLITE_ROW;
    sqlite3_finalize(st);
    return r;
}
/* ?1 or anything beneath it; '0' is the character after '/', so this can use an index */
#define UNDER(c) "(" c "=?1 OR (" c ">?1||'/' AND " c "<?1||'0'))"
static int rows_move(sqlite3 *d, const char *from, const char *to){
    static const char *const T[][2] = { { "SONG", "PATH" }, { "SONG", "M3U_PATH" }, { "MY_LOVE", "PATH" }, { "CUSTOM_PLAYLIST", "PATH" },
        { "BOOKS", "PATH" }, { "PLAY_STATS", "PATH" }, { "BOOK_PROGRESS", "BOOK_KEY" }, { "BOOK_PROGRESS", "MEMBER_PATH" },
        { "DISKOS_CUE_FILES", "PATH" }, { "LIST_SONG_0", "PATH" } };
    for(unsigned i = 0; i < sizeof T / sizeof *T; i++){
        const char *c = T[i][1]; char q[300];
        if(!has(d, T[i][0], c)) continue;
        snprintf(q, sizeof q, "UPDATE OR REPLACE %s SET %s=?2||substr(%s,length(?1)+1) WHERE " "(%s=?1 OR (%s>?1||'/' AND %s<?1||'0'));", T[i][0], c, c, c, c, c);
        if(run(d, q, from, to)) return -1;
    }
    return 0;
}
static const char *const KEPT[] = { "SONG", "BOOKS", "MY_LOVE", "CUSTOM_PLAYLIST" };
#define N_KEPT ((int)(sizeof KEPT / sizeof *KEPT))
/* put the rows aside under `id` (the play queue copy, PLAYLIST_ID<0, stays: something may be playing from it) */
static int rows_aside(sqlite3 *d, const char *path, const char *id){
    for(int i = 0; i < N_KEPT; i++){
        const char *t = KEPT[i], *only = !strcmp(t, "CUSTOM_PLAYLIST") ? " AND PLAYLIST_ID>0" : "";
        char aside[40], q[200]; buf all = {0}, both = {0}, s = {0};
        snprintf(aside, sizeof aside, "DISKOS_TRASH_%s", t);
        columns(d, t, NULL, &all);
        if(!all.n){ free(all.b); continue; }
        columns(d, t, aside, &both);
        int bad = all.bad || both.bad;
        if(!bad && (both.n != all.n)){                           /* new, or the table got more columns since */
            snprintf(q, sizeof q, "DROP TABLE IF EXISTS %s;", aside); bad = run(d, q, NULL, NULL);
            snprintf(q, sizeof q, "CREATE TABLE %s AS SELECT '' AS TRASH_ID,* FROM %s WHERE 0;", aside, t); bad = bad || run(d, q, NULL, NULL);
        }
        putf(&s, "INSERT INTO %s (TRASH_ID,", aside); if(all.b) put(&s, all.b, all.n);
        putf(&s, ") SELECT ?2,"); if(all.b) put(&s, all.b, all.n);
        putf(&s, " FROM %s WHERE " UNDER("PATH") "%s;", t, only);
        bad = bad || s.bad || run(d, s.b, path, id);
        snprintf(q, sizeof q, "DELETE FROM %s WHERE " UNDER("PATH") "%s;", t, only);
        bad = bad || run(d, q, path, NULL);
        free(all.b); free(both.b); free(s.b);
        if(bad) return -1;
    }
    return 0;
}
static int rows_drop(sqlite3 *d, const char *id){
    for(int i = 0; i < N_KEPT; i++){
        char q[100]; snprintf(q, sizeof q, "DISKOS_TRASH_%s", KEPT[i]);
        if(!has(d, q, "TRASH_ID")) continue;
        snprintf(q, sizeof q, "DELETE FROM DISKOS_TRASH_%s WHERE TRASH_ID=?1;", KEPT[i]);
        if(run(d, q, id, NULL)) return -1;
    }
    return 0;
}
static int rows_back(sqlite3 *d, const char *id){
    for(int i = 0; i < N_KEPT; i++){
        char aside[40]; buf c = {0}, s = {0};
        snprintf(aside, sizeof aside, "DISKOS_TRASH_%s", KEPT[i]);
        columns(d, KEPT[i], aside, &c);
        if(!c.n){ free(c.b); continue; }
        putf(&s, "INSERT OR IGNORE INTO %s (", KEPT[i]); put(&s, c.b, c.n); putf(&s, ") SELECT "); put(&s, c.b, c.n);
        /* a playlist deleted meanwhile stays deleted */
        putf(&s, " FROM %s WHERE TRASH_ID=?1%s;", aside, i == 3 ? " AND PLAYLIST_ID IN (SELECT ID FROM PLAYLIST_INFO)" : "");
        int bad = c.bad || s.bad || run(d, s.b, id, NULL);
        free(c.b); free(s.b);
        if(bad) return -1;
    }
    return rows_drop(d, id);
}

/* ---- changes ---- */
/* renames a/x to b/y with `rows` already done in the open transaction, and commits; or neither happens */
static const char *rename_commit(sqlite3 *d, int a, const char *x, int b, const char *y){
    struct stat st;
    int same = 0;
    if(!fstatat(b, y, &st, AT_SYMLINK_NOFOLLOW)){                /* FAT: changing only the case finds itself */
        struct stat da, db;
        same = !strcasecmp(x, y) && !fstat(a, &da) && !fstat(b, &db) && da.st_ino == db.st_ino && da.st_dev == db.st_dev && strcmp(x, y);
        struct stat old;
        if(same) same = !fstatat(a, x, &old, AT_SYMLINK_NOFOLLOW) && old.st_ino == st.st_ino;
        if(!same) return "exists";
    }
    if(renameat(a, x, b, y)) return errno == ENOENT ? "gone" : errno == ENOSPC ? "full" : "card";
    if(sqlite3_exec(d, "COMMIT;", 0, 0, 0) != SQLITE_OK){ (void)!renameat(b, y, a, x); return "busy"; }
    fsync(a); fsync(b);
    return NULL;
}
static const char *begin(sqlite3 *d){
    if(scanner_active()) return "scan";
    return sqlite3_exec(d, "BEGIN IMMEDIATE;", 0, 0, 0) == SQLITE_OK ? NULL : "busy";
}
static void undo(sqlite3 *d){ if(!sqlite3_get_autocommit(d)) sqlite3_exec(d, "ROLLBACK;", 0, 0, 0); }

static int in_cue(sqlite3 *d, const char *abs){
    sqlite3_stmt *st; int r = 0;
    if(sqlite3_prepare_v2(d, "SELECT 1 FROM SONG WHERE PATH=?1 AND IS_CUE<>0 LIMIT 1;", -1, &st, NULL) == SQLITE_OK){
        sqlite3_bind_text(st, 1, abs, -1, SQLITE_STATIC); r = sqlite3_step(st) == SQLITE_ROW;
    }
    sqlite3_finalize(st);
    return r;
}
static const char *move(sqlite3 *d, const char *from, const char *to){
    char abs[1024], dest[1024], clean[300]; const char *x, *y, *no = NULL;
    const char *leaf = strrchr(to, '/'); leaf = leaf ? leaf + 1 : to;
    if(addmusic_clean_path(leaf, clean, sizeof clean) || strcmp(clean, leaf)) return "name";
    size_t n = strlen(from);
    if(!strcmp(from, to)) return NULL;
    if(!strncmp(from, to, n) && to[n] == '/') return "name";                                /* into itself */
    int a = musicman_dir_of(g_card, from, 0, &x); if(a < 0) return "gone";
    int b = musicman_dir_of(g_card, to, 0, &y); if(b < 0){ close(a); return "gone"; }
    struct stat st;
    if(fstatat(a, x, &st, AT_SYMLINK_NOFOLLOW)) no = "gone";
    else if(!S_ISDIR(st.st_mode) && !S_ISREG(st.st_mode)) no = "type";
    else if(S_ISREG(st.st_mode)){                                                           /* the ending says what a file is */
        const char *e = strrchr(x, '.'), *f = strrchr(y, '.');
        if(!e != !f || (e && strcasecmp(e, f))) no = "type";
    }
    snprintf(abs, sizeof abs, "%s/%s", g_card, from); snprintf(dest, sizeof dest, "%s/%s", g_card, to);
    if(!no && S_ISREG(st.st_mode) && in_cue(d, abs)) no = "cue";
    if(!no) no = begin(d);
    if(!no && rows_move(d, abs, dest)) no = "failed";
    if(!no) no = rename_commit(d, a, x, b, y);
    undo(d);
    if(!no && S_ISREG(st.st_mode) && addmusic_type(x) == 2){                                /* its lyrics go along */
        char l[300], m[300]; int i = (int)(strrchr(x, '.') - x), j = (int)(strrchr(y, '.') - y);
        if(snprintf(l, sizeof l, "%.*s.lrc", i, x) < (int)sizeof l && snprintf(m, sizeof m, "%.*s.lrc", j, y) < (int)sizeof m
           && fstatat(b, m, &st, AT_SYMLINK_NOFOLLOW)) (void)!renameat(a, l, b, m);
    }
    close(a); close(b);
    return no;
}
static int id_ok(const char *s){ size_t n = strlen(s); return n > 0 && n < 20 && strspn(s, "0123456789") == n; }
static int trash_open(const char *id, char *from, const char **leaf){   /* the folder of one deletion, and where it was */
    char p[60]; snprintf(p, sizeof p, TRASH "/%s", id);
    int d = id_ok(id) ? folder(p, 0) : -1, f = d < 0 ? -1 : openat(d, FROM, O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
    ssize_t n = f < 0 ? -1 : read(f, from, MM_PATH - 1);
    if(f >= 0) close(f);
    if(n > 0){ from[n] = 0; if(musicman_path_ok(from)){ *leaf = strrchr(from, '/'); *leaf = *leaf ? *leaf + 1 : from; return d; } }
    if(d >= 0) close(d);
    return -1;
}
static const char *trash_add(sqlite3 *d, const char *path, buf *o){
    char abs[1024], id[24]; const char *x, *no = NULL; struct stat st;
    int a = musicman_dir_of(g_card, path, 0, &x); if(a < 0) return "gone";
    if(fstatat(a, x, &st, AT_SYMLINK_NOFOLLOW)){ close(a); return "gone"; }
    int bin = folder(TRASH, 1), t = -1;
    long long at = (long long)time(NULL) * 1000;
    for(int i = 0; bin >= 0 && t < 0 && i < 1000; i++, at++){
        snprintf(id, sizeof id, "%lld", at);
        if(mkdirat(bin, id, 0755)){ if(errno == EEXIST) continue; break; }
        t = openat(bin, id, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
        if(t < 0) break;
    }
    int f = t < 0 ? -1 : openat(t, FROM, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0644);
    size_t n = strlen(path);
    if(f < 0 || write(f, path, n) != (ssize_t)n || fsync(f)) no = errno == ENOSPC ? "full" : "card";
    if(f >= 0) close(f);
    snprintf(abs, sizeof abs, "%s/%s", g_card, path);
    if(!no) no = begin(d);
    if(!no && rows_aside(d, abs, id)) no = "failed";
    if(!no) no = rename_commit(d, a, x, t, x);
    undo(d);
    if(t >= 0){ if(no) unlinkat(t, FROM, 0); close(t); if(no) unlinkat(bin, id, AT_REMOVEDIR); }
    if(bin >= 0) close(bin);
    close(a);
    if(!no) putf(o, "\"%s\"", id);
    return no;
}
static void trash_forget(const char *id){                        /* an emptied folder */
    int bin = folder(TRASH, 0); if(bin < 0) return;
    remove_all(bin, id, 0); close(bin);
}
static const char *trash_back(sqlite3 *d, const char *id){
    char from[MM_PATH]; const char *leaf, *y, *no;
    int t = trash_open(id, from, &leaf); if(t < 0) return "gone";
    int b = musicman_dir_of(g_card, from, 1, &y);
    no = b < 0 ? "card" : begin(d);
    if(!no && rows_back(d, id)) no = "failed";
    if(!no) no = rename_commit(d, t, leaf, b, y);
    undo(d);
    close(t); if(b >= 0) close(b);
    if(!no) trash_forget(id);
    return no;
}
static const char *trash_drop(sqlite3 *d, const char *id){
    if(!id_ok(id)) return "gone";
    int bin = folder(TRASH, 0); if(bin < 0) return "gone";
    int bad = remove_all(bin, id, 0); close(bin);
    if(bad) return errno == ENOENT ? "gone" : "card";
    rows_drop(d, id);                                            /* rows left behind by a locked database are only a few bytes */
    return NULL;
}

/* ---- pictures ---- */
#define PICTURE_MAX (4u << 20)
static uint32_t be32(const unsigned char *b){ return (uint32_t)b[0] << 24 | (uint32_t)b[1] << 16 | (uint32_t)b[2] << 8 | b[3]; }
static uint32_t be28(const unsigned char *b){ return (b[0] & 127u) << 21 | (b[1] & 127u) << 14 | (b[2] & 127u) << 7 | (b[3] & 127u); }
static const char *picture_at(int fd, long long at, unsigned long long size, long long *a, unsigned long long *n){
    unsigned char m[8]; struct stat st;
    if(size < 16 || size > PICTURE_MAX || fstat(fd, &st) || at + (long long)size > st.st_size || pread(fd, m, 8, (off_t)at) != 8) return NULL;
    const char *type = !memcmp(m, "\xFF\xD8\xFF", 3) ? "image/jpeg" : !memcmp(m, "\x89PNG\r\n\x1a\n", 8) ? "image/png" : NULL;
    *a = at; *n = size;
    return type;
}
const char *musicman_picture(int fd, long long *at, unsigned long long *size){
    unsigned char b[600]; struct stat st;
    if(fstat(fd, &st) || pread(fd, b, 10, 0) != 10) return NULL;
    long long p = 0;
    if(!memcmp(b, "ID3", 3) && b[3] >= 3 && b[3] <= 4){
        long long end = 10 + be28(b + 6); int v4 = b[3] == 4;
        if(b[5] & 0xC0) end = 0;                                 /* unsynchronised or extended: leave it to the Disc's own reader */
        for(p = 10; p + 10 < end; ){
            if(pread(fd, b, 10, (off_t)p) != 10 || !b[0]) break;
            uint32_t n = v4 ? be28(b + 4) : be32(b + 4); int plain = !b[9];
            p += 10;
            if(!n || n > end - p) break;
            if(!memcmp(b, "APIC", 4) && plain){                  /* encoding, type\0, kind, description\0, picture */
                ssize_t got = pread(fd, b, n < sizeof b ? n : sizeof b, (off_t)p); size_t i = 1;
                if(got < 16) return NULL;
                int wide = b[0] == 1 || b[0] == 2;
                while(i < (size_t)got && b[i]) i++;
                i += 2;
                while(i + 1 < (size_t)got && (b[i] || (wide && b[i+1]))) i += wide ? 2 : 1;
                i += wide ? 2 : 1;
                return i < (size_t)got ? picture_at(fd, p + (long long)i, n - i, at, size) : NULL;
            }
            p += n;
        }
        return NULL;
    }
    if(!memcmp(b, "fLaC", 4)){
        for(p = 4; p < st.st_size && pread(fd, b, 4, (off_t)p) == 4; ){
            uint32_t n = be32(b) & 0xFFFFFF; int last = b[0] >> 7, kind = b[0] & 127;
            p += 4;
            if(kind == 6){                                       /* type, mime, description, w h depth colours, size, picture */
                unsigned char h[8]; long long q = p + 4;
                for(int i = 0; i < 2; i++){ if(pread(fd, h, 4, (off_t)q) != 4 || be32(h) > n) return NULL; q += 4 + be32(h); }
                if(pread(fd, h, 4, (off_t)q + 16) != 4 || q + 20 + be32(h) > p + n) return NULL;
                return picture_at(fd, q + 20, be32(h), at, size);
            }
            if(last) break;
            p += n;
        }
        return NULL;
    }
    return picture_at(fd, 0, (unsigned long long)st.st_size, at, size);
}
int musicman_folder_cover(const char *card, const char *song){
    static const char *const N[] = { "cover.jpg", "folder.jpg", "cover.jpeg", "folder.jpeg", "cover.png", "folder.png", "Cover.jpg", "Folder.jpg", "AlbumArt.jpg" };
    const char *leaf; int d = musicman_dir_of(card, song, 0, &leaf), fd = -1;
    for(unsigned i = 0; d >= 0 && fd < 0 && i < sizeof N / sizeof *N; i++) fd = openat(d, N[i], O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
    if(d >= 0) close(d);
    return fd;
}

/* ---- lists ---- */
static const char *songs(sqlite3 *d, const char *q, buf *o){
    sqlite3_stmt *st; long long after = query_id(q, "after"); int n = 0, rc;
    if(sqlite3_prepare_v2(d, "SELECT ID,PATH,IFNULL(TITLE,NAME),ARTIST,ALBUM,ALBUM_ARTIST,DISC,TRACK,DURATION,SONG_PRODUCTION_YEAR,"
        "(IFNULL(IS_CUE,0)<>0 OR IFNULL(IS_ISO,0)<>0) FROM SONG WHERE ID>?1 ORDER BY ID LIMIT ?2;", -1, &st, NULL) != SQLITE_OK) return "busy";
    sqlite3_bind_int64(st, 1, after < 0 ? 0 : after); sqlite3_bind_int(st, 2, SONGS);
    putf(o, "{\"songs\":[");
    for(int first = 1; (rc = sqlite3_step(st)) == SQLITE_ROW; n++){
        after = sqlite3_column_int64(st, 0);
        const char *p = on_card(col(st, 1)); if(!p) continue;
        putf(o, "%s[%lld,", first ? "" : ",", after); first = 0;
        put_text(o, p);
        for(int c = 2; c <= 5; c++){ put(o, ",", 1); put_text(o, col(st, c)); }
        int disc = sqlite3_column_int(st, 6);
        putf(o, ",%d,%d,%lld,", disc < 100 ? disc : 0, sqlite3_column_int(st, 7), (long long)sqlite3_column_int64(st, 8));
        put_text(o, col(st, 9)); putf(o, ",%d]", sqlite3_column_int(st, 10));
    }
    sqlite3_finalize(st);
    putf(o, "],\"next\":%lld}", n == SONGS ? after : 0);
    return rc == SQLITE_DONE ? NULL : "busy";
}
static int by_name(const void *a, const void *b){
    const char *x = *(char *const *)a, *y = *(char *const *)b; int r = strcasecmp(x, y);
    return r ? r : strcmp(x, y);
}
static const char *dir(const char *path, const char *q, buf *o){
    long long from = query_id(q, "o"); if(from < 0) from = 0;
    int fd = folder(path, 0); DIR *d = fd < 0 ? NULL : fdopendir(fd);
    if(!d){ if(fd >= 0) close(fd); return "gone"; }
    char **name = NULL; int n = 0, cap = 0, bad = 0;
    for(struct dirent *e; (e = readdir(d)) && n < ENTRIES_ALL; ){
        if(e->d_name[0] == '.' || !musicman_path_ok(e->d_name)) continue;
        if(n == cap){ char **m = realloc(name, (size_t)(cap = cap ? cap * 2 : 64) * sizeof *m); if(!m){ bad = 1; break; } name = m; }
        if(!(name[n] = strdup(e->d_name))){ bad = 1; break; }
        n++;
    }
    if(n) qsort(name, (size_t)n, sizeof *name, by_name);
    putf(o, "{\"total\":%d,\"files\":[", n);
    for(int i = (int)(from < n ? from : n), k = 0, first = 1; i < n && k < ENTRIES; i++, k++){       /* kind: 0 folder, 1 with songs, 2 song, 3 other */
        struct stat st;
        if(fstatat(dirfd(d), name[i], &st, AT_SYMLINK_NOFOLLOW) || !(S_ISDIR(st.st_mode) || S_ISREG(st.st_mode))) continue;
        int type = addmusic_type(name[i]);
        putf(o, "%s[%d,", first ? "" : ",", S_ISDIR(st.st_mode) ? 0 : type ? type : 3); first = 0;
        put_text(o, name[i]); putf(o, ",%lld]", S_ISDIR(st.st_mode) ? 0 : (long long)st.st_size);
    }
    putf(o, "],\"next\":%lld}", from + ENTRIES < n ? from + ENTRIES : 0);
    for(int i = 0; i < n; i++) free(name[i]);
    free(name); closedir(d);
    return bad ? "failed" : NULL;
}
static const char *trash_list(buf *o){
    int fd = folder(TRASH, 0); DIR *d = fd < 0 ? NULL : fdopendir(fd); int n = 0;
    if(!d && fd >= 0) close(fd);
    putf(o, "[");
    for(struct dirent *e; d && (e = readdir(d)) && n < ENTRIES_ALL; ){
        char from[MM_PATH]; const char *leaf; struct stat st;
        int t = trash_open(e->d_name, from, &leaf); if(t < 0) continue;
        if(!fstatat(t, leaf, &st, AT_SYMLINK_NOFOLLOW)){
            putf(o, "%s[\"%s\",", n++ ? "," : "", e->d_name); put_text(o, from);
            putf(o, ",%d,%lld]", S_ISDIR(st.st_mode) ? 0 : 1, S_ISDIR(st.st_mode) ? 0 : (long long)st.st_size);
        }
        close(t);
    }
    putf(o, "]");
    if(d) closedir(d);
    return NULL;
}
#define SHOWN "substr(p.NAME,1,1)<>char(1)"                      /* a leading 0x01 = diskOS's own */
static const char *playlists(sqlite3 *d, buf *o){
    sqlite3_stmt *st; int n = 0, rc = SQLITE_DONE;
    mdb_playlist_sync_registry();                                /* a failure only means what FiiO's player added shows later */
    putf(o, "[");
    if(sqlite3_prepare_v2(d, "SELECT p.ID,p.NAME,COUNT(m.PLAYLIST_ID),IFNULL(SUM(m.DURATION),0) FROM PLAYLIST_INFO p LEFT JOIN CUSTOM_PLAYLIST m "
        "ON m.PLAYLIST_ID=p.ID WHERE " SHOWN " GROUP BY p.ID ORDER BY p.ADD_TIME,p.ID;", -1, &st, NULL) == SQLITE_OK)      /* no table yet: none */
        while((rc = sqlite3_step(st)) == SQLITE_ROW){
            putf(o, "%s[%lld,", n++ ? "," : "", (long long)sqlite3_column_int64(st, 0)); put_text(o, col(st, 1));
            putf(o, ",%d,%lld]", sqlite3_column_int(st, 2), (long long)sqlite3_column_int64(st, 3));
        }
    sqlite3_finalize(st);
    putf(o, "]");
    return rc == SQLITE_DONE ? NULL : "busy";
}
static int playlist_there(sqlite3 *d, long long id){
    char q[120]; sqlite3_stmt *st; int r = 0;
    snprintf(q, sizeof q, "SELECT 1 FROM PLAYLIST_INFO p WHERE p.ID=%lld AND " SHOWN ";", id);
    if(id > 0 && id <= 0x7fffffff && sqlite3_prepare_v2(d, q, -1, &st, NULL) == SQLITE_OK){ r = sqlite3_step(st) == SQLITE_ROW; sqlite3_finalize(st); }
    return r;
}
static const char *playlist(sqlite3 *d, long long id, buf *o){
    sqlite3_stmt *st; int n = 0, rc;
    if(sqlite3_prepare_v2(d, "SELECT ID,PATH,IFNULL(TITLE,NAME),ARTIST,DURATION FROM CUSTOM_PLAYLIST WHERE PLAYLIST_ID=?1 ORDER BY ID;", -1, &st, NULL) != SQLITE_OK) return "busy";
    sqlite3_bind_int64(st, 1, id);
    putf(o, "[");
    while((rc = sqlite3_step(st)) == SQLITE_ROW){
        const char *p = on_card(col(st, 1));
        putf(o, "%s[%lld,", n++ ? "," : "", (long long)sqlite3_column_int64(st, 0)); put_text(o, p ? p : "");
        put(o, ",", 1); put_text(o, col(st, 2)); put(o, ",", 1); put_text(o, col(st, 3)); putf(o, ",%lld]", (long long)sqlite3_column_int64(st, 4));
    }
    sqlite3_finalize(st);
    putf(o, "]");
    return rc == SQLITE_DONE ? NULL : "busy";
}
static const char *playlist_name(sqlite3 *d, const char *q, long long self, char *out){       /* usable, and not another's */
    if(query_value(q, "name", out, MDB_STR) || !out[0] || out[0] == ' ' || out[strlen(out)-1] == ' ') return "name";
    for(const unsigned char *s = (const unsigned char *)out; *s; ){ int k = utf8_len(s); if(!k || *s < 0x20 || *s == 0x7F) return "name"; s += k; }
    sqlite3_stmt *st; int there = 0;
    if(sqlite3_prepare_v2(d, "SELECT 1 FROM PLAYLIST_INFO WHERE NAME=?1 COLLATE NOCASE AND ID<>?2;", -1, &st, NULL) == SQLITE_OK){
        sqlite3_bind_text(st, 1, out, -1, SQLITE_STATIC); sqlite3_bind_int64(st, 2, self); there = sqlite3_step(st) == SQLITE_ROW;
    }
    sqlite3_finalize(st);
    return there ? "exists" : NULL;
}
static const char *playlist_change(sqlite3 *d, const char *what, const char *q, buf *o){
    char name[MDB_STR]; const char *no;
    long long id = query_id(q, "id"), row = query_id(q, "row"), to = query_id(q, "to");
    if(scanner_active()) return "scan";
    if(!strcmp(what, "new")){
        if((no = playlist_name(d, q, 0, name))) return no;
        long made = mdb_playlist_create(name);
        if(made > 0) putf(o, "%ld", made);
        return made > 0 ? NULL : "busy";
    }
    if(!playlist_there(d, id)) return "gone";
    if(!strcmp(what, "name")){
        if((no = playlist_name(d, q, id, name))) return no;
        return mdb_playlist_rename((long)id, name) ? NULL : "busy";
    }
    if(!strcmp(what, "delete")) return mdb_playlist_delete((long)id) ? NULL : "busy";
    if(!strcmp(what, "remove")) return row > 0 && mdb_playlist_remove_occurrence((long)id, row) ? NULL : "gone";
    if(!strcmp(what, "move")) return row > 0 && to >= 0 && to < 1000000 && mdb_playlist_move_occurrence((long)id, row, (int)to) ? NULL : "gone";
    char list[1200]; int ids[100], n = 0;                        /* add */
    if(query_value(q, "songs", list, sizeof list)) return "name";
    for(char *s = strtok(list, ","); s && n < 100; s = strtok(NULL, ",")) if((ids[n] = atoi(s)) > 0) n++;
    int added = mdb_playlist_add_ids((long)id, ids, n);
    if(added >= 0) putf(o, "%d", added);
    return added >= 0 ? NULL : "busy";
}

static const char *const READS[] = { "songs", "dir", "trash", "playlists", "playlist" };
static const char *const CHANGES[] = { "mkdir", "move", "trash/add", "trash/back", "trash/drop",
    "playlist/new", "playlist/name", "playlist/delete", "playlist/add", "playlist/remove", "playlist/move" };
int musicman_kind(const char *what){
    for(unsigned i = 0; i < sizeof READS / sizeof *READS; i++) if(!strcmp(what, READS[i])) return MM_READ;
    for(unsigned i = 0; i < sizeof CHANGES / sizeof *CHANGES; i++) if(!strcmp(what, CHANGES[i])) return MM_CHANGE;
    return MM_NONE;
}
const char *musicman(const char *card, const char *what, const char *q, char **json, size_t *n){
    char path[MM_PATH] = "", to[MM_PATH], id[24]; const char *no; buf o = {0};
    sqlite3 *d = mdb_thread_begin();
    g_card = card; *json = NULL; *n = 0;
    if(!d) return "busy";
    int named = !query_value(q, "p", path, sizeof path) && musicman_path_ok(path);
    if(!strcmp(what, "songs")) no = songs(d, q, &o);
    else if(!strcmp(what, "dir")) no = named || !path[0] ? dir(path, q, &o) : "name";
    else if(!strcmp(what, "trash")) no = trash_list(&o);
    else if(!strcmp(what, "playlists")) no = playlists(d, &o);
    else if(!strcmp(what, "playlist")){ long long i = query_id(q, "id"); no = playlist_there(d, i) ? playlist(d, i, &o) : "gone"; }
    else if(!strncmp(what, "playlist/", 9)) no = playlist_change(d, what + 9, q, &o);
    else if(!strcmp(what, "trash/back") || !strcmp(what, "trash/drop"))
        no = query_value(q, "id", id, sizeof id) ? "gone" : what[6] == 'b' ? trash_back(d, id) : trash_drop(d, id);
    else if(!named) no = "name";
    else if(!strcmp(what, "trash/add")) no = trash_add(d, path, &o);
    else if(!strcmp(what, "move")) no = query_value(q, "to", to, sizeof to) || !musicman_path_ok(to) ? "name" : move(d, path, to);
    else {                                                       /* mkdir */
        const char *leaf; char clean[300]; int at = musicman_dir_of(card, path, 0, &leaf);
        no = at < 0 ? "gone" : addmusic_clean_path(leaf, clean, sizeof clean) || strcmp(clean, leaf) ? "name"
           : mkdirat(at, leaf, 0755) ? (errno == EEXIST ? "exists" : errno == ENOSPC ? "full" : "card") : NULL;
        if(at >= 0) close(at);
    }
    if(!no && !o.n) putf(&o, "1");
    if(no || o.bad){ free(o.b); return no ? no : "failed"; }
    *json = o.b; *n = o.n;
    return NULL;
}
void musicman_end(void){ mdb_thread_end(); }
