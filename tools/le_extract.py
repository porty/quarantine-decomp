#!/usr/bin/env python3
"""Parse a DOS/4GW LE executable, load its objects at their preferred bases,
apply internal fixups, and write a flat memory image + metadata.

Usage: le_extract.py SKIPIT.EXE OUTDIR
Outputs:
  OUTDIR/obj<N>.bin      raw object memory (fixups applied)
  OUTDIR/image.bin       all objects laid out flat from lowest base
  OUTDIR/le_info.json    header, objects, entry point, fixup targets
"""
import json
import struct
import sys
from pathlib import Path


def u8(b, o): return b[o]
def u16(b, o): return struct.unpack_from('<H', b, o)[0]
def u32(b, o): return struct.unpack_from('<I', b, o)[0]


def main():
    exe = Path(sys.argv[1]).read_bytes()
    out = Path(sys.argv[2])
    out.mkdir(parents=True, exist_ok=True)

    le = u32(exe, 0x3C)
    assert exe[le:le + 2] == b'LE', exe[le:le + 2]
    h = {}
    fields = [
        ('byte_order', 0x02, u8), ('word_order', 0x03, u8),
        ('format_level', 0x04, u32), ('cpu', 0x08, u16), ('os', 0x0A, u16),
        ('module_version', 0x0C, u32), ('module_flags', 0x10, u32),
        ('num_pages', 0x14, u32), ('eip_obj', 0x18, u32), ('eip', 0x1C, u32),
        ('esp_obj', 0x20, u32), ('esp', 0x24, u32), ('page_size', 0x28, u32),
        ('last_page_size', 0x2C, u32), ('fixup_section_size', 0x30, u32),
        ('loader_section_size', 0x38, u32),
        ('obj_table_off', 0x40, u32), ('num_objs', 0x44, u32),
        ('obj_page_table_off', 0x48, u32), ('obj_iter_pages_off', 0x4C, u32),
        ('resource_table_off', 0x50, u32), ('num_resources', 0x54, u32),
        ('resident_names_off', 0x58, u32), ('entry_table_off', 0x5C, u32),
        ('fixup_page_table_off', 0x68, u32), ('fixup_record_table_off', 0x6C, u32),
        ('import_module_off', 0x70, u32), ('num_import_modules', 0x74, u32),
        ('import_proc_off', 0x78, u32),
        ('data_pages_off', 0x80, u32), ('num_preload_pages', 0x84, u32),
        ('nonres_names_off', 0x88, u32), ('nonres_names_len', 0x8C, u32),
        ('auto_ds_obj', 0x94, u32), ('heap_size', 0xAC, u32) if False else ('stack_size', 0xAC, u32),
    ]
    for name, off, fn in fields:
        h[name] = fn(exe, le + off)

    objs = []
    for i in range(h['num_objs']):
        o = le + h['obj_table_off'] + i * 24
        vsize, base, flags, pti, npages, _ = struct.unpack_from('<6I', exe, o)
        objs.append(dict(index=i + 1, vsize=vsize, base=base, flags=flags,
                         page_index=pti, num_pages=npages))

    # Object page table: LE uses 4-byte entries (high 3 bytes = page number, low = flags)
    page_file_off = {}
    for p in range(h['num_pages']):
        e = exe[le + h['obj_page_table_off'] + p * 4: le + h['obj_page_table_off'] + p * 4 + 4]
        pagenum = (e[0] << 16) | (e[1] << 8) | e[2]
        page_file_off[p + 1] = h['data_pages_off'] + (pagenum - 1) * h['page_size']

    mem = {}
    for ob in objs:
        buf = bytearray(ob['vsize'] if ob['vsize'] else 0)
        for k in range(ob['num_pages']):
            pnum = ob['page_index'] + k
            size = h['last_page_size'] if pnum == h['num_pages'] else h['page_size']
            fo = page_file_off[pnum]
            data = exe[fo:fo + size]
            dst = k * h['page_size']
            if dst + len(data) > len(buf):
                buf.extend(b'\0' * (dst + len(data) - len(buf)))
            buf[dst:dst + len(data)] = data
        mem[ob['index']] = buf

    # Fixups
    fpt = le + h['fixup_page_table_off']
    frt = le + h['fixup_record_table_off']
    fixups = []
    unhandled = 0
    for ob in objs:
        for k in range(ob['num_pages']):
            pnum = ob['page_index'] + k
            start = u32(exe, fpt + (pnum - 1) * 4)
            end = u32(exe, fpt + pnum * 4)
            p = frt + start
            pend = frt + end
            while p < pend:
                src = exe[p]; flg = exe[p + 1]; p += 2
                stype = src & 0x0F
                if src & 0x20:
                    cnt = exe[p]; p += 1
                    srcoffs = None
                else:
                    srcoff = struct.unpack_from('<h', exe, p)[0]; p += 2
                ttype = flg & 0x03
                if ttype != 0:
                    raise SystemExit(f'unsupported fixup target type {ttype}')
                if flg & 0x40:
                    tobj = u16(exe, p); p += 2
                else:
                    tobj = exe[p]; p += 1
                toff = 0
                if stype != 2:  # not 16-bit selector
                    if flg & 0x10:
                        toff = u32(exe, p); p += 4
                    else:
                        toff = u16(exe, p); p += 2
                if src & 0x20:
                    srcoffs = list(struct.unpack_from(f'<{cnt}h', exe, p)); p += 2 * cnt
                else:
                    srcoffs = [srcoff]
                for so in srcoffs:
                    addr = k * h['page_size'] + so
                    target = objs[tobj - 1]['base'] + toff
                    buf = mem[ob['index']]
                    if stype == 7:  # 32-bit offset
                        if 0 <= addr and addr + 4 <= len(buf):
                            struct.pack_into('<I', buf, addr, target)
                        elif addr < 0 or addr < len(buf):
                            # straddles page boundary - write the bytes that fit
                            tb = struct.pack('<I', target)
                            for i in range(4):
                                if 0 <= addr + i < len(buf):
                                    buf[addr + i] = tb[i]
                    elif stype == 8:  # 32-bit self-relative
                        rel = (target - (ob['base'] + addr + 4)) & 0xFFFFFFFF
                        if 0 <= addr and addr + 4 <= len(buf):
                            struct.pack_into('<I', buf, addr, rel)
                    elif stype == 2:  # 16-bit selector
                        if 0 <= addr and addr + 2 <= len(buf):
                            struct.pack_into('<H', buf, addr, tobj)
                    elif stype == 5:  # 16-bit offset
                        if 0 <= addr and addr + 2 <= len(buf):
                            struct.pack_into('<H', buf, addr, target & 0xFFFF)
                    else:
                        unhandled += 1
                    fixups.append((ob['base'] + addr, stype, target))

    for ob in objs:
        (out / f"obj{ob['index']}.bin").write_bytes(mem[ob['index']])
    lo = min(o['base'] for o in objs)
    hi = max(o['base'] + len(mem[o['index']]) for o in objs)
    img = bytearray(hi - lo)
    for ob in objs:
        b = mem[ob['index']]
        img[ob['base'] - lo: ob['base'] - lo + len(b)] = b
    (out / 'image.bin').write_bytes(img)

    info = dict(header=h, objects=objs, image_base=lo,
                entry=objs[h['eip_obj'] - 1]['base'] + h['eip'],
                num_fixups=len(fixups), unhandled_fixups=unhandled)
    (out / 'le_info.json').write_text(json.dumps(info, indent=1))
    (out / 'fixups.txt').write_text(''.join(f'{a:08x} {t} {tg:08x}\n' for a, t, tg in fixups))
    print(json.dumps(info, indent=1))


if __name__ == '__main__':
    main()
