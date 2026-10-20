#!/usr/bin/env python3
"""Render Quarantine .KPG bay animations to PNG frames + animated GIF.

Usage: python3 -I tools/kpg2png.py <Q dir> <out dir>       (e.g. extracted/Q out/images)

Each KPG is a delta stream played over a base IMG (see notes/images.md):
    BAYS.KPG     over BAYS0001.IMG -> ends identical to BAYS0033.IMG  (sub_10df4, 0x10e4c)
    BAYR.KPG     over BAYS0033.IMG -> ends identical to BAYS0001.IMG  (0x110fb)
    BAYLINK.KPG  over BAYL0001.IMG -> ends identical to BAYL0033.IMG  (0x12d5c)
    BAYLKREV.KPG over BAYL0033.IMG -> ends identical to BAYL0001.IMG  (0x12f01)
Output: <out>/kpg/<NAME>/fNN.png (f00 = base image), <out>/kpg/<NAME>.gif
"""
import sys
from pathlib import Path

import numpy as np
from PIL import Image

sys.path.insert(0, str(Path(__file__).resolve().parent))
import qimg  # noqa: E402

ANIMS = [('BAYS', 'BAYS0001', 'BAYS0033'), ('BAYR', 'BAYS0033', 'BAYS0001'),
         ('BAYLINK', 'BAYL0001', 'BAYL0033'), ('BAYLKREV', 'BAYL0033', 'BAYL0001')]
SPEED = 15                      # ebx passed by every caller
DELAY_MS = round(1000 * (60 // SPEED) / 70)  # 60/speed vertical retraces @ 70 Hz


def main():
    qdir, out = Path(sys.argv[1]), Path(sys.argv[2]) / 'kpg'
    out.mkdir(parents=True, exist_ok=True)
    for name, base, end in ANIMS:
        b = qimg.parse_img((qdir / f'{base}.IMG').read_bytes())
        e = qimg.parse_img((qdir / f'{end}.IMG').read_bytes())
        data = (qdir / f'{name}.KPG').read_bytes()
        w0, n, streams, used = qimg.parse_kpg(data)
        frames = [b['pixels']] + qimg.kpg_frames(b['pixels'], data, pages=3)
        pal = qimg.vga6_to_rgb8(b['palette6']).reshape(-1).tolist()
        d = out / name
        d.mkdir(exist_ok=True)
        ims = []
        for i, f in enumerate(frames):
            im = Image.fromarray(f, 'P')
            im.putpalette(pal)
            im.save(d / f'f{i:02d}.png')
            ims.append(im)
        ims[0].save(out / f'{name}.gif', save_all=True, append_images=ims[1:],
                    duration=DELAY_MS, loop=0, optimize=False)
        mism = int((frames[-1] != e['pixels']).sum())
        print(f'{name}.KPG: word0={w0} nframes={n} records={len(streams)} bytes used={used}/{len(data)} '
              f'final frame vs {end}.IMG: {mism} differing pixels')


if __name__ == '__main__':
    main()
