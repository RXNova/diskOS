#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Fill the emulated Disc: a small music card and the stock player's databases.

The tracks are FLAC headers only (tags, length and a generated cover, no audio); every name is invented. The UI's own
scanner reads them, as it would a real card.
"""
import colorsys
import os
import sqlite3
import struct
import sys
import zlib

ALBUMS = [  # artist, album, year, genre, hue, tracks
    ('Paper Lanterns', 'Night Ferry', 2021, 'Ambient', .60, ['Harbour Lights', 'Slow Tide', 'Deck Nine', 'Signal Lamp', 'Morning Pier']),
    ('The Velvet Static', 'Radio Garden', 2019, 'Rock', .02, ['Dial Tone', 'Copper Roses', 'Antenna Season', 'Long Wave Goodbye']),
    ('Mira Solberg', 'Glasshouse', 2023, 'Pop', .33, ['Greenhouse Effect', 'Seedling', 'Rain on the Roof', 'Ivy', 'Open Window', 'Perennial']),
    ('Kestrel Quartet', 'Four Winds', 2016, 'Jazz', .11, ['Northerly', 'Easterly', 'Southerly', 'Westerly']),
    ('Neon Atlas', 'City of Maps', 2022, 'Electronic', .83, ['Grid Reference', 'Contour Lines', 'You Are Here', 'The Legend at the Bottom of the Map That Nobody Ever Reads']),
    ('Ólafur Ærø', 'Veðurfregnir', 2018, 'Classical', .52, ['Þoka', 'Snjór', 'Sólskin']),
    ('Анна Ветрова', 'Белые ночи', 2020, 'Folk', .72, ['Нева', 'Мосты', 'Рассвет']),
    ('林小雨', '城市之光', 2024, 'Pop', .95, ['夜色', '電車', '回家的路']),
]


def png(hue, size=300):
    """A two-colour cover: a disc on a diagonal gradient."""
    top, bottom, disc = (colorsys.hsv_to_rgb(*c) for c in ((hue, .75, .85), ((hue + .12) % 1, .8, .3), (hue, .25, 1)))
    rows = bytearray()
    for y in range(size):
        rows.append(0)
        for x in range(size):
            t = (x + y) / (2 * size)
            c = disc if (x - size * .62) ** 2 + (y - size * .4) ** 2 < (size * .22) ** 2 else [a + (b - a) * t for a, b in zip(top, bottom)]
            rows += bytes(int(v * 255) for v in c)
    chunk = lambda kind, data: struct.pack('>I', len(data)) + kind + data + struct.pack('>I', zlib.crc32(kind + data))
    return (b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', size, size, 8, 2, 0, 0, 0))
            + chunk(b'IDAT', zlib.compress(bytes(rows), 6)) + chunk(b'IEND', b''))


def flac(tags, seconds, cover, size=300):
    rate, channels, bits = 44100, 2, 16
    info = struct.pack('>HH', 4096, 4096) + bytes(6)
    info += struct.pack('>Q', rate << 44 | (channels - 1) << 41 | (bits - 1) << 36 | rate * seconds) + bytes(16)
    vendor = b'diskOS emulator'
    comments = [f'{k}={v}'.encode() for k, v in tags.items()]
    text = struct.pack('<I', len(vendor)) + vendor + struct.pack('<I', len(comments))
    text += b''.join(struct.pack('<I', len(c)) + c for c in comments)
    mime = b'image/png'
    picture = struct.pack('>II', 3, len(mime)) + mime + struct.pack('>IIIIII', 0, size, size, 24, 0, len(cover)) + cover
    block = lambda kind, data, last=0: bytes([last << 7 | kind]) + len(data).to_bytes(3, 'big') + data
    return b'fLaC' + block(0, info) + block(4, text) + block(6, picture, 1) + bytes(4096)


def write_card(root):
    for artist, album, year, genre, hue, tracks in ALBUMS:
        folder = os.path.join(root, 'Music', artist, album)
        os.makedirs(folder, exist_ok=True)
        cover = png(hue)
        for n, title in enumerate(tracks, 1):
            tags = dict(TITLE=title, ARTIST=artist, ALBUMARTIST=artist, ALBUM=album, DATE=year, GENRE=genre, TRACKNUMBER=n, DISCNUMBER=1)
            with open(os.path.join(folder, f'{n:02d} {title}.flac'), 'wb') as f:
                f.write(flac(tags, 150 + (len(title) * 37 + n * 23) % 190, cover))


SONG = ('PATH TEXT, NAME TEXT, TITLE TEXT, ALBUM TEXT, ARTIST TEXT, GENRE TEXT, DISC INT, TRACK INT, IS_CUE INT, IS_ISO INT, '
        'IS_DSD INT, OFFSET BIGINT, DURATION BIGINT, NAME_CODE INT, TITLE_CODE INT, ALBUM_CODE INT, ARTIST_CODE INT, '
        'GENRE_CODE INT, ADD_TIME INT8, SAMPLE_RATE INT, BIT_PER_SAMPLE INT, CHANNELS INT, BIT_RATE INT, SONG_MIMETYPE TEXT, '
        "SONG_PRODUCTION_YEAR TEXT, IS_SELECT INT, ALBUM_ARTIST TEXT, ALBUM_ARTIST_CODE INT, IS_M3U INT DEFAULT 0, "
        "M3U_PATH TEXT DEFAULT ''")
SETTINGS = ('WORK_MODE WIFI_STATUS BT_STATUS POWER_SAVE CHARGE_PROTECT PLAY_GAP OUT_DEV ARTIST_CLASS_TYPE PLAY_MODE BT_CODEC '
            'EQ_TYPE FOLDER_JUMP LANGUAGE AUTO_TIME SCREEN_ROT KEY_SINGLE_CLICK_SLE KEY_DOUBLE_CLICK_SLE KEY_LONG_PRESS_SLE MEMORY_PLAY MAX_VOL').split()


def write_databases(folder):
    """The tables the stock player would have made, with only the columns the UI uses."""
    os.makedirs(folder, exist_ok=True)
    with sqlite3.connect(os.path.join(folder, 'song.db')) as db:
        for table, extra in (('SONG', ''), ('MY_LOVE', ''), ('CUSTOM_PLAYLIST', 'PLAYLIST_ID INT, ')):
            db.execute(f'CREATE TABLE IF NOT EXISTS {table} (ID INTEGER PRIMARY KEY AUTOINCREMENT, {extra}{SONG})')
        db.execute("CREATE TABLE IF NOT EXISTS CUSTOM_PLAYLIST_INDEX (LIST_ID INTEGER PRIMARY KEY, LIST_NAME TEXT, M3U_PATH TEXT DEFAULT '')")
        db.execute('CREATE TABLE IF NOT EXISTS MEMORY_PLAY (ID INTEGER PRIMARY KEY, MUSIC_ID INT, POSITION INT, IS_PLAYING INT)')
    with sqlite3.connect(os.path.join(folder, 'sysconfig.db')) as db:
        db.execute('CREATE TABLE IF NOT EXISTS SYSCONFIG (ID INTEGER PRIMARY KEY)')
        present = {row[1] for row in db.execute('PRAGMA table_info(SYSCONFIG)')}
        for c in SETTINGS:
            if c not in present:         # the volume keys start as volume keys (1), not track keys
                start = 120 if c == 'MAX_VOL' else int(c.startswith('KEY_'))
                db.execute(f'ALTER TABLE SYSCONFIG ADD COLUMN {c} INT DEFAULT {start}')
        db.execute('INSERT OR IGNORE INTO SYSCONFIG (ID) VALUES (1)')


if __name__ == '__main__':
    if sys.argv[1] == 'card':
        write_card(sys.argv[2])
    else:
        write_databases(sys.argv[2])
