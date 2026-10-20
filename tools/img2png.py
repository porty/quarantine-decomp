#!/usr/bin/env python3
"""Convert every Quarantine .IMG (IMAGEX = renamed GIF) to PNG, plus derived assets.

Usage: python3 -I tools/img2png.py <Q dir> <out dir>      (e.g. extracted/Q out/images)

Writes:
  <out>/img/<NAME>.png            every IMG with its own embedded palette (as stored)
  <out>/floortiles/<NAME>_NN.png  the 15 64x64 floor tiles the 3D renderer slices out
                                  of each *FLOOR.IMG (sub_33ce0), plus <NAME>_sheet.png
  <out>/sky/<NAME>.png            the 320x100 sky strip actually used (sub_349cb, top
                                  100 rows), rendered with that zone's in-game palette
  <out>/kemomap/KEMOMAPn.png      the 4 .ZZZ map quadrants + kemomap_full.png (640x400)
  <out>/palette_<name>.bin/.png   every distinct palette (768 bytes 8-bit RGB) + swatch
"""
import sys
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw

sys.path.insert(0, str(Path(__file__).resolve().parent))
import qimg  # noqa: E402

# zone index (word at 0x93918) -> tables at 0x86668/0x86680 (floor), 0x86698 (sky), 0x866b0 (map)
ZONES = [  # (zone suffix, floor img, sky img, map)
    ('city', 'FLOOR', 'SKY', 'CITY.MAP'),
    ('kcity', 'KFLOOR', 'KSKY', 'KCITY.MAP'),
    ('pcity', 'PFLOOR', 'PSKY', 'PCITY.MAP'),
    ('jcity', 'JFLOOR', 'JSKY', 'JCITY.MAP'),
    ('wcity', 'WFLOOR', 'WSKY', 'WCITY.MAP'),
    ('scity', 'SFLOOR', 'SKY', 'SCITY.MAP'),
]


def to_png(pixels, pal6, path):
    im = Image.fromarray(np.ascontiguousarray(pixels), 'P')
    im.putpalette(qimg.vga6_to_rgb8(pal6).reshape(-1).tolist())
    im.save(path)


def swatch(pal6, path, cell=16):
    rgb = qimg.vga6_to_rgb8(pal6)
    im = Image.new('RGB', (16 * cell, 16 * cell))
    d = ImageDraw.Draw(im)
    for i in range(256):
        x, y = (i % 16) * cell, (i // 16) * cell
        d.rectangle([x, y, x + cell - 1, y + cell - 1], fill=tuple(int(v) for v in rgb[i]))
    im.save(path)


def save_palette(pal6, out, name):
    (out / f'palette_{name}.bin').write_bytes(qimg.vga6_to_rgb8(pal6).tobytes())
    swatch(pal6, out / f'palette_{name}.png')


def main():
    qdir, out = Path(sys.argv[1]), Path(sys.argv[2])
    for sub in ('img', 'floortiles', 'sky', 'kemomap'):
        (out / sub).mkdir(parents=True, exist_ok=True)

    imgs = {}
    for f in sorted(qdir.glob('*.IMG')):
        data = f.read_bytes()
        if data[:6] != b'IMAGEX':
            print(f'{f.name}: not an IMAGEX file (MISSIL*.IMG are text mission scripts) - skipped')
            continue
        r = qimg.parse_img(data)
        imgs[f.stem] = r
        to_png(r['pixels'], r['palette6'], out / 'img' / f'{f.stem}.png')
        print(f'{f.name}: {r["width"]}x{r["height"]} lzw={r["min_code"]} lsd=0x{r["lsd_flags"]:02x} '
              f'img=0x{r["image_flags"]:02x}')

    # ---- distinct palettes ------------------------------------------------
    seen = {}
    for name, r in imgs.items():
        key = r['palette6'].tobytes()
        seen.setdefault(key, []).append(name)
    pal_index = []
    for key, names in seen.items():
        pal6 = np.frombuffer(key, np.uint8).reshape(256, 3)
        save_palette(pal6, out, names[0].lower())
        pal_index.append((names[0].lower(), names))
    # in-game palettes per zone (= the zone's floor IMG palette, loaded into 0x92dc0 by sub_2b854)
    for zone, floor, sky, _ in ZONES:
        save_palette(imgs[floor]['palette6'], out, f'ingame_{zone}')
    with open(out / 'palettes.txt', 'w') as fh:
        fh.write('# palette_<name>.bin -> IMG files sharing that exact palette\n')
        for n, names in pal_index:
            fh.write(f'{n}: {" ".join(names)}\n')
        fh.write('# in-game (sprites/walls/cab) palette per zone = floor image palette\n')
        for zone, floor, sky, mp in ZONES:
            fh.write(f'ingame_{zone}: {floor}.IMG ({mp}, sky {sky}.IMG)\n')

    # ---- floor tiles (sub_33ce0) & sky strips (sub_349cb) -------------------
    done = set()
    for zone, floor, sky, _ in ZONES:
        r = imgs[floor]
        pal = r['palette6']
        if floor not in done:
            sheet = np.zeros((3 * 66, 5 * 66), np.uint8)
            for t in range(15):
                ty, tx = divmod(t, 5)
                tile = r['pixels'][ty * 64:(ty + 1) * 64, tx * 64:(tx + 1) * 64]
                to_png(tile, pal, out / 'floortiles' / f'{floor}_{t:02d}.png')
                sheet[ty * 66 + 1:ty * 66 + 65, tx * 66 + 1:tx * 66 + 65] = tile
            to_png(sheet, pal, out / 'floortiles' / f'{floor}_sheet.png')
            done.add(floor)
        s = imgs[sky]
        to_png(s['pixels'][:100], pal, out / 'sky' / f'{sky}_{zone}.png')

    # CAB.IMG / sky are loaded with a throw-away palette buffer: in game they are
    # shown with the current in-game palette (0x92dc0). Render CAB that way too.
    for n in ('CAB', 'LDOOR35'):
        if n in imgs:
            to_png(imgs[n]['pixels'], imgs['FLOOR']['palette6'], out / 'img' / f'{n}_ingame_city.png')

    # ---- KEMOMAP*.ZZZ: 768-byte 6-bit palette + LZSS(320x200) (sub_44a30) ----
    quads = []
    for i in range(1, 5):
        p = qdir / f'KEMOMAP{i}.ZZZ'
        if not p.exists():
            continue
        d = p.read_bytes()
        pal6 = np.frombuffer(d[:0x300], np.uint8).reshape(256, 3) & 0x3F
        pix = np.frombuffer(qimg.lzss_decompress(d[0x300:0x300 + 0x1F40])[:64000],
                            np.uint8).reshape(200, 320)
        to_png(pix, pal6, out / 'kemomap' / f'KEMOMAP{i}.png')
        quads.append((pix, pal6))
    if len(quads) == 4:
        full = np.block([[quads[0][0], quads[1][0]], [quads[2][0], quads[3][0]]])
        to_png(full, quads[0][1], out / 'kemomap' / 'kemomap_full.png')
        save_palette(quads[0][1], out, 'kemomap')


if __name__ == '__main__':
    main()
