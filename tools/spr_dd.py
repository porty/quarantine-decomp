#!/usr/bin/env python3
"""Dump dwords from the data object (obj3) at a linear address; show strings for pointers.
Usage: spr_dd.py ADDR COUNT"""
import sys, struct
b = open('/home/rob/code/games/quarantine/out/le/obj3.bin', 'rb').read()
def s(a):
    o = a - 0x80000
    if 0 <= o < len(b):
        e = b.find(b'\0', o)
        t = b[o:e]
        if 0 < len(t) < 40 and all(32 <= c < 127 for c in t):
            return t.decode()
    return ''
a = int(sys.argv[1], 16); n = int(sys.argv[2])
for i in range(n):
    o = a - 0x80000 + 4*i
    v = struct.unpack_from('<I', b, o)[0] if o + 4 <= len(b) else None
    print(hex(a+4*i), hex(v) if v is not None else 'BSS', s(v) if v else '')
