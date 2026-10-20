#!/usr/bin/env python3
"""Render Quarantine (1994) city levels to PNG and dump decoded level data to JSON.

usage: python3 -I tools/map2png.py [game_dir] [out_dir]
   defaults: extracted/Q  out/maps

Outputs per city (city, kcity, pcity, jcity, wcity, scity):
  <city>_textured.png   top-down render of the real 3D geometry (floor polygons texture
                        mapped with the city's floor tiles, walls coloured with the mean
                        colour of their wall texture, objects as dots), 32 px per map cell
  <city>_logic.png      schematic: COLLDAT road type per cell + traffic connectivity,
                        TRIGDAT spawn class, map tags (spawners / gates / fare spots)
  <city>_blocks.png     atlas of the 127 block definitions (variant 0), 128 px per block
  <city>.json           every decoded structure (map, blocks, tables, text dat files)
plus kemomap.png / kemomap_districts.png (the full screen overview map).
"""
import json
import os
import sys

import numpy as np
from PIL import Image, ImageDraw, ImageFont

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import qmap  # noqa: E402

try:
    import qimg  # IMAGEX decoder written for the image formats
except Exception:  # pragma: no cover
    qimg = None

BLOCK = 512  # world units per map cell


def vga(p6):
    p = np.asarray(p6, np.uint16).reshape(-1, 3)
    return ((p << 2) | (p >> 4)).astype(np.uint8)


class CityGfx:
    """Floor tiles (5x3 grid of 64x64 in <x>floor.img, cut by sub_33ce0) and mean colours
    of every wall sprite (sets 0..14, 12 sprites of 64x64)."""

    def __init__(self, qdir, ci):
        self.tiles = None
        self.pal = None
        if qimg is not None:
            img = qimg.parse_img(open(qmap.find_file(qdir, qmap.FLOORIMG[ci]), 'rb').read())
            self.pal = vga(img['palette6'])
            pix = img['pixels']
            self.tiles = np.zeros((15, 64, 64), np.uint8)
            for t in range(15):
                r, c = divmod(t, 5)
                self.tiles[t] = pix[r * 64:(r + 1) * 64, c * 64:(c + 1) * 64]
        else:
            self.pal = np.array([[i, i, i] for i in range(256)], np.uint8)
        self.wallcol = {}
        for s, name in enumerate(qmap.WALLSETS[ci][:15]):
            try:
                spr = qmap.parse_raw_spr(open(qmap.find_file(qdir, name), 'rb').read())
            except FileNotFoundError:
                continue
            if not spr:
                continue
            for k, (w, h, px) in enumerate(spr):
                a = np.frombuffer(px, np.uint8)
                a = a[a != 0] if (a != 0).any() else a
                self.wallcol[(s, k)] = tuple(int(v) for v in self.pal[a].mean(axis=0))

    def wall_colour(self, style):
        s, k = style
        if (s, k) in self.wallcol:
            return self.wallcol[(s, k)]
        h = (s * 73 + k * 151) & 0xff
        return (200, 60 + h // 2, 200 - h // 2)


def shade(rgb, z):
    """brighten geometry above ground (z decreases upwards, ground floor z = 20)."""
    f = 1.0 + max(-0.35, min(0.6, (20 - z) / 500.0))
    return np.clip(np.asarray(rgb, np.float32) * f, 0, 255)


def render_block(block, variant, gfx, px):
    """Return an (px, px, 3) uint8 top-down render of one block definition."""
    s = px / BLOCK
    img = np.zeros((px, px, 3), np.float32)
    img[:] = (24, 24, 32)
    # world coords of pixel centres (block local; textures are world aligned and the
    # block size is a multiple of the texture period for tex_scale <= 3)
    c = (np.arange(px) + 0.5) / s
    wx, wy = np.meshgrid(c, c)
    prims = []
    for i, f in enumerate(block['floors']):
        prims.append((f['z'], 0, i, 'f'))
    for i, w in enumerate(block['walls']):
        prims.append((w['z_top'], 1, i, 'w'))
    for i, o in enumerate(block['objects']):
        prims.append((o['z'] - 1, 2, i, 'o'))
    prims.sort(key=lambda p: (-p[0], p[1]))
    pil = None
    for z, _, i, kind in prims:
        if kind == 'f':
            f = block['floors'][i]
            mask = Image.new('L', (px, px), 0)
            poly = [(x * 32 * s, y * 32 * s) for x, y in f['verts']]
            ImageDraw.Draw(mask).polygon(poly, fill=255, outline=255)
            m = np.asarray(mask) > 0
            if not m.any():
                continue
            st = block['styles'][variant][i] if block['styles'][variant] else (0, f['tile'])
            tile = st[1] % 15
            sh = 0 + max(0, f['tex_scale'])
            u = (wx.astype(np.int32) >> sh) & 63
            v = (wy.astype(np.int32) >> sh) & 63
            r = f['rot'] & 3
            for _ in range(r):
                u, v = v, 63 - u
            if gfx.tiles is not None:
                col = gfx.pal[gfx.tiles[tile][v, u]].astype(np.float32)
            else:
                col = np.zeros((px, px, 3), np.float32) + (tile * 16)
            col = shade(col, f['z'])
            img[m] = col[m]
        else:
            if pil is None or True:
                pil = Image.fromarray(img.astype(np.uint8))
                d = ImageDraw.Draw(pil)
            if kind == 'w':
                w = block['walls'][i]
                styles = qmap.wall_segment_styles(block, w, variant) if block['styles'][variant] else [(0, 0)] * w['len']
                lw = max(1, int(round(px / 96)))
                for k in range(w['len']):
                    x0 = (w['x'] + w['dx'] * k) * s
                    y0 = (w['y'] + w['dy'] * k) * s
                    x1 = (w['x'] + w['dx'] * (k + 1)) * s
                    y1 = (w['y'] + w['dy'] * (k + 1)) * s
                    colw = tuple(int(v) for v in shade(gfx.wall_colour(styles[k]), w['z_top']))
                    d.line([(x0, y0), (x1, y1)], fill=colw, width=lw)
            else:
                o = block['objects'][i]
                rr = max(1.0, px / 128)
                x, y = o['x'] * s, o['y'] * s
                h = (o['sprite'] * 47 + o['page'] * 89) & 0xff
                d.ellipse([x - rr, y - rr, x + rr, y + rr], fill=(255, 200 - h // 3, 40 + h // 2), outline=(0, 0, 0))
            img = np.asarray(pil).astype(np.float32)
    return img.astype(np.uint8)


def render_textured(w, h, cells, blocks, gfx, px=32):
    cache = {}
    out = np.zeros((h * px, w * px, 3), np.uint8)
    for cy in range(h):
        for cx in range(w):
            v = cells[cy * w + cx]
            bid = v & 0x7f
            if bid == 0 or bid - 1 >= len(blocks):
                continue
            key = (bid, (v >> 8) & 3)
            if key not in cache:
                cache[key] = render_block(blocks[bid - 1], key[1], gfx, px)
            out[cy * px:(cy + 1) * px, cx * px:(cx + 1) * px] = cache[key]
    return Image.fromarray(out)


def render_atlas(blocks, gfx, px=128, cols=16):
    n = len(blocks)
    rows = (n + cols - 1) // cols
    lab = 12
    im = Image.new('RGB', (cols * px, rows * (px + lab)), (0, 0, 0))
    d = ImageDraw.Draw(im)
    font = ImageFont.load_default()
    for b in blocks:
        r, c = divmod(b['index'], cols)
        tile = Image.fromarray(render_block(b, 0, gfx, px))
        im.paste(tile, (c * px, r * (px + lab) + lab))
        d.text((c * px + 2, r * (px + lab)), 'id %d (blk %d)' % (b['map_id'], b['index']), fill=(255, 255, 0), font=font)
        d.rectangle([c * px, r * (px + lab) + lab, (c + 1) * px - 1, (r + 1) * (px + lab) - 1], outline=(60, 60, 60))
    return im


ROAD_COL = {0: (20, 20, 20), 1: (90, 90, 110), 2: (90, 90, 110), 3: (150, 150, 60), 12: (120, 60, 120),
            13: (35, 45, 35), 14: (60, 100, 140), 15: (35, 45, 55), 16: (35, 55, 45), 17: (140, 90, 50)}
# traffic heading (degrees) -> map dx,dy.  Derived by matching JUNCTIONS against block geometry:
# 0 = +y (down/south on the PNG), 90 = +x (east), 180 = -y, 270 = -x.
DIRS = {0: (0, 1), 90: (1, 0), 180: (0, -1), 270: (-1, 0)}


def road_exits(rt):
    """set of headings a road cell connects to (straight roads: from geometry/type)."""
    if rt in qmap.JUNCTIONS:
        ex = set()
        for hin, outs in zip((0, 90, 180, 270), qmap.JUNCTIONS[rt]):
            for o in outs:
                if o >= 0:
                    ex.add(o)
                    ex.add((hin + 180) % 360)
        return ex
    return set()


def straight_axis(block):
    """1/2 straight roads: guess the axis from the road-coloured floor (tile with largest area)."""
    best = None
    for f in block['floors']:
        xs = [v[0] for v in f['verts']]
        ys = [v[1] for v in f['verts']]
        a = (max(xs) - min(xs)) * (max(ys) - min(ys))
        if best is None or a > best[0]:
            best = (a, max(xs) - min(xs), max(ys) - min(ys))
    return best


def render_logic(w, h, cells, coll, trig, px=24):
    im = Image.new('RGB', (w * px, h * px), (0, 0, 0))
    d = ImageDraw.Draw(im)
    font = ImageFont.load_default()
    for cy in range(h):
        for cx in range(w):
            v = cells[cy * w + cx]
            bid = v & 0x7f
            rt = coll[bid] if coll else 0
            x0, y0 = cx * px, cy * px
            col = ROAD_COL.get(rt, (90, 90, 110) if rt in (1, 2) else (110, 110, 80))
            d.rectangle([x0, y0, x0 + px - 1, y0 + px - 1], fill=col)
            mx, my = x0 + px // 2, y0 + px // 2
            if rt in (1, 2):
                # 1 = N-S (vertical) straight, 2 = E-W (horizontal) straight
                if rt == 2:
                    d.line([(x0, my), (x0 + px, my)], fill=(230, 230, 230), width=2)
                else:
                    d.line([(mx, y0), (mx, y0 + px)], fill=(230, 230, 230), width=2)
            for hd in road_exits(rt):
                dx, dy = DIRS[hd]
                d.line([(mx, my), (mx + dx * px // 2, my + dy * px // 2)], fill=(255, 255, 255), width=2)
            t = trig[bid] if trig else 0
            if t & 1:
                d.rectangle([x0 + 1, y0 + 1, x0 + 4, y0 + 4], fill=(80, 220, 80))
            if t & 2:
                d.rectangle([x0 + px - 5, y0 + 1, x0 + px - 2, y0 + 4], fill=(80, 160, 255))
            tag = v >> 10
            if tag:
                kind = qmap.tag_kind(tag)
                c = {'fare': (40, 255, 40), 'gate': (255, 255, 0), 'spawn': (255, 70, 70)}[kind]
                d.rectangle([x0 + 3, y0 + px - 13, x0 + px - 4, y0 + px - 2], fill=(0, 0, 0))
                d.text((x0 + 4, y0 + px - 14), str(tag), fill=c, font=font)
    # grid every 8 cells
    for gx in range(0, w, 8):
        d.line([(gx * px, 0), (gx * px, h * px)], fill=(70, 0, 0))
    for gy in range(0, h, 8):
        d.line([(0, gy * px), (w * px, gy * px)], fill=(70, 0, 0))
    return im


def jsonable(o):
    if isinstance(o, dict):
        return {k: jsonable(v) for k, v in o.items()}
    if isinstance(o, (list, tuple)):
        return [jsonable(v) for v in o]
    return o


def load_text(qdir, name):
    try:
        return open(qmap.find_file(qdir, name), 'rb').read().decode('latin1')
    except FileNotFoundError:
        return None


def process_city(qdir, outdir, ci, coll_all, trig_all, do_png=True):
    name = qmap.CITIES[ci]
    w, h, cells = qmap.parse_map(open(qmap.find_file(qdir, name + '.map'), 'rb').read())
    blocks = qmap.parse_blk(open(qmap.find_file(qdir, name + '.blk'), 'rb').read())
    bsp = open(qmap.find_file(qdir, name + '.bsp'), 'rb').read()
    trees, used, exact = qmap.parse_bsp_log(bsp, blocks)
    coll = coll_all[ci] if ci < len(coll_all) else None
    trig = trig_all[ci] if ci < len(trig_all) else None
    anim_blocks = dict(qmap.ANIMATED_BLOCKS[ci])
    for b in blocks:
        b['road_type'] = coll[b['map_id']] if coll and b['map_id'] < 128 else None
        b['road_type_name'] = qmap.ROAD_TYPE_NAMES.get(b['road_type'])
        b['spawn_class'] = trig[b['map_id']] if trig and b['map_id'] < 128 else None
        b['geometry_anim_script'] = anim_blocks.get(b['index'])
    tags = []
    for i, v in enumerate(cells):
        if v >> 10:
            t = v >> 10
            e = dict(x=i % w, y=i // w, tag=t, kind=qmap.tag_kind(t))
            if e['kind'] == 'spawn':
                fn, var, hi = qmap.SPAWN_TABLE[t]
                e.update(actor_init=hex(fn), variant=var)
            elif e['kind'] == 'fare':
                e['fare_type'] = t - 0x37
            elif e['kind'] == 'gate':
                e['gate_id'] = t - 0x38
            tags.append(e)
    dat = {}
    t = open(qmap.find_file(qdir, 'texture%d.dat' % ci), 'rb').read()
    dat['texture_flags'] = qmap.parse_texture_dat(t)
    dat['floor_flags'] = qmap.parse_floor_dat(open(qmap.find_file(qdir, 'floor%d.dat' % ci), 'rb').read())
    dat['object_behaviour_pages'] = qmap.parse_obj_dat(load_text(qdir, 'obj%d.dat' % ci))
    dat['texture_anims'] = qmap.parse_anim_dat(load_text(qdir, 'anim%d.dat' % ci))
    dat['depth_shade'] = qmap.parse_data_dat(load_text(qdir, 'data%d.dat' % ci))
    js = dict(
        city_index=ci, name=name,
        files=dict(map=name + '.map', blk=name + '.blk', bsp=name + '.bsp',
                   floor_img=qmap.FLOORIMG[ci], sky_img=qmap.SKYIMG[ci], sprite_sets=qmap.WALLSETS[ci]),
        map=dict(width=w, height=h, cell_size_world=BLOCK,
                 overview_origin_px=qmap.OVERVIEW_ORIGIN[ci],
                 rows=[cells[y * w:(y + 1) * w] for y in range(h)],
                 block_ids=[[v & 0x7f for v in cells[y * w:(y + 1) * w]] for y in range(h)],
                 variants=[[(v >> 8) & 3 for v in cells[y * w:(y + 1) * w]] for y in range(h)],
                 tags=tags),
        road_types=coll, spawn_classes=trig,
        bsp_log=dict(bytes_total=len(bsp), bytes_matching_current_blk=used, exact=exact),
        dat=dat,
        blocks=blocks,
    )
    if ci == 5:
        js['scity_entry_cells_from_district'] = qmap.SCITY_ENTRY
    with open(os.path.join(outdir, name + '.json'), 'w') as f:
        json.dump(jsonable(js), f, separators=(',', ':'))
    if do_png:
        gfx = CityGfx(qdir, ci)
        render_textured(w, h, cells, blocks, gfx).save(os.path.join(outdir, name + '_textured.png'))
        render_logic(w, h, cells, coll, trig).save(os.path.join(outdir, name + '_logic.png'))
        render_atlas(blocks, gfx).save(os.path.join(outdir, name + '_blocks.png'))
    return w, h, len(tags), used, len(bsp), exact


def render_overview(qdir, outdir):
    big = np.zeros((400, 640, 3), np.uint8)
    for q in range(4):
        pal6, pix = qmap.parse_zzz(open(qmap.find_file(qdir, 'kemomap%d.zzz' % (q + 1)), 'rb').read())
        pal = vga(np.frombuffer(pal6, np.uint8))
        a = pal[np.frombuffer(pix, np.uint8).reshape(200, 320)]
        r, c = divmod(q, 2)
        big[r * 200:(r + 1) * 200, c * 320:(c + 1) * 320] = a
    im = Image.fromarray(big)
    im.save(os.path.join(outdir, 'kemomap.png'))
    d = ImageDraw.Draw(im)
    for ci in range(5):
        w, h, _ = qmap.parse_map(open(qmap.find_file(qdir, qmap.CITIES[ci] + '.map'), 'rb').read())
        ox, oy = qmap.OVERVIEW_ORIGIN[ci]
        d.rectangle([ox, oy, ox + 2 * w, oy + 2 * h], outline=(255, 0, 255))
        d.text((ox + 3, oy + 3), qmap.CITIES[ci], fill=(255, 0, 255))
    im.save(os.path.join(outdir, 'kemomap_districts.png'))


def main():
    qdir = sys.argv[1] if len(sys.argv) > 1 else 'extracted/Q'
    outdir = sys.argv[2] if len(sys.argv) > 2 else 'out/maps'
    only = sys.argv[3:] if len(sys.argv) > 3 else None
    os.makedirs(outdir, exist_ok=True)
    coll_all = qmap.parse_csv_tables(load_text(qdir, 'colldat.dat'))
    trig_all = qmap.parse_csv_tables(load_text(qdir, 'trigdat.dat'))
    for ci, name in enumerate(qmap.CITIES):
        if only and name not in only:
            continue
        print(name, process_city(qdir, outdir, ci, coll_all, trig_all))
    render_overview(qdir, outdir)


if __name__ == '__main__':
    main()
