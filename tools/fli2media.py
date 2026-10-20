#!/usr/bin/env python3
"""Convert Quarantine .FLI files (standard Autodesk FLI, magic 0xAF11) to MP4 + sample PNGs.

Usage: python3 -I tools/fli2media.py <Q dir> <out dir>
Prints header + chunk-type statistics, then uses ffmpeg (flic decoder) for the video.
"""
import struct
import subprocess
import sys
from collections import Counter
from pathlib import Path

CHUNK_NAMES = {11: 'FLI_COLOR', 12: 'FLI_LC', 13: 'FLI_BLACK', 15: 'FLI_BRUN', 16: 'FLI_COPY',
               4: 'FLC_COLOR256', 7: 'FLC_SS2', 18: 'PSTAMP'}


def stats(path):
    d = path.read_bytes()
    size, magic, frames, w, h, depth, flags, speed = struct.unpack_from('<IHHHHHHH', d, 0)
    pos = 128
    chunks = Counter()
    nfr = 0
    while pos + 16 <= len(d):
        fsize, fmagic, nchunks = struct.unpack_from('<IHH', d, pos)
        if fmagic != 0xF1FA or fsize < 16:
            break
        nfr += 1
        cp = pos + 16
        for _ in range(nchunks):
            csize, ctype = struct.unpack_from('<IH', d, cp)
            chunks[CHUNK_NAMES.get(ctype, str(ctype))] += 1
            cp += csize
        pos += fsize
    return dict(file_size=len(d), hdr_size=size, magic=hex(magic), frames=frames, width=w, height=h,
                depth=depth, flags=flags, speed_jiffies=speed, fps=70 / speed if speed else None,
                frame_records=nfr, chunks=dict(chunks))


def main():
    qdir, out = Path(sys.argv[1]), Path(sys.argv[2])
    out.mkdir(parents=True, exist_ok=True)
    for name in ('INTRO', 'TITLE', 'END'):
        src = qdir / f'{name}.FLI'
        st = stats(src)
        print(name, st)
        subprocess.run(['ffmpeg', '-v', 'error', '-y', '-i', str(src), '-vf',
                        'scale=640:400:flags=neighbor', '-c:v', 'libx264', '-pix_fmt', 'yuv420p',
                        '-crf', '18', str(out / f'{name.lower()}.mp4')], check=True)
        n = st['frames']
        picks = sorted({0, n // 4, n // 2, 3 * n // 4, n - 1})
        for i in picks:
            subprocess.run(['ffmpeg', '-v', 'error', '-y', '-i', str(src), '-vf',
                            f'select=eq(n\\,{i})', '-frames:v', '1',
                            str(out / f'{name.lower()}_f{i:03d}.png')], check=True)


if __name__ == '__main__':
    main()
