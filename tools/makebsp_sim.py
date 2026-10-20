"""Bit-exact re-implementation of MAKEBSP (sub_3f2b0) used to check notes/renderer_spec.md §3.2.

It rebuilds the BSP of every block of a city from the .BLK. The x87 arithmetic is emulated in
80-bit extended precision (64-bit significand, round to nearest even) using Fractions. It writes
the same construction trace the game writes to <city>.BSP and compares it with the shipped file.

usage: python3 -I tools/makebsp_sim.py extracted/Q [city ...]
       city order matters when --carry is given: the 0xa1670 polygon array is BSS and never cleared,
       so a wall slot's unused vertices P2/P3 hold the last floor that used that slot.
"""
import math
import os
import struct
import sys
from fractions import Fraction as F

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import qmap  # noqa: E402


def rnd(x, bits=64):
    """Round a Fraction to a binary float with `bits` significand bits (nearest even)."""
    x = F(x)
    if x == 0:
        return x
    s = -1 if x < 0 else 1
    a = abs(x)
    e = a.numerator.bit_length() - a.denominator.bit_length()
    # want 2^(bits-1) <= a*2^k < 2^bits
    k = bits - 1 - e
    m = a * (F(2) ** k)
    if m >= 2 ** bits:
        k -= 1
        m = a * (F(2) ** k)
    elif m < 2 ** (bits - 1):
        k += 1
        m = a * (F(2) ** k)
    q, r = divmod(m.numerator, m.denominator)
    rem = F(r, m.denominator)
    if rem > F(1, 2) or (rem == F(1, 2) and q & 1):
        q += 1
    return s * F(q) / (F(2) ** k)


def ext(x):
    return rnd(x, 64)


def dbl(x):
    return rnd(x, 53)


def esqrt(x):
    # correctly rounded sqrt to 64-bit significand
    x = F(x)
    if x == 0:
        return x
    scale = 200
    n = x * (F(4) ** scale)
    r = math.isqrt(n.numerator // n.denominator)
    return ext(F(r) / (F(2) ** scale))  # r has >> 64 bits so double-rounding is negligible


INDEF = -2 ** 31   # x87 "integer indefinite" stored by fistp on NaN / overflow


def trunc(x):
    if x is None:
        return INDEF
    x = F(x)
    v = int(x) if x >= 0 else -int(-x)
    return v if -2 ** 31 <= v < 2 ** 31 else INDEF


D01 = dbl(F(1, 10))
DM01 = dbl(F(-1, 10))
D09 = dbl(F(9, 10))


def seg_cross(a, b):
    """sub_3f074: a,b = ((x1,y1),(x2,y2)). Returns True when the line through a cuts b at 0.1<t<0.9
    (the game returns 0 = conflict in that case)."""
    (ax1, ay1), (ax2, ay2) = a
    (bx1, by1), (bx2, by2) = b
    bdx = ext(bx2 - bx1)
    bdy = ext(by2 - by1)
    adx = dbl(ext(ax2 - ax1))
    ady = dbl(ext(ay2 - ay1))
    ex = dbl(ext(ax1 - bx1))
    ey = dbl(ext(ay1 - by1))
    den = ext(ext(bdy * adx) - ext(bdx * ady))
    if not (den >= D01) and den > DM01:
        return False
    den_d = dbl(den)
    t = ext(ext(ext(-ex * ady) + ext(adx * ey)) / den_d)
    if t <= D01:
        return False
    if dbl(t) >= D09:
        return False
    return True


class Slot:
    def __init__(self):
        self.type = None
        self.P = [(F(0), F(0))] * 4
        self.top = F(0)
        self.bot = F(0)
        self.rec = None


def build_block(block, slots, out):
    walls, floors = block['walls'], block['floors']
    polys = []
    for i, w in enumerate(walls):
        s = slots[i]
        s.type = 0
        x1, y1 = F(w['x']), F(w['y'])
        x2, y2 = F(w['dx'] * w['len'] + w['x']), F(w['dy'] * w['len'] + w['y'])
        s.P = [(x1, y1), (x2, y2), s.P[2], s.P[3]]
        s.top = F(w['z_bottom'] - w['height'])
        s.bot = F(w['z_bottom'])
        s.rec = ('wall', i)
        polys.append(s)
    for j, fl in enumerate(floors):
        s = slots[len(walls) + j]
        s.type = 2
        s.P = [(F(x) * 32, F(y) * 32) for x, y in fl['verts']]
        s.top = F(fl['height']) * 4 + 20
        s.rec = ('floor', j)
        polys.append(s)
    lst = polys[::-1]
    return makebsp(lst, out)


def be32(v):
    return struct.pack('>i', v)


def makebsp(lst, out):
    if not lst:
        return dict(kind='leaf')
    split = None
    rejected = 0
    for c in lst:
        bad = False
        for p in lst:
            if p is c:
                continue
            if c.type == 0:
                if p.type == 0:
                    if seg_cross(c.P[:2], p.P[:2]):
                        bad = True
                        break
                else:
                    for k in range(4):
                        if seg_cross((c.P[k], c.P[(k + 1) % 4]), p.P[:2]):
                            bad = True
                            break
                    # the game keeps scanning other p after this case; result is the same
            else:
                if p.type == 0:
                    if not (ext(p.top + D01) >= c.top) and not (ext(p.bot + DM01) <= c.top):
                        bad = True
                        break
        if not bad:
            split = c
            break
        rejected += 1
    out.append(bytes([rejected & 0xff]))
    if split is None:
        return dict(kind='truncated', polys=[p.rec for p in lst])
    c = split
    node = dict(kind='wall' if c.type == 0 else 'floor', rec=c.rec)
    if c.type == 0:
        (x1, y1), (x2, y2) = c.P[0], c.P[1]
        a = ext(y1 - y2)
        b = ext(x2 - x1)
        ln = esqrt(ext(ext(a * a) + ext(b * b)))
        if ln == 0:      # zero-length wall: 1/0 = inf, 0*inf = NaN -> fistp gives 0x80000000
            nx = ny = INDEF
        else:
            inv = ext(F(1) / ln)
            nx = trunc(ext(ext(a * inv) * 256))
            ny = trunc(ext(ext(b * inv) * 256))
        node.update(x=trunc(x1), y=trunc(y1), nx=nx, ny=ny)
        out.append(be32(node['x']) + be32(node['y']) + be32(nx) + be32(ny))
    else:
        node['z'] = trunc(c.top)
        out.append(be32(node['z']))
    A, B = [], []
    for p in lst:
        if p is c:
            continue
        if c.type == 0:
            x1s, y1s = c.P[0]
            if p.type == 0:
                s = trunc(ext(ext((x1s - p.P[0][0]) * nx) + ext((y1s - p.P[0][1]) * ny)))
                if s == 0:
                    s = trunc(ext(ext((x1s - p.P[1][0]) * nx) + ext((y1s - p.P[1][1]) * ny)))
            else:
                s = 0
                for k in range(4):
                    if s != 0:
                        break
                    s = trunc(ext(ext((y1s - p.P[k][1]) * ny) + ext((x1s - p.P[k][0]) * nx)))
        else:
            if p.type == 0:
                s = trunc(ext(p.top - c.top))
                if s == 0:
                    s = trunc(ext(p.bot - c.top))
            else:
                s = trunc(ext(p.top - c.top))
        out.append(struct.pack('b', -1 if s < 0 else 1))
        (A if s < 0 else B).insert(0, p)
    node['A'] = makebsp(A, out)   # +0x1c
    node['B'] = makebsp(B, out)   # +0x20
    return node


def run(qdir, cities, carry):
    slots = [Slot() for _ in range(256)]
    res = {}
    for city in cities:
        if not carry:
            slots = [Slot() for _ in range(256)]
        blocks = qmap.parse_blk(open(qmap.find_file(qdir, city + '.blk'), 'rb').read())
        out = []
        first_bad = None
        ref = open(qmap.find_file(qdir, city + '.bsp'), 'rb').read()
        pos = 0
        for b in blocks:
            o = []
            build_block(b, slots, o)
            bb = b''.join(o)
            if first_bad is None and ref[pos:pos + len(bb)] != bb:
                first_bad = b['index']
            pos += len(bb)
            out.append(bb)
        data = b''.join(out)
        res[city] = (data == ref, first_bad, len(data), len(ref))
        print(f'{city:6s} match={data == ref} first_mismatch_block={first_bad} gen={len(data)} shipped={len(ref)}')
    return res


if __name__ == '__main__':
    qdir = sys.argv[1]
    args = [a for a in sys.argv[2:] if not a.startswith('--')]
    carry = '--carry' in sys.argv
    run(qdir, args or qmap.CITIES, carry)
