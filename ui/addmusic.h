/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
/* addmusic.h - the Music Manager's server: a browser on the same Wi-Fi adds music and looks after what is on the card
 * (Settings > Library > Music Manager).
 *
 * A small HTTP server on one address, running only while it is asked to. One thread, a few clients, one upload at a
 * time. Requests:
 *   GET  /                                     the page (addmusic_page.h)
 *   POST /login       X-Code: 123456           the session token, for the code the Disc shows
 *   GET  /check?p=<path>&s=<size>              may this file be sent? (the PUT asks again)
 *   PUT  /file?p=<path>&i=&n=&b=&t=            the file itself; i of n files, b of t bytes sent before this one
 *                                              both: &d=<folder>, relative to the card, instead of Music
 *   POST /done                                 the page has nothing more to send
 *   GET  /api/state                            space, permission, whether a scan runs, a number that grows with files added or moved
 *   GET  /api/cover?p=<song>                   the 148 px cover the Disc has made, or 404
 *   POST /api/ticket?p=<file>                  GET /get/<ticket> then downloads it, once
 *   POST /api/allow                            "yes", or "ask": the Disc now asks its owner
 *   GET or POST /api/...                       lists and changes, see musicman.h
 * All but /, /login and /get need X-Token. Refusals are one word (see the page). Plain HTTP: for a network you trust.
 *
 * Adding, reading and downloading need the code. Every other change also needs a tap on the Disc, for as long as this run
 * lasts. An upload never replaces a file: it arrives in .diskos/addmusic.part, which the scanner ignores, and gets its name
 * once every byte is on the card. Every card handle holds an sd_io lease and a card-writer
 * slot; both are let go as soon as the card is wanted elsewhere (USB storage, Restart). */
#ifndef DISKOS_ADDMUSIC_H
#define DISKOS_ADDMUSIC_H
#include <stdint.h>

typedef enum {
    AM_OFF,              /* not running */
    AM_ON,               /* waiting for files */
    AM_ENDED_IDLE,       /* stopped: nothing happened for AM_IDLE_MS */
    AM_ENDED_CODES,      /* stopped: too many wrong codes */
    AM_ENDED_NET         /* stopped: the address went away */
} am_state_t;

typedef struct {
    am_state_t state;
    int  port;
    char code[8];        /* the six digits to show */
    int  joined;         /* a browser has entered the code */
    int  receiving;      /* a file is arriving now */
    int  busy;           /* a batch is under way (also between its files) */
    int  index, count;   /* the file arriving, from 1, and the batch size */
    int  percent;        /* of the batch, by bytes */
    unsigned rate;       /* bytes per second, over the last seconds */
    char name[96];       /* its file name, shortened to whole characters */
    int  added;          /* songs added since start */
    int  failed;         /* files that could not be written since start */
    int  asking;         /* the page wants to change things: ask the owner */
    int  allowed;        /* ... who has agreed */
    int  editing;        /* such changes are being made: wait with the scan */
    unsigned edits;      /* counts the changes a scan should follow */
    unsigned changes;    /* counts every file added, also covers and lyrics: the library wants a scan */
} am_status_t;

int  addmusic_start(const char *ipv4, const char *card);   /* 0 started; -1 refused (still stopping, no port, no randomness) */
void addmusic_stop(void);                                  /* returns at once; the thread closes everything by itself */
int  addmusic_running(void);                               /* until the thread has let go of the card and the port */
void addmusic_status(am_status_t *out);
void addmusic_allow(int yes);                              /* the owner's answer */

/* The path a file gets beneath Music: each part cleaned of what FAT cannot store. 0 ok, -1 = not a usable path */
int  addmusic_clean_path(const char *in, char *out, int cap);
int  addmusic_type(const char *name);                      /* 2 = a song, 1 = goes with songs (cover, lyrics, cue), 0 = refused */
#endif
