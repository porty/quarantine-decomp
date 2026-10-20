#!/usr/bin/env python3
"""Collect strings from SKIPIT.EXE's data object (obj3, linear base 0x80000).

Usage: python3 -I extract_strings.py out/le > out/text/strings.txt

String start addresses come from (a) fixup targets inside obj3 (exact starts of every string
the code/data references by pointer) and (b) NUL-preceded printable runs not already covered
(strings reached only by offset arithmetic).  Watcom pads between literals with garbage bytes,
so a plain `strings` scan yields bogus leading characters; using fixup targets avoids that.
Strings are grouped by purpose using address ranges / patterns found while reversing.
"""
import re
import sys
from pathlib import Path

le = Path(sys.argv[1])
d = (le / 'obj3.bin').read_bytes()
BASE = 0x80000


def printable(s):
    return (len(s) >= 2 and all(32 <= c < 127 or c in (10, 13) for c in s)
            and sum(chr(c).isalpha() for c in s) >= 2)


starts = {}
for line in (le / 'fixups.txt').read_text().splitlines():
    p = line.split()
    if len(p) < 3:
        continue
    t = int(p[2], 16)
    if BASE <= t < BASE + len(d):
        o = t - BASE
        e = d.find(b'\0', o)
        s = d[o:e]
        if printable(s):
            starts[t] = s
covered = set()
for a, s in starts.items():
    covered.update(range(a, a + len(s)))
for m in re.finditer(rb'(?<=\x00)[\x20-\x7e\r\n\t]{4,}(?=\x00)', d):
    a = m.start() + BASE
    if a not in covered and not any(x in covered for x in range(a, a + len(m.group()))):
        s = m.group()
        if sum(ch.isalpha() for ch in s.decode('latin1')) >= 3:
            starts[a] = s

GROUPS = [
    ('Weapon bay item descriptions ("#" = line break)', lambda a, s: 0x800d4 <= a < 0x810b0),
    ('Repair bay item descriptions / prompts', lambda a, s: 0x810b0 <= a < 0x81604),
    ('Exit bay (level password) messages and the five level passwords', lambda a, s: 0x81604 <= a < 0x817fc),
    ('HUD status labels (table 0x87114, index 0x87156) and in-game messages',
     lambda a, s: 0x828e8 <= a < 0x82aec),
    ('Title / level-entry / pause messages', lambda a, s: 0x82bf4 <= a < 0x82cd0),
    ('Save / load screen', lambda a, s: 0x82ee0 <= a < 0x83165),
    ('Copy protection (manual lookup, PW.ENC)', lambda a, s: 0x83165 <= a < 0x83282),
    ('Map screen (bays, zones, district names, legend)', lambda a, s: 0x83570 <= a < 0x8379c),
    ('Story text (intro scroller) and ending text', lambda a, s: 0x8b540 <= a < 0x8c500),
    ('HMI SOS sound-system error messages', lambda a, s: 0x837d0 <= a < 0x839bb),
    ('Asset / data filenames', lambda a, s: re.search(rb'\.(img|spr|voc|dat|enc|fli|zzz|kpg|map|blk|bsp|gif|gam|exe|386|bat|com)$', s, re.I)),
    ('Debug / error / format strings', lambda a, s: b'%' in s or b'\n' in s or b'ERR' in s.upper()),
    ('Command-line switches (sassy/version/noengine), fopen modes, keyboard map, C runtime / DOS4G',
     lambda a, s: True),
]

out = {g[0]: [] for g in GROUPS}
for a in sorted(starts):
    s = starts[a]
    for name, f in GROUPS:
        if f(a, s):
            out[name].append((a, s))
            break

print('# Strings from SKIPIT.EXE data object (obj3 @ 0x80000).  addr<TAB>repr')
for name, items in out.items():
    print('\n## %s  (%d)' % (name, len(items)))
    for a, s in items:
        print('%05x\t%s' % (a, repr(s.decode('latin1'))[1:-1] if len(s) < 300 else '\n' + s.decode('latin1')))
