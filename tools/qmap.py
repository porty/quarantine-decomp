"""Quarantine (1994) world/level data parsers.

All layouts below were derived from SKIPIT.EXE (see notes/maps.md for the
byte-by-byte description and the function addresses).  Pure python, the game
data is only read, never executed.

City index (the value at 0x9391a, used for every per-level table and for the
%d in obj%d.dat / floor%d.dat / texture%d.dat / anim%d.dat / data%d.dat):
    0 CITY  1 KCITY  2 PCITY  3 JCITY  4 WCITY  5 SCITY
"""
import os
import re
import struct

CITIES = ['city', 'kcity', 'pcity', 'jcity', 'wcity', 'scity']

# 0x864e8: 6 x 16 sprite-set file names (set 0..15).  Set 15 = object sprites.
WALLSETS = [
    ['WALL%d.spr' % i for i in range(1, 16)] + ['objects.spr'],
    ['kWALL%d.spr' % i for i in range(1, 16)] + ['kobjects.spr'],
    ['pwall%d.spr' % i for i in range(1, 7)] + ['pobject%d.spr' % i for i in range(1, 10)] + ['pobject9.spr'],
    ['jWALL%d.spr' % i for i in range(1, 16)] + ['jobjects.spr'],
    ['wWALL%d.spr' % i for i in range(1, 16)] + ['wobjects.spr'],
    ['sWALL%d.spr' % i for i in range(1, 16)] + ['sobjects.spr'],
]
FLOORIMG = ['floor.img', 'kfloor.img', 'pfloor.img', 'jfloor.img', 'wfloor.img', 'sfloor.img']  # 0x86668/0x86680
SKYIMG = ['sky.img', 'ksky.img', 'psky.img', 'jsky.img', 'wsky.img', 'sky.img']              # 0x86698

# 0x8c710: position of each district on the 640x400 KEMOMAP overview (pixels; 1 px = 256 world units)
OVERVIEW_ORIGIN = [(253, 85), (98, 205), (396, 30), (57, 90), (96, 282), (0, 0)]
# 0x8c730: palette range recoloured to highlight the current district on the overview
OVERVIEW_PALRANGE = [(230, 236), (224, 230), (236, 242), (242, 248), (248, 254), (17, 25)]
# 0x86d78: cell where you appear in SCITY when entering it from district 0..4 (sub_2c750)
SCITY_ENTRY = [(3, 1), (58, 7), (85, 4), (90, 2), (118, 3)]
# 0x8ae20 -> per city list of (BLK index, geometry-animation script) (sub_45340 copies it
# into the 0x8a4ec[city*128 + map_id] byte table, script ptrs at 0x8a940)
ANIMATED_BLOCKS = [
    [(99, 2), (96, 7), (23, 4), (24, 4)],
    [(54, 4), (55, 4)],
    [],
    [(97, 10), (23, 4), (24, 4)],
    [(23, 4), (24, 4), (64, 5)],
    [(7, 6)],
]
# heading convention: 0 = +y (south), 90 = +x (east), 180 = -y, 270 = -x.
# Listed values are the TURN options; going straight is implicit if that side is open.
# 0x88cd6: traffic junction table, road type 3..11, indexed by heading/90 (0,90,180,270):
# (first choice, second choice) of new heading, -1 = none.  Used by sub_165ec / sub_16678.
JUNCTIONS = {
    3: [(90, 270), (0, 180), (270, 90), (180, 0)],
    4: [(-1, -1), (-1, -1), (90, -1), (0, -1)],
    5: [(-1, -1), (0, -1), (270, -1), (-1, -1)],
    6: [(90, -1), (-1, -1), (-1, -1), (180, -1)],
    7: [(270, -1), (180, -1), (-1, -1), (-1, -1)],
    8: [(270, -1), (180, 0), (270, -1), (-1, -1)],
    9: [(270, 90), (180, -1), (-1, -1), (180, -1)],
    10: [(90, -1), (-1, -1), (90, -1), (180, 0)],
    11: [(-1, -1), (0, -1), (270, 90), (0, -1)],
}
# 0x85d64: map tag (cell >> 10) 0..63 -> (actor init function, variant u16, u16 hi word)
SPAWN_TABLE = [
    (0x0, 0, 0), (0x4c758, 0, 8), (0x4c758, 1, 8), (0x4c758, 2, 8), (0x4ceec, 0, 5), (0x4ceec, 1, 5),
    (0x4ceec, 2, 5), (0x4c9f4, 0, 10), (0x4c9f4, 1, 10), (0x4c9f4, 2, 10), (0x4cb54, 0, 8), (0x4cb54, 1, 8),
    (0x4cb54, 2, 8), (0x4e780, 0, 8), (0x4e780, 1, 8), (0x4e780, 2, 8), (0x4e780, 0xffff, 8),
    (0x4e780, 0xfffe, 8), (0x4e780, 0xfffd, 8), (0x4e944, 0, 8), (0x4e918, 0, 8), (0x4e870, 0, 8),
    (0x4e870, 1, 8), (0x4e970, 0, 8), (0x4e99c, 0, 8), (0x4ea2c, 0, 8), (0x4ea2c, 1, 8), (0x4e8bc, 0, 8),
    (0x4e8bc, 1, 8), (0x4e9c8, 0, 8), (0x4e9c8, 1, 8), (0x1df04, 0, 5), (0x1df04, 1, 5), (0x1788c, 0, 5),
    (0x177ac, 0, 0), (0x17920, 0, 10), (0x1e4c0, 0, 0), (0x1d474, 0, 0), (0x49894, 0, 0), (0x4d0e8, 0, 10),
    (0x1d2b0, 0, 5), (0x1df98, 0, 10), (0x1e020, 0, 10), (0x1e430, 0, 0), (0x1e6a4, 0, 0), (0x1e020, 1, 10),
    (0x0, 0x5a, 8), (0x0, 0, 0), (0x48cd4, 0, 8), (0x0, 0, 8), (0x4edf0, 0, 8), (0x4df6c, 0, 8), (0x0, 0, 0),
    (0x4edf0, 1, 8), (0x4e574, 0, 8), (0x4df6c, 0, 5), (0x0, 0, 0), (0x0, 0, 0), (0x0, 0, 0), (0x0, 0, 0),
    (0x1e62c, 0, 0), (0x1e62c, 0, 0), (0x1e62c, 0, 0), (0x1e62c, 0, 0),
]

ROAD_TYPE_NAMES = {
    0: 'none', 1: 'straight road N-S', 2: 'straight road E-W', 3: '4-way junction',
    4: 'corner E-S', 5: 'corner W-S', 6: 'corner E-N', 7: 'corner W-N',
    8: 'T-junction W-N-S', 9: 'T-junction E-W-N', 10: 'T-junction E-N-S', 11: 'T-junction E-W-S',
    12: 'open paved area (drivable, no lanes)', 13: 'no road (building/void)', 14: 'open area 14 (drivable)',
    15: 'no road 15', 16: 'no road 16', 17: 'special 17 (drivable)',
}


def tag_kind(tag):
    if tag == 0:
        return 'none'
    if tag >= 60:
        return 'fare'          # sub_52fec: passenger/fare location, type = tag-55 (5..8)
    if tag >= 56:
        return 'gate'          # sub_3f7e8: animated-block door keyed on tag-56
    return 'spawn'             # sub_253e8: actor spawner, SPAWN_TABLE[tag]


def find_file(qdir, name):
    """Case-insensitive file lookup (game uses mixed case, CD is upper case)."""
    p = os.path.join(qdir, name)
    if os.path.exists(p):
        return p
    low = name.lower()
    for f in os.listdir(qdir):
        if f.lower() == low:
            return os.path.join(qdir, f)
    raise FileNotFoundError(name)


# ---------------------------------------------------------------------------
# .MAP  (sub_2c0f8)
# ---------------------------------------------------------------------------
def parse_map(data):
    w, h = struct.unpack_from('<HH', data, 0)
    cells = list(struct.unpack_from('<%dH' % (w * h), data, 4))
    assert len(data) == 4 + 2 * w * h
    return w, h, cells


def decode_cell(v):
    return dict(block=v & 0x7f, flag80=(v >> 7) & 1, variant=(v >> 8) & 3, tag=v >> 10)


# ---------------------------------------------------------------------------
# .BLK  (sub_4289c)
# ---------------------------------------------------------------------------
def parse_blk(data):
    ver, n = struct.unpack_from('<HH', data, 0)
    if ver != 1:
        raise ValueError('BLK version %d (game requires 1)' % ver)
    hdr = [struct.unpack_from('<4H', data, 4 + 8 * i) for i in range(n)]
    off = 4 + 8 * n
    blocks = []
    for bi, (nfl, nwl, nsty, nobj) in enumerate(hdr):
        b = dict(index=bi, map_id=bi + 1, n_floors=nfl, n_walls=nwl, style_field=nsty, n_objects=nobj)
        floors = []
        for i in range(nfl):
            r = data[off:off + 18]
            off += 18
            nv = r[4]
            verts = [(struct.unpack('b', r[6 + 3 * k:7 + 3 * k])[0], struct.unpack('b', r[7 + 3 * k:8 + 3 * k])[0], r[8 + 3 * k])
                     for k in range(4)]
            h = struct.unpack('b', r[3:4])[0]
            floors.append(dict(tex_scale=struct.unpack('b', r[0:1])[0], tile=r[1], rot=r[2], height=h,
                               z=h * 4 + 20, nverts=nv, pad5=r[5],
                               verts=[(x, y) for x, y, _ in verts[:nv]],
                               vflags=[f for _, _, f in verts[:nv]], raw=r.hex()))
        walls = []
        for i in range(nwl):
            r = data[off:off + 18]
            off += 18
            ln, ln2 = r[0], r[1]
            dx, dy, hgt, x, y, z, sty, spr = struct.unpack_from('<6hhh', r, 2)
            walls.append(dict(len=ln, len_copy=ln2, dx=dx, dy=dy, height=hgt, x=x, y=y, z_bottom=z,
                              z_top=z - hgt, style_or_set=sty, sprite=spr,
                              per_segment_styles=sty < 0, raw=r.hex()))
        per_copy = nsty // 16
        nst = nsty // 4
        style_tables = []
        for t in range(4):
            tab = [tuple(data[off + 2 * k:off + 2 * k + 2]) for k in range(nst)]
            off += 2 * nst
            style_tables.append(tab)
        objs = []
        for i in range(nobj):
            r = data[off:off + 12]
            off += 12
            x, y, z, page = struct.unpack_from('<4h', r, 0)
            size = struct.unpack_from('<h', r, 10)[0]
            objs.append(dict(x=x, y=y, z=z, page=page, sprite=r[8], b9=r[9], size=size, raw=r.hex()))
        # style index of every floor / wall (the -0x20 counter in sub_4289c)
        cnt = nfl
        for w in walls:
            w['style_index'] = cnt
            cnt += w['len'] if w['per_segment_styles'] else 1
        if per_copy and cnt != per_copy:
            raise ValueError('block %d style count mismatch %d != %d' % (bi, cnt, per_copy))
        main = style_tables[0]
        b.update(floors=floors, walls=walls, objects=objs, styles_per_variant=per_copy,
                 styles=[main[v * per_copy:(v + 1) * per_copy] for v in range(4)] if per_copy else [[], [], [], []],
                 unused_style_tables=[t for t in style_tables[1:]])
        blocks.append(b)
    if off != len(data):
        raise ValueError('BLK trailing data %d/%d' % (off, len(data)))
    return blocks


def wall_segment_styles(block, wall, variant):
    """(set, sprite) for every segment of a wall in a given style variant."""
    st = block['styles'][variant]
    i = wall['style_index']
    if wall['per_segment_styles']:
        return [st[i + k] for k in range(wall['len'])]
    return [st[i]] * wall['len']


# ---------------------------------------------------------------------------
# .BSP  (written, not read, by MAKEBSP sub_3f2b0 while loading the level!)
# ---------------------------------------------------------------------------
def parse_bsp_log(data, blocks):
    """Replay the BSP construction trace.

    For every block (in BLK order) the game builds a BSP tree over its walls+floors and
    writes, per node:  u8 count-of-rejected-splitter-candidates (index of chosen splitter
    in the remaining list), then for a wall splitter 4 big-endian s32 (x, y, nx, ny) with
    the normal scaled by 256, for a floor splitter one big-endian s32 height, then one
    signed byte (+1 / -1) per remaining polygon telling on which side it went.  Empty
    lists produce no output.  We just tokenise it to verify the interpretation.
    """
    pos = 0
    out = []

    def build(polys):
        nonlocal pos
        if not polys:
            return None
        idx = data[pos]
        pos += 1
        if idx >= len(polys):
            # no polygon splits nobody -> "I'm truncating this object" leaf (sub_3f2b0 @0x3f441)
            return dict(kind='truncated', polys=[list(p) for p in polys])
        sp = polys[idx]
        node = dict(kind=sp[0], idx=sp[1])
        if sp[0] == 'wall':
            node['x'], node['y'], node['nx'], node['ny'] = struct.unpack_from('>4i', data, pos)
            pos += 16
        else:
            node['z'] = struct.unpack_from('>i', data, pos)[0]
            pos += 4
        front, back = [], []
        for p in polys:
            if p is sp:
                continue
            s = struct.unpack_from('b', data, pos)[0]
            pos += 1
            # the game prepends to singly linked lists -> order reverses
            (back if s < 0 else front).insert(0, p)
        node['back'] = build(back)
        node['front'] = build(front)
        return node

    for b in blocks:
        # list head = last polygon: walls 0..B-1 then floors, linked backwards
        polys = [('wall', i) for i in range(len(b['walls']))] + [('floor', i) for i in range(len(b['floors']))]
        polys = polys[::-1]
        start = pos
        try:
            tree = build(polys)
        except (IndexError, struct.error):
            return out, pos, False
        out.append(dict(index=b['index'], bytes=pos - start, tree=tree))
    return out, pos, pos == len(data)


# ---------------------------------------------------------------------------
# Text tables
# ---------------------------------------------------------------------------
def parse_csv_tables(text):
    """COLLDAT.DAT / TRIGDAT.DAT (sub_2c6a8): every ',' is followed by a decimal number,
    ':' terminates.  The game concatenates all numbers; city c uses entries
    [c*128, c*128+128) (indexed by map block id 0..127)."""
    vals = []
    i = 0
    while i < len(text):
        ch = text[i]
        if ch == ':':
            break
        if ch == ',':
            m = re.match(r'\d*', text[i + 1:])
            vals.append(int(m.group() or 0))
            i += 1 + len(m.group())
            continue
        i += 1
    return [vals[k:k + 128] for k in range(0, len(vals), 128)]


def parse_texture_dat(data):
    """texture%d.dat (0x2be10): 15 lines of 12 hex digits (+CRLF) = flags of the 12 sprites
    of wall sets 0..14 (0x8f5f8[set*14+sprite]).  bit0 transparent, bit1 double sided,
    bit2 animated, bit3 non-solid."""
    rows = []
    for s in range(15):
        line = data[s * 14:s * 14 + 12]
        rows.append([int(chr(c), 16) if chr(c) in '0123456789ABCDEFabcdef' else 0 for c in line])
    return rows


def parse_floor_dat(data):
    """floor%d.dat (0x2bd9e): 15 digits -> 0x9393e[tile]; bit0 flowing X, bit1 flowing Y."""
    return [c - 0x30 for c in data[:15]]


def parse_obj_dat(text):
    """obj%d.dat (sub_2bc70): one line of digits per object sprite page, until a line
    starting with 'O' (EOF).  digit = collision behaviour of the sprite."""
    pages = []
    for line in text.splitlines():
        if line.startswith('EOF') or line.startswith('O'):
            break
        pages.append([int(c) for c in line.strip() if c.isdigit()])
    return pages


def parse_anim_dat(text):
    """anim%d.dat (sub_35ed0): up to 30 lines 'sDD:SS,FF:SS,FF:...' -> delay DD and 10
    frames (set, sprite); set 99 terminates the frame list."""
    anims = []
    for line in text.splitlines():
        line = line.strip()
        if not line.startswith('s'):
            continue
        parts = line[1:].split(':')
        delay = int(parts[0])
        frames = []
        for p in parts[1:]:
            a, b = p.split(',')
            if int(a) == 99:
                break
            frames.append((int(a), int(b)))
        anims.append(dict(delay=delay, frames=frames))
    return anims


def parse_data_dat(text):
    """data%d.dat (sub_33ee0): ':r:g:b  Depth Shade RGB' (floats 0..1 * 63 -> fog colour
    0x93951/0x93952/0x93955) and ':r:g:b  Poly man RGB' (nearest palette index -> 0x93950)."""
    nums = re.findall(r':\s*([0-9.]+)', text)
    v = [float(x) for x in nums[:6]]
    return dict(depth_shade_rgb=v[0:3], poly_man_rgb=v[3:6],
                depth_shade_vga6=[int(round(x * 63)) for x in v[0:3]])


# ---------------------------------------------------------------------------
# KEMOMAP%d.ZZZ (sub_44a30): 768 byte VGA palette + LZSS (sub_44a90) -> 320x200
# quadrant of a 640x400 Mode-X overview map.  1=TL 2=TR 3=BL 4=BR.
# ---------------------------------------------------------------------------
def lzss_decompress(src):
    out = bytearray()
    i = 0
    n = len(src)
    while i < n:
        flags = src[i]
        i += 1
        for bit in range(8):
            if i >= n:
                break
            if flags & (0x80 >> bit):
                b0, b1 = src[i], src[i + 1]
                i += 2
                dist = (((b0 | ((b1 & 7) << 8)) - 1) & 0x7FF) + 1
                ln = (b1 >> 3) + 3
                s = len(out) - dist
                for k in range(ln):
                    out.append(out[s + k] if s + k >= 0 else 0)
            else:
                out.append(src[i])
                i += 1
    return bytes(out)


def parse_zzz(data):
    pal6 = data[:768]
    pix = lzss_decompress(data[768:])[:64000]
    return pal6, pix


# ---------------------------------------------------------------------------
# Graphics helpers (wall SPR = u8 n, n widths, n heights, raw 8-bit pixels)
# ---------------------------------------------------------------------------
def parse_raw_spr(data):
    n = data[0]
    ws = data[1:1 + n]
    hs = data[1 + n:1 + 2 * n]
    off = 1 + 2 * n
    out = []
    for w, h in zip(ws, hs):
        out.append((w, h, data[off:off + w * h]))
        off += w * h
    if off != len(data):
        return None  # compressed sprite format (object sheets), not handled here
    return out
