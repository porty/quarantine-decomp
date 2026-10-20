#!/usr/bin/env python3
"""Function discovery / call graph for SKIPIT.EXE obj1 (code at 0x10000).

Usage:
  core_funcs.py build                -> writes out/core_funcs.json
  core_funcs.py dis ADDR [ADDR2]     -> annotated Intel disassembly of function at ADDR (or range)
  core_funcs.py xref ADDR            -> code locations referencing ADDR (calls, imm, mem)
  core_funcs.py tree ADDR [depth]    -> call tree
  core_funcs.py info ADDR            -> callers/callees/strings of a function
  core_funcs.py dd ADDR COUNT [b|w|d] -> hex dump (data obj 0x80000+ or code); BSS reads as 0
Names come from tools/names*.txt.
"""
import json
import re
import struct
import sys
from pathlib import Path

from capstone import Cs, CS_ARCH_X86, CS_MODE_32, CS_OPT_SYNTAX_INTEL
from capstone import x86_const as X

ROOT = Path(__file__).resolve().parent.parent
LE = ROOT / 'out' / 'le'
code = (LE / 'obj1.bin').read_bytes()
CBASE = 0x10000
CEND = CBASE + len(code)
data = (LE / 'obj3.bin').read_bytes()
DBASE = 0x80000
info = json.loads((LE / 'le_info.json').read_text())
ENTRY = info['entry']

md = Cs(CS_ARCH_X86, CS_MODE_32)
md.detail = True


def load_names():
    names = {}
    for nf in sorted((ROOT / 'tools').glob('names*.txt')):
        for line in nf.read_text().splitlines():
            line = line.split('#')[0].strip()
            if line:
                parts = line.split(None, 1)
                if len(parts) == 2:
                    try:
                        names[int(parts[0], 16)] = parts[1].strip()
                    except ValueError:
                        pass
    return names


NAMES = load_names()
JT_BASES = set()


def fixups():
    out = []
    for line in (LE / 'fixups.txt').read_text().splitlines():
        a, t, v = line.split()
        out.append((int(a, 16), int(t), int(v, 16)))
    return out


def string_at(addr, minlen=3):
    if DBASE <= addr < DBASE + len(data):
        b, off = data, addr - DBASE
    elif CBASE <= addr < CEND:
        b, off = code, addr - CBASE
    else:
        return None
    end = off
    while end < len(b) and end - off < 100 and (32 <= b[end] < 127 or b[end] in (9, 10, 13)):
        end += 1
    if end < len(b) and b[end] == 0 and end - off >= minlen:
        return b[off:end].decode('latin1')
    return None


def insn_at(addr):
    off = addr - CBASE
    for i in md.disasm(code[off:off + 16], addr, 1):
        return i
    return None


def branch_target(i):
    if len(i.operands) == 1 and i.operands[0].type == X.X86_OP_IMM:
        return i.operands[0].imm
    return None


def explore(start, code_fix_targets):
    """Recursive descent within a function. Returns (insns dict, calls set, end)"""
    seen = {}
    work = [start]
    calls = set()
    while work:
        a = work.pop()
        while CBASE <= a < CEND and a not in seen:
            i = insn_at(a)
            if i is None:
                break
            seen[a] = i
            m = i.mnemonic
            if m == 'call':
                t = branch_target(i)
                if t is not None:
                    calls.add(t)
            elif m == 'jmp':
                t = branch_target(i)
                if t is not None:
                    work.append(t)
                else:
                    # jump table: jmp [reg*4 + table]
                    op = i.operands[0]
                    if op.type == X.X86_OP_MEM and op.mem.scale == 4 and op.mem.disp:
                        tb = op.mem.disp
                        JT_BASES.add(tb)
                        k = 0
                        while True:
                            p = tb + 4 * k
                            if not (CBASE <= p < CEND - 4):
                                break
                            v = struct.unpack_from('<I', code, p - CBASE)[0]
                            if not (CBASE <= v < CEND) or (p in code_fix_targets and k > 0):
                                break
                            work.append(v)
                            k += 1
                            if k > 512:
                                break
                break
            elif m.startswith('j') or m.startswith('loop'):
                t = branch_target(i)
                if t is not None:
                    work.append(t)
            elif m in ('ret', 'retf', 'iret', 'iretd', 'hlt'):
                break
            a += i.size
    return seen, calls


def build():
    fx = fixups()
    # pointers to code from anywhere (data tables, code imm)
    code_ptrs = set()
    ptr_src = {}
    for src, t, v in fx:
        if t == 7 and CBASE <= v < CEND:
            code_ptrs.add(v)
            ptr_src.setdefault(v, []).append(src)
    starts = {ENTRY}
    starts |= set(NAMES.keys()) & set(range(CBASE, CEND))
    # call targets from linear sweep of objdump-ish scan: iterate rounds of exploration
    funcs = {}
    todo = set(starts)
    # function pointers referenced as immediates (mov reg, imm / push imm) where target looks like code
    # we classify: pointer whose source is a code insn immediate -> likely callback
    for v in code_ptrs:
        srcs = ptr_src[v]
        if any(s >= DBASE for s in srcs):
            todo.add(v)  # data table pointing into code
        else:
            # immediate in code: check it's not a jump table entry (those sources are in code too but
            # are table entries, not instruction immediates). Accept if source insn is mov/push imm.
            todo.add(v)
    jt_targets = set()
    while todo:
        s = todo.pop()
        if s in funcs:
            continue
        ins, calls = explore(s, code_ptrs)
        funcs[s] = {'ins': ins, 'calls': calls}
        for c in calls:
            if c not in funcs and CBASE <= c < CEND:
                todo.add(c)
    # Remove "functions" that are fully contained within another function's body as branch targets
    # (jump table entries in code referenced by fixups). Keep those called directly.
    called = set()
    for f in funcs.values():
        called |= f['calls']
    owned = {}
    for s, f in funcs.items():
        for a in f['ins']:
            if a != s:
                owned.setdefault(a, set()).add(s)
    final = {}
    for s, f in funcs.items():
        if s in called or s == ENTRY or s in NAMES:
            final[s] = f
        elif s in JT_BASES:
            continue  # jump table data, not code
        elif s in owned:
            continue  # internal label (jump table target / switch case)
        else:
            final[s] = f
    out = {}
    for s, f in sorted(final.items()):
        ins = f['ins']
        strs = []
        drefs = set()
        for a, i in sorted(ins.items()):
            for op in i.operands:
                v = None
                if op.type == X.X86_OP_IMM:
                    v = op.imm & 0xffffffff
                elif op.type == X.X86_OP_MEM and op.mem.base == 0 and op.mem.index == 0:
                    v = op.mem.disp & 0xffffffff
                elif op.type == X.X86_OP_MEM:
                    v = op.mem.disp & 0xffffffff
                if v and DBASE <= v < 0xB0000:
                    st = string_at(v)
                    if st and op.type == X.X86_OP_IMM:
                        strs.append(st)
                    else:
                        drefs.add(v)
        out[f'{s:x}'] = {
            'end': f'{max(a + i.size for a, i in ins.items()):x}' if ins else f'{s:x}',
            'n': len(ins),
            'calls': sorted(f'{c:x}' for c in f['calls']),
            'strings': strs,
            'drefs': sorted(f'{d:x}' for d in drefs),
            'ptr_from': sorted(f'{x:x}' for x in ptr_src.get(s, [])),
        }
    callers = {}
    for s, f in out.items():
        for c in f['calls']:
            callers.setdefault(c, []).append(s)
    for s, f in out.items():
        f['callers'] = sorted(set(callers.get(s, [])))
    (ROOT / 'out' / 'core_funcs.json').write_text(json.dumps(out, indent=0))
    print(f'{len(out)} functions')


def load():
    return json.loads((ROOT / 'out' / 'core_funcs.json').read_text())


def nm(a):
    return NAMES.get(a, f'sub_{a:x}')


def fmt_insn(i, funcs=None):
    txt = f'{i.mnemonic} {i.op_str}'.strip()
    comments = []

    def rep(mm):
        v = int(mm.group(0), 16)
        if v in NAMES:
            return NAMES[v]
        if i.mnemonic == 'call' or i.mnemonic.startswith('j'):
            if funcs and f'{v:x}' in funcs:
                return f'sub_{v:x}'
        return mm.group(0)
    txt = re.sub(r'0x[0-9a-f]{5,8}', rep, txt)
    for mm in re.finditer(r'0x([0-9a-f]{5,8})', f'{i.op_str}'):
        v = int(mm.group(1), 16)
        st = string_at(v)
        if st:
            comments.append(repr(st))
    return txt + (('    ; ' + ' '.join(comments)) if comments else '')


def dis(a, b=None):
    funcs = load()
    md2 = Cs(CS_ARCH_X86, CS_MODE_32)
    md2.syntax = CS_OPT_SYNTAX_INTEL
    md2.detail = True
    if b is None:
        f = funcs.get(f'{a:x}')
        if f:
            ins, _ = explore(a, set())
            addrs = sorted(ins)
            # print linear between min and max, marking gaps
            prev = None
            for x in addrs:
                i = ins[x]
                if prev is not None and x != prev:
                    print(f'        ; ---- gap {prev:x}..{x:x}')
                lbl = ''
                if f'{x:x}' in funcs and x != a:
                    lbl = ' <' + nm(x) + '>'
                if x in NAMES and x != a:
                    lbl = ' <' + NAMES[x] + '>'
                print(f'{x:6x}: {fmt_insn(i, funcs)}{lbl}')
                prev = x + i.size
            return
        b = a + 0x100
    print(f'{nm(a)}:')
    off = a - CBASE
    for i in md.disasm(code[off:b - CBASE], a):
        print(f'{i.address:6x}: {fmt_insn(i, funcs)}')


def xref(t):
    # scan every insn in all functions for references to t
    funcs = load()
    for s in funcs:
        ins, _ = explore(int(s, 16), set())
        for a, i in sorted(ins.items()):
            for op in i.operands:
                v = None
                if op.type == X.X86_OP_IMM:
                    v = op.imm & 0xffffffff
                elif op.type == X.X86_OP_MEM:
                    v = op.mem.disp & 0xffffffff
                if v is not None and (v == t or (op.type == X.X86_OP_MEM and t - 3 <= v <= t + 3 and v == t)):
                    print(f'{a:6x} in {nm(int(s,16))}: {i.mnemonic} {i.op_str}')


def tree(a, depth=3, seen=None, ind=0):
    funcs = load()

    def rec(x, d, ind, path):
        f = funcs.get(f'{x:x}')
        st = ''
        if f and f['strings']:
            st = '  ' + ' | '.join(repr(s)[:40] for s in f['strings'][:4])
        print('  ' * ind + f'{nm(x)} ({x:x}){st}')
        if not f or d == 0 or x in path:
            return
        for c in f['calls']:
            rec(int(c, 16), d - 1, ind + 1, path | {x})
    rec(a, depth, 0, set())


def finfo(a):
    funcs = load()
    f = funcs[f'{a:x}']
    print(f'{nm(a)} {a:x}-{f["end"]} n={f["n"]}')
    print(' callers:', ' '.join(f'{nm(int(c,16))}' for c in f['callers']))
    print(' calls:  ', ' '.join(f'{nm(int(c,16))}' for c in f['calls']))
    print(' ptr_from:', ' '.join(f['ptr_from']))
    print(' strings:', f['strings'])
    print(' drefs:', ' '.join(f['drefs'][:60]))


if __name__ == '__main__':
    cmd = sys.argv[1]
    if cmd == 'build':
        build()
    elif cmd == 'dis':
        dis(int(sys.argv[2], 16), int(sys.argv[3], 16) if len(sys.argv) > 3 else None)
    elif cmd == 'xref':
        xref(int(sys.argv[2], 16))
    elif cmd == 'tree':
        tree(int(sys.argv[2], 16), int(sys.argv[3]) if len(sys.argv) > 3 else 3)
    elif cmd == 'dd':  # dd ADDR COUNT [w|d|b]  dump data/code memory
        a = int(sys.argv[2], 16); n = int(sys.argv[3]); fmt = sys.argv[4] if len(sys.argv) > 4 else 'd'
        sz = {'b': 1, 'w': 2, 'd': 4}[fmt]
        buf, base = (data, DBASE) if a >= DBASE else (code, CBASE)
        vals = []
        for k in range(n):
            o = a - base + k * sz
            vals.append(int.from_bytes(buf[o:o + sz], 'little') if o + sz <= len(buf) else 0)
        for k in range(0, n, 8):
            print(f'{a + k*sz:6x}: ' + ' '.join(f'{v:0{2*sz}x}' for v in vals[k:k+8]))
    elif cmd == 'info':
        for x in sys.argv[2:]:
            finfo(int(x, 16))
