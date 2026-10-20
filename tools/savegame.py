#!/usr/bin/env python3
"""Quarantine SAVEn.GAM layout dumper / parser.

Usage:
  python3 -I savegame.py out/le                 # print the save block layout (from table 0x8afa0)
  python3 -I savegame.py out/le SAVE0.GAM       # split a save file into its blocks

Format (save_game 0x479b0 / load_game 0x47a4c):
  byte 0      '1' valid save, '0' empty slot (shipped files: "0NO GAME SAVED\\r\\n")
  bytes 1-40  description (uppercase, space padded)
  then the raw memory blocks listed in table 0x8afa0 ({u32 addr, i16 size} until size<=0),
  7003 bytes in total.  First dword of each 124-byte actor in block 0x8fc20 is a swizzled
  index into pointer table 0x8b2e8 (-1 = NULL).
"""
import struct
import sys
from pathlib import Path

KNOWN = {
    0x9391a: 'level', 0x915b8: 'weapon slots [6]{item+1,?,ammo,?}',
    0x92588: 'repair-bay slots [5]{item+1,?,amount,?}', 0x93480: 'player pos?',
    0x9390a: 'mission stage', 0x9390e: 'mission type', 0x938dc: 'time limit',
    0x93902: 'target x1', 0x938fc: 'target x2', 0x93900: 'target y1', 0x938f6: 'target y2',
    0x88c4c: 'passenger/mission active', 0x93508: 'fare selector', 0x938d8: 'mission progress',
    0x8fc20: 'actor table 50x124', 0x93926: 'cash', 0x938e8: 'fare meter', 0x87156: 'HUD label',
    0x93140: 'mission params (MISSIL)', 0x937ac: 'fares until next mission',
    0xa9152: 'portrait part', 0xa9154: 'portrait part', 0xa9156: 'portrait part',
    0xa9158: 'portrait part', 0xa915a: 'portrait part', 0xa915c: 'portrait part', 0xa915e: 'portrait part',
}


def layout(le):
    d = (Path(le) / 'obj3.bin').read_bytes()
    o = 0x8afa0 - 0x80000
    blocks = []
    while True:
        addr, size = struct.unpack_from('<Ih', d, o)
        if size <= 0:
            return blocks
        blocks.append((addr, size))
        o += 8


def main():
    blocks = layout(sys.argv[1])
    if len(sys.argv) < 3:
        off = 41
        print('off   addr     size  meaning')
        for a, s in blocks:
            print('%5d 0x%05x %5d  %s' % (off, a, s, KNOWN.get(a, '')))
            off += s
        print('total', off)
        return
    data = Path(sys.argv[2]).read_bytes()
    print('valid=%r desc=%r len=%d' % (chr(data[0]), data[1:41].decode('latin1').rstrip(), len(data)))
    if data[0:1] != b'1':
        return
    off = 41
    for a, s in blocks:
        chunk = data[off:off + s]
        if s in (2, 4):
            val = struct.unpack('<h' if s == 2 else '<i', chunk)[0]
            print('0x%05x %-28s %d' % (a, KNOWN.get(a, ''), val))
        else:
            print('0x%05x %-28s %s%s' % (a, KNOWN.get(a, ''), chunk[:32].hex(), '...' if s > 32 else ''))
        off += s


if __name__ == '__main__':
    main()
