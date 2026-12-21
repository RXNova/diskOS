#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Draws the Audio Source icon (U+F8D1) into font_icons_28.c: an arrow going into a box with a note cut out of it.

    python3 tools/gen_source_glyph.py

Run it again after font_icons_28.c is regenerated (see gen_beam_glyph.py), or to redraw the icon."""
import re
from pathlib import Path

FONT = Path(__file__).resolve().parent.parent / 'font_icons_28.c'
W, H, FINE = 36, 24, 8                      # the glyph's box, and the steps per pixel each way


def polygon(x, y, points):
    inside = False
    for (x1, y1), (x2, y2) in zip(points, points[1:] + points[:1]):
        if (y1 > y) != (y2 > y) and x < (x2 - x1) * (y - y1) / (y2 - y1) + x1:
            inside = not inside
    return inside


def box(x, y, x1, y1, x2, y2, r):
    dx, dy = max(x1 + r - x, 0, x - x2 + r), max(y1 + r - y, 0, y - y2 + r)
    return x1 <= x <= x2 and y1 <= y <= y2 and dx * dx + dy * dy <= r * r


def ellipse(x, y, cx, cy, rx, ry):
    return ((x - cx) / rx) ** 2 + ((y - cy) / ry) ** 2 <= 1


def note(x, y):
    return (ellipse(x, y, 20.2, 17.2, 2.7, 2.2) or ellipse(x, y, 28.2, 15.4, 2.7, 2.2)
            or polygon(x, y, [(21, 7), (30.9, 4.6), (30.9, 8.2), (21, 10.6)])
            or 21 <= x <= 22.9 and 7.5 <= y <= 17.2 or 29 <= x <= 30.9 and 5.5 <= y <= 15.4)


def ink(x, y):
    arrow = polygon(x, y, [(0, 10.4), (5, 10.4), (5, 6), (11.4, 12), (5, 18), (5, 13.6), (0, 13.6)])
    return arrow or box(x, y, 13, 0, 36, 24, 4) and not note(x, y)


def bitmap():
    dots = []
    for row in range(H):
        for col in range(W):
            n = sum(ink(col + (i + .5) / FINE, row + (j + .5) / FINE) for i in range(FINE) for j in range(FINE))
            dots.append(round(n * 15 / FINE ** 2))
    return [a << 4 | b for a, b in zip(dots[::2], dots[1::2])]


def main():
    text, data = FONT.read_text(), bitmap()
    lines = ',\n'.join('    ' + ', '.join(f'0x{b:x}' for b in data[i:i + 8]) for i in range(0, len(data), 8))
    mark = '    /* U+F8D1 Audio Source, tools/gen_source_glyph.py */\n'
    if mark in text:
        text = re.sub(re.escape(mark) + r'.*?\n};', lambda _: mark + lines + '\n};', text, count=1, flags=re.S)
    else:
        start = text.index('glyph_bitmap[] = {')
        end = text.index('\n};', start)
        at = len(re.findall(r'0x[0-9a-f]+', re.sub(r'/\*.*?\*/', '', text[start:end])))
        text = text[:end] + ',\n\n' + mark + lines + text[end:]
        end = text.index('\n};', text.index('glyph_dsc[] = {'))
        text = (text[:end] + f',\n    {{.bitmap_index = {at}, .adv_w = {W * 16}, .box_w = {W}, .box_h = {H}, .ofs_x = 0, .ofs_y = -2}}'
                + text[end:])
        for old, new in (('0x1fe, 0x8cc\n', '0x1fe, 0x8cc, 0x8cd\n'), ('.range_length = 2253', '.range_length = 2254'),
                         ('.list_length = 11', '.list_length = 12')):
            assert text.count(old) == 1, old
            text = text.replace(old, new)
    FONT.write_text(text)


if __name__ == '__main__':
    main()
