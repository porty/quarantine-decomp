#!/usr/bin/env python3
"""Convert Creative Voice (.VOC) files to WAV.

Usage: python3 -I voc2wav.py OUTDIR file1.voc [file2.voc ...]

Handles block types 1 (sound data), 2 (continuation), 3 (silence), 8/9 (extended / new
format) well enough for Quarantine (which only uses a single type-1 block, codec 0 =
8-bit unsigned PCM, mono).  Prints a one-line summary per file.
"""
import struct
import sys
import wave
from pathlib import Path


def parse_voc(data):
    if not data.startswith(b'Creative Voice File\x1a'):
        raise ValueError('not a VOC file')
    off, ver, chk = struct.unpack_from('<HHH', data, 20)
    o = off
    pcm = bytearray()
    rate = None
    channels = 1
    bits = 8
    blocks = []
    ext_rate = None
    while o < len(data):
        t = data[o]
        if t == 0:
            blocks.append(0)
            break
        ln = data[o + 1] | (data[o + 2] << 8) | (data[o + 3] << 16)
        body = data[o + 4:o + 4 + ln]
        blocks.append(t)
        if t == 1:
            tc, codec = body[0], body[1]
            if codec != 0:
                raise ValueError('unsupported codec %d' % codec)
            if ext_rate is None:
                rate = 1000000 // (256 - tc)
            else:
                rate = ext_rate
                ext_rate = None
            pcm += body[2:]
        elif t == 2:
            pcm += body
        elif t == 3:
            n, tc = struct.unpack_from('<HB', body)
            rate = rate or 1000000 // (256 - tc)
            pcm += b'\x80' * (n + 1)
        elif t == 8:
            tc, pack, mode = struct.unpack_from('<HBB', body)
            channels = mode + 1
            ext_rate = 256000000 // (channels * (65536 - tc))
        elif t == 9:
            rate, bits, channels, codec = struct.unpack_from('<IBBH', body)
            if codec not in (0, 4):
                raise ValueError('unsupported codec %d' % codec)
            pcm += body[12:]
        o += 4 + ln
    return dict(version=ver, rate=rate, channels=channels, bits=bits, pcm=bytes(pcm), blocks=blocks)


def main():
    outdir = Path(sys.argv[1])
    outdir.mkdir(parents=True, exist_ok=True)
    for fn in sys.argv[2:]:
        p = Path(fn)
        v = parse_voc(p.read_bytes())
        out = outdir / (p.stem.lower() + '.wav')
        with wave.open(str(out), 'wb') as w:
            w.setnchannels(v['channels'])
            w.setsampwidth(v['bits'] // 8)
            w.setframerate(v['rate'])
            w.writeframes(v['pcm'])
        dur = len(v['pcm']) / (v['rate'] * v['channels'] * v['bits'] // 8)
        print('%-14s ver=%x blocks=%s rate=%d ch=%d bits=%d samples=%d dur=%.2fs' % (
            p.name, v['version'], v['blocks'], v['rate'], v['channels'], v['bits'],
            len(v['pcm']), dur))


if __name__ == '__main__':
    main()
