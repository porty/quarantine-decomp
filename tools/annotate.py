#!/usr/bin/env python3
"""Annotate objdump output of the LE code object.

- Labels call targets as sub_XXXXXX (or a name from names.txt: "addr name" lines)
- Appends string literal comments for immediates/displacements pointing into data
Usage: annotate.py obj1.asm le_dir > obj1_annot.asm
Names are read from every tools/names*.txt file ("hexaddr name" per line).
"""
import re
import sys
from pathlib import Path

asm = Path(sys.argv[1]).read_text().splitlines()
le = Path(sys.argv[2])
names = {}
for nf in sorted(Path(__file__).parent.glob('names*.txt')):
    for line in nf.read_text().splitlines():
        line = line.split('#')[0].strip()
        if line:
            a, n = line.split(None, 1)
            names[int(a, 16)] = n

data = (le / 'obj3.bin').read_bytes()
DBASE = 0x80000
code = (le / 'obj1.bin').read_bytes()
CBASE = 0x10000


def string_at(addr):
    if DBASE <= addr < DBASE + len(data):
        b, off = data, addr - DBASE
    elif CBASE <= addr < CBASE + len(code):
        b, off = code, addr - CBASE
    else:
        return None
    end = off
    while end < len(b) and end - off < 80 and (32 <= b[end] < 127 or b[end] in (9, 10, 13)):
        end += 1
    if end < len(b) and b[end] == 0 and end - off >= 3:
        return b[off:end].decode('latin1')
    return None


ins_re = re.compile(r'^\s*([0-9a-f]+):\s+((?:[0-9a-f]{2} )+)\s*(.*)$')
calls = set()
for line in asm:
    m = ins_re.match(line)
    if m and ('call' in m.group(3) or m.group(3).startswith('j')):
        t = re.search(r'\b0x([0-9a-f]+)$', m.group(3))
        if t and 'call' in m.group(3):
            calls.add(int(t.group(1), 16))

hexnum = re.compile(r'0x([0-9a-f]{5,8})')
for line in asm:
    m = ins_re.match(line)
    if not m:
        continue
    addr = int(m.group(1), 16)
    if addr in calls or addr in names:
        print(f'\n{names.get(addr, f"sub_{addr:x}")}:')
    text = m.group(3)
    # substitute call/jmp targets with names
    def rep(mm):
        v = int(mm.group(1), 16)
        if v in names:
            return names[v]
        if v in calls and ('call' in text or text.startswith('j')):
            return f'sub_{v:x}'
        return mm.group(0)
    t2 = hexnum.sub(rep, text)
    comments = []
    for mm in hexnum.finditer(text):
        v = int(mm.group(1), 16)
        s = string_at(v)
        if s:
            comments.append(repr(s))
        elif v in names and v not in calls:
            comments.append(names[v])
    c = ('  ; ' + ' '.join(comments)) if comments else ''
    print(f'{addr:6x}: {t2}{c}')
