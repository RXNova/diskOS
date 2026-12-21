#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""The emulator's screen and finger: serves the framebuffer to a browser page and sends its touches
and button presses to the UI and the player."""
import json
import mmap
import os
import socket
import struct
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

EMU = '/run/emu'
SIZE = 360
BYTES = SIZE * SIZE * 4
PAGE = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'index.html')
PHOTO = os.path.join(os.path.dirname(PAGE), 'disc.jpg')      # your own picture of the Disc's front, optional
EV_SYN, EV_KEY, EV_ABS, BTN_TOUCH = 0, 1, 3, 0x14a

# the codes of the Disc's x2000_key device; a held volume key has its own
BUTTONS = {'play': 250, 'power': 265, 'off': 264, 'up': 251, 'down': 252, 'up held': 263, 'down held': 262}
readers, lock = {'touch': [], 'buttons': []}, threading.Lock()   # one connection per open of the device


def accept(name):
    path = f'{EMU}/{name}.sock'
    if os.path.exists(path):
        os.unlink(path)
    listener = socket.socket(socket.AF_UNIX)
    listener.bind(path)
    listener.listen()
    while True:
        connection, _ = listener.accept()
        connection.setblocking(False)
        with lock:
            readers[name].append(connection)


def send(name, data):
    with lock:
        for connection in readers[name][:]:
            try:
                connection.sendall(data)
            except OSError:              # the UI closed it (a theme change restarts the UI)
                connection.close()
                readers[name].remove(connection)


def press(name, value):
    """value: 1 pressed, 0 released."""
    if os.path.exists(EMU + '/off'):
        if name == 'power' and value == 1:
            os.unlink(EMU + '/off')      # entry.sh starts the Disc
        return
    now = time.time()
    events = ((EV_KEY, BUTTONS[name], value), (EV_SYN, 0, 0))
    # the UI reads the Disc's 32-bit events; the player is built for this computer
    send('buttons', b''.join(struct.pack('=IIHHi', int(now), 0, *e) for e in events))
    try:
        keys = os.open(EMU + '/keys', os.O_WRONLY | os.O_NONBLOCK)
    except OSError:                      # the player is not running yet
        return
    os.write(keys, b''.join(struct.pack('@llHHi', int(now), 0, *e) for e in events))
    os.close(keys)


def touch(x, y, down):
    """The panel is mounted upside down, so its coordinates run the other way."""
    x, y = (SIZE - 1 - min(max(int(v), 0), SIZE - 1) for v in (x, y))
    events = ((EV_ABS, 0, x), (EV_ABS, 1, y), (EV_KEY, BTN_TOUCH, int(bool(down))), (EV_SYN, 0, 0))
    now = time.time()
    send('touch', b''.join(struct.pack('@llHHi', int(now), int(now % 1 * 1e6), *e) for e in events))


def state():
    """off: no power. asleep: by the power button, which also wakes it. dark: by the UI's Screen Off, a touch wakes it."""
    def read(name):
        try:
            with open(f'{EMU}/sys/class/backlight/backlight/{name}') as f:
                return int(f.read())
        except (OSError, ValueError):    # caught in the middle of a write
            return None
    if os.path.exists(EMU + '/off'):
        return 'off'
    if read('brightness') == 0:
        return 'asleep'
    return 'dark' if read('bl_power') else 'on'


class Handler(BaseHTTPRequestHandler):
    protocol_version = 'HTTP/1.1'

    def reply(self, body, kind, code=200, **headers):
        self.send_response(code)
        self.send_header('Content-Type', kind)
        self.send_header('Content-Length', str(len(body)))
        self.send_header('Cache-Control', 'no-store')
        for name, value in headers.items():
            self.send_header(name.replace('_', '-'), str(value))
        self.end_headers()
        self.wfile.write(body)

    def do_GET(self):
        if self.path == '/':
            with open(PAGE, 'rb') as f:
                return self.reply(f.read(), 'text/html; charset=utf-8')
        if self.path == '/disc.jpg' and os.path.exists(PHOTO):
            with open(PHOTO, 'rb') as f:
                return self.reply(f.read(), 'image/jpeg')
        if self.path.startswith('/frame'):
            # wait up to a second for the picture to differ from the one this page has
            seen, frame = self.path.partition('?')[2], b''
            for _ in range(60):
                frame = screen[:]
                now = state()
                key = f'{hash(frame):x}.{now}'
                if key != seen:
                    break
                time.sleep(1 / 60)
            return self.reply(frame, 'application/octet-stream', X_Key=key, X_State=now)
        self.reply(b'', 'text/plain', 404)

    def do_POST(self):
        body = self.rfile.read(int(self.headers.get('Content-Length', 0)))
        if self.path == '/touch' and self.headers.get('Content-Type') == 'application/json':
            for x, y, down in json.loads(body):
                touch(x, y, down)
            return self.reply(b'', 'text/plain')
        if self.path == '/button' and self.headers.get('Content-Type') == 'application/json':
            name, value = json.loads(body)
            if name in BUTTONS and value in (0, 1):
                press(name, value)
                return self.reply(b'', 'text/plain')
        self.reply(b'', 'text/plain', 404)

    def log_message(self, *args):
        pass


with open(EMU + '/fb', 'r+b') as fb:
    screen = mmap.mmap(fb.fileno(), BYTES, access=mmap.ACCESS_READ)
for device in readers:
    threading.Thread(target=accept, args=(device,), daemon=True).start()
ThreadingHTTPServer(('0.0.0.0', 7070), Handler).serve_forever()
