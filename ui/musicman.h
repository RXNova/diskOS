/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
/* musicman.h - what the Music Manager page can ask about the card and the library (requests come through addmusic.c).
 *
 * Runs on the server's thread with its own database connection; the caller holds the card. Paths are relative to the card.
 * Reading:   songs?after=<id>        400 rows at a time, by SONG.ID; next = 0 at the end
 *            dir?p=<folder>&o=<n>    300 entries from the n-th, by name
 *            trash                   what can be put back
 *            playlists, playlist?id=
 * Changing:  mkdir?p=   move?p=&to=   trash/add?p=   trash/back?id=   trash/drop?id=
 *            playlist/new?name=   playlist/name?id=&name=   playlist/delete?id=
 *            playlist/add?id=&songs=1,2,3   playlist/remove?id=&row=   playlist/move?id=&row=&to=
 *
 * A move or a deletion is one database transaction with the rename inside it: the songs' rows, favourites, playlists, play
 * counts and book positions follow the file, or nothing changes. Deleting moves the file to .diskos/trash/<id>/ (the scanner
 * skips it) and its rows to DISKOS_TRASH_* tables, so putting it back restores its places too. */
#ifndef DISKOS_MUSICMAN_H
#define DISKOS_MUSICMAN_H
#include <stddef.h>
#define MM_PATH 700                                /* bytes of a path beneath the card; the scanner takes 1024 with the card's own */
enum { MM_NONE, MM_READ, MM_CHANGE };
int  musicman_kind(const char *what);              /* is there such a request, and does it change something? */
/* NULL = done, and *json (to free) holds the answer; else one word: name gone exists type busy scan cue card full failed */
const char *musicman(const char *card, const char *what, const char *query, char **json, size_t *n);
/* The picture inside an open flac or mp3 (or the file itself, if it is one): its type, place and size. NULL = none, or not a
 * plain JPEG or PNG of a sensible size */
const char *musicman_picture(int fd, long long *at, unsigned long long *size);
void musicman_end(void);                           /* closes this thread's connection */

/* shared with the uploads */
int  musicman_path_ok(const char *path);           /* an existing name from a listing, taken as it is: no "..", nothing hidden */
/* The folder that holds <card>/<path>, never through a symlink. *leaf = the last part. -1 with errno */
int  musicman_dir_of(const char *card, const char *path, int make, const char **leaf);
int  utf8_len(const unsigned char *s);             /* bytes of the character at s, 0 if it is not one */
int  musicman_folder_cover(const char *card, const char *song);   /* opens the cover next to a song, or -1 */
int  query_value(const char *q, const char *key, char *out, int cap);   /* percent-decoded; -1 = missing, malformed, too long */
#endif
