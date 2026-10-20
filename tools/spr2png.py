#!/usr/bin/env python3
"""Decode Quarantine (1994) .SPR sprite banks to PNG contact sheets.

SPR file format (all 366 files + GUN1.NEW share it, see notes/sprites.md):
    u8   n                      number of frames
    n x {u8 w; u8 h}            frame sizes
    pixel data                  frames back to back, w*h bytes each, no padding
Pixel order is one of:
    linear  - row-major (y*w + x).  Loaded by sub_32e38/sub_3305c which transpose
              each frame to column-major for the raycaster's scaled column drawer.
    planar  - VGA Mode-X plane order: 4 blocks (plane p = columns p, p+4, ...),
              each block h rows of w/4 bytes.  Loaded raw by sub_32c10/sub_32d2c and
              blitted with the Mode-X blitters at 0x232cc..0x23767.
Colour 0 is transparent in all drawers that honour transparency.

Usage: spr2png.py [SRC_DIR] [OUT_DIR] [--only NAME ...]
"""
import argparse
import csv
import re
import struct
import sys
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw, ImageFont

ROOT = Path('/home/rob/code/games/quarantine')

# --- pixel order, derived from which loader/blitter the game uses (see notes) ---
PLANAR_RE = re.compile(
    r'^(UZISPR2|WHEELSPR|CABFONT|FONT2|WAYP2|RADAR2|CWICON\d|INAMES|RICONS|'
    r'BFONT\d|EFONT1|OPTIONC|BODA\d+|SAVEFONT|ASKFONT|COPYFONT|MAPICONS|'
    r'MONI\d+|PACK\d+|WRADAR\d+|OW[1-5]\d)\.SPR$')

# --- palette (IMG file whose 768-byte palette is in effect when drawn) ---
PALETTE_RULES = [
    (r'^(WALL\d+|OBJECTS)\.SPR$', 'FLOOR.IMG'),
    (r'^K(WALL\d*|OBJECTS)\.SPR$', 'KFLOOR.IMG'),
    (r'^P(WALL\d+|OBJECT\d)\.SPR$', 'PFLOOR.IMG'),
    (r'^J(WALL\d+|OBJECTS)\.SPR$', 'JFLOOR.IMG'),
    (r'^W(WALL\d+|OBJECTS)\.SPR$', 'WFLOOR.IMG'),
    (r'^S(WALL\d+|OBJECTS)\.SPR$', 'SFLOOR.IMG'),
    (r'^(CWICON\d|INAMES|RICONS|BFONT\d|BODA\d+)\.SPR$', 'WEAPKING.IMG'),
    (r'^EFONT1\.SPR$', 'BAYL0001.IMG'),
    (r'^OPTIONC\.SPR$', 'OPTION.IMG'),
    (r'^(SAVEFONT|ASKFONT)\.SPR$', 'SAVESCR.IMG'),
    (r'^COPYFONT\.SPR$', 'COPY.IMG'),
]
DEFAULT_PALETTE = 'FLOOR.IMG'   # in-game palette (level 0 floor image -> 0x92dc0)

BG = (40, 0, 48)          # sheet background / transparent colour 0
CELL_BG = (72, 16, 84)
LABEL = (255, 255, 160)


def parse_spr(data):
    n = data[0]
    dims = [(data[1 + 2 * i], data[2 + 2 * i]) for i in range(n)]
    off = 1 + 2 * n
    frames = []
    for w, h in dims:
        frames.append((w, h, np.frombuffer(data, np.uint8, w * h, off)))
        off += w * h
    if off != len(data):
        raise ValueError(f'size mismatch: parsed {off} bytes, file has {len(data)}')
    return frames


def frame_to_2d(w, h, px, order):
    if w == 0 or h == 0:
        return np.zeros((h, w), np.uint8)
    if order == 'planar' and w % 4 == 0:
        q = w // 4
        img = np.zeros((h, w), np.uint8)
        for p in range(4):
            img[:, p::4] = px[p * h * q:(p + 1) * h * q].reshape(h, q)
        return img
    return px.reshape(h, w)


def load_palette(src, name):
    """768-byte palette of an IMG (GIF-like) file at offset 0x0D (see notes/images.md).
    The game keeps component>>2 (6-bit DAC); expand back to 8 bits."""
    b = (src / name).read_bytes()
    assert b[:6] == b'IMAGEX', name
    v6 = np.frombuffer(b, np.uint8, 768, 0x0D).reshape(256, 3) >> 2
    return ((v6 << 2) | (v6 >> 4)).astype(np.uint8)


WALL_SETS = {'': 0, 'K': 1, 'P': 2, 'J': 3, 'W': 4, 'S': 5}   # level -> TEXTURE%d.DAT


def wall_flags(src, name):
    """Per-frame flag digits from TEXTUREn.DAT (row = wall file 1..15, col = frame).
    bit0 transparent (colour 0 skipped), bit1 double sided, bit2 animated."""
    m = re.match(r'^([KPJWS]?)WALL(\d+)\.SPR$', name)
    if not m or m.group(1) + 'WALL' + m.group(2) in ('KWALL0',):
        return None
    t = src / f'TEXTURE{WALL_SETS[m.group(1)]}.DAT'
    rows = t.read_text('latin1').splitlines()
    row = int(m.group(2)) - 1
    if row >= 15 or len(rows) <= row:
        return None
    return [int(c) & 7 if c.isdigit() else 0 for c in rows[row][:12]]


def pick(name, rules, default):
    for rx, val in rules:
        if re.match(rx, name):
            return val
    return default


def contact_sheet(frames2d, pal, title, scale, opaque=None):
    font = ImageFont.load_default()
    pad, lab_h = 4, 12
    cells = []
    for i, img in enumerate(frames2d):
        h, w = img.shape
        cw = max(w * scale, 56)
        ch = h * scale + lab_h
        cells.append((cw, ch))
    max_w = 1600
    # simple row packing
    rows, row, x = [], [], pad
    for i, (cw, ch) in enumerate(cells):
        if row and x + cw + pad > max_w:
            rows.append(row)
            row, x = [], pad
        row.append(i)
        x += cw + pad
    if row:
        rows.append(row)
    sheet_w = max(pad + sum(cells[i][0] + pad for i in r) for r in rows)
    sheet_w = max(sheet_w, 8 * len(title) + 8)
    row_h = [max(cells[i][1] for i in r) for r in rows]
    sheet_h = 16 + sum(h + pad for h in row_h) + pad
    sheet = Image.new('RGB', (sheet_w, sheet_h), BG)
    d = ImageDraw.Draw(sheet)
    d.text((4, 2), title, fill=(255, 255, 255), font=font)
    rgb_pal = pal.copy()
    rgb_pal[0] = CELL_BG
    y = 16
    for r, rh in zip(rows, row_h):
        x = pad
        for i in r:
            img = frames2d[i]
            h, w = img.shape
            tag = ''
            if opaque is not None:
                tag = ' T' if not opaque[i] else ''
            d.text((x, y), f'{i}:{w}x{h}{tag}', fill=LABEL, font=font)
            if w and h:
                rgb = rgb_pal[img]
                if opaque is not None and opaque[i]:
                    rgb[img == 0] = pal[0]   # opaque texture: colour 0 drawn normally
                im = Image.fromarray(rgb, 'RGB').resize((w * scale, h * scale), Image.NEAREST)
                sheet.paste(im, (x, y + lab_h))
            x += cells[i][0] + pad
        y += rh + pad
    return sheet


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('src', nargs='?', default=str(ROOT / 'extracted/Q'))
    ap.add_argument('out', nargs='?', default=str(ROOT / 'out/sprites'))
    ap.add_argument('--only', nargs='*')
    ap.add_argument('--palette', help='force this IMG file as palette')
    ap.add_argument('--scale', type=int, default=2)
    a = ap.parse_args()
    src, out = Path(a.src), Path(a.out)
    out.mkdir(parents=True, exist_ok=True)
    files = sorted(p for p in src.iterdir()
                   if p.suffix.upper() == '.SPR' or p.name.upper() == 'GUN1.NEW')
    if a.only:
        want = {s.upper() for s in a.only}
        files = [p for p in files if p.name.upper() in want or p.stem.upper() in want]
    pal_cache = {}
    index = []
    for p in files:
        name = p.name.upper()
        frames = parse_spr(p.read_bytes())
        order = 'planar' if PLANAR_RE.match(name) else 'linear'
        palname = a.palette or pick(name, PALETTE_RULES, DEFAULT_PALETTE)
        if palname not in pal_cache:
            pal_cache[palname] = load_palette(src, palname)
        imgs = [frame_to_2d(w, h, px, order) for w, h, px in frames]
        title = f'{name}  frames={len(frames)}  order={order}  palette={palname}'
        flags = wall_flags(src, name)
        opaque = None
        if flags is not None:
            opaque = [not (flags[i] & 1) if i < len(flags) else True for i in range(len(imgs))]
            title += '  (T = transparent texture: colour 0 not drawn)'
        sheet = contact_sheet(imgs, pal_cache[palname], title, a.scale, opaque)
        sheet.save(out / (p.stem.upper() + ('_NEW' if p.suffix.upper() == '.NEW' else '') + '.png'))
        index.append((name, len(frames), order, palname,
                      ' '.join(f'{w}x{h}' for w, h, _ in frames)))
    if not a.only:
        with open(out / 'index.csv', 'w', newline='') as f:
            wr = csv.writer(f)
            wr.writerow(['file', 'frames', 'pixel_order', 'palette', 'sizes'])
            wr.writerows(index)
    print(f'wrote {len(index)} sheets to {out}')


if __name__ == '__main__':
    sys.exit(main())
