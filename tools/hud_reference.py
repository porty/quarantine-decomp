#!/usr/bin/env python3
"""Build out/images/hud_reference.png: the driving-mode (hud_mode 2) cockpit as the
game composes it, with every HUD element outlined, numbered and listed.

  python3 -I tools/hud_reference.py [extracted/Q] [out/images/hud_reference.png]

Composition (see notes/cockpit_hud_spec.md):
  * CAB.IMG with the zone palette (FLOOR.IMG = zone 0); colour 0 = windscreen,
    shown here as a dark blue so the see-through area is visible.
  * Example values drawn with the real sprites at the real positions
    (mx_blit / mx_blit3 = opaque, mx_blit_t / mx_blit3_t = colour 0 skipped).
  * HUD panel coordinates (VGA offset 0) are panel-relative y + 150.
It also prints the view-mask bounds computed from CAB.IMG.
"""
import sys
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw, ImageFont

sys.path.insert(0, str(Path(__file__).resolve().parent))
import qimg  # noqa: E402
from spr2png import parse_spr, frame_to_2d  # noqa: E402

ROOT = Path(__file__).resolve().parent.parent
SRC = Path(sys.argv[1]) if len(sys.argv) > 1 else ROOT / 'extracted' / 'Q'
OUT = Path(sys.argv[2]) if len(sys.argv) > 2 else ROOT / 'out' / 'images' / 'hud_reference.png'
PANEL_Y = 150          # split-screen line: HUD panel rows 0..49 appear at screen rows 150..199
SCALE = 3


def img(name):
    return qimg.parse_img((SRC / name).read_bytes())


def spr(name):
    frames = parse_spr((SRC / name).read_bytes())
    return [frame_to_2d(w, h, px, 'planar') for (w, h, px) in frames]


SPR = {n: spr(n + '.SPR') for n in
       ('CABFONT', 'FONT2', 'WAYP2', 'RADAR2', 'WHEELSPR', 'WRADAR11', 'OW11')}

cab = img('CAB.IMG')['pixels'].copy()
pal6 = img('FLOOR.IMG')['palette6']
pal = qimg.vga6_to_rgb8(pal6)
screen = cab.copy()


def blit(name, frame, x, y, transparent=False, panel=False):
    """Mode X blit: (x, y) is the top-left; panel=True for HUD-panel (0xa0000) coords."""
    f = SPR[name][frame]
    h, w = f.shape
    y0 = y + (PANEL_Y if panel else 0)
    dst = screen[y0:y0 + h, x:x + w]
    src = f[:dst.shape[0], :dst.shape[1]]
    if transparent:
        m = src != 0
        dst[m] = src[m]
    else:
        dst[:] = src
    return (x, y0, x + w, y0 + h)


def font2(text, x, y):
    """font2_draw_string: glyph = FONT2 frame c-0x20, opaque, advance 4 (panel coords)."""
    x0 = x
    for c in text:
        blit('FONT2', ord(c) - 0x20, x, y, panel=True)
        x += 4
    return (x0, y + PANEL_Y, x, y + PANEL_Y + 5)


# ---- view mask bounds (build_view_mask_spans rule, renderer_spec.md §9) ----
def mask_bounds(pic):
    ymin = ymax = 100
    for p in range(4):
        run_copy = False
        for y in range(200):
            for x in range(p, 320, 4):
                see = pic[y, x] == 0
                if see and not run_copy:
                    ymax = max(ymax, y)
                    run_copy = True
                elif not see and run_copy:
                    ymin = min(ymin, y)
                    run_copy = False
        if run_copy:
            ymax = 200
    return ymin, ymax


# ---------------------------------------------------------------------------
# Example dynamic content (values chosen for illustration)
# ---------------------------------------------------------------------------
boxes = []      # (rect, label)


def add(rect, label):
    boxes.append((rect, label))


# weapon overlay of a level-1 front gun (sub_2c530, mx_blit3_t) -- part of the mask
add(blit('OW11', 0, 138, 40, transparent=True), 'OW11 front gun overlay (lvl1) @138,40 [mx_blit3_t]')
add((4, 0, 52, 45), 'passenger porthole: CAB colour-79 circle / WAYP2#32 @4,0 + MONI @8,8')
# top cockpit, drawn into all 3 pages (mx_blit3) or the back page (mx_blit)
add(blit('WRADAR11', 0, 76, 18), 'weapon icon WRADARsl @76,18 (3 pages)')
for i, d in enumerate((1, 2, 0)):
    r = blit('CABFONT', 13 + d, 104 + 4 * i, 11)
add((104, 11, 116, 16), 'ammo 3 digits CABFONT 13+d / red 23+d @104,108,112 y11')
add(blit('CABFONT', 128 + 16, 138, 11), 'heading strip CABFONT 128..159 @138,11')
add(blit('RADAR2', 11, 176, 3), 'radar screen RADAR2#11 @176,3 (+blips 8/9/10)')
blit('RADAR2', 9, 197 + 5, 16 - 6, transparent=True)
blit('RADAR2', 8, 197 - 8, 16 + 4, transparent=True)
blit('RADAR2', 10, 197, 16)
add(blit('RADAR2', 1, 240, 5), 'armour type RADAR2 0..3 (red 4..7) @240,5')
for i, d in enumerate((0, 8, 0)):
    blit('CABFONT', d, 272 + 4 * i, 28)
add((272, 28, 284, 33), 'armour value CABFONT 0..9 @272,276,280 y28')
blit('CABFONT', 84, 265, 6)
blit('CABFONT', 54 + 9, 273, 6)
blit('CABFONT', 54 + 5, 282, 6)
add((265, 6, 290, 15), 'hull % CABFONT 54/64/74+d (8x9) @265,273,282 y6')
for i, d in enumerate((2, 5, 0)):
    blit('CABFONT', 34 + d, 178 + 8 * i, 144)
add((178, 144, 198, 150), 'special count 0x915e4 CABFONT 34+d (44+d roll) @178,186,194 y144')
for i, d in enumerate((4, 2)):
    blit('CABFONT', 23 + d, 126 + 8 * i, 142)
add((126, 142, 138, 147), 'battery 0x92594 CABFONT 23+d (white 160+d) @126,134 y142')
# HUD panel (panel-relative y)
add(blit('WHEELSPR', 3, 89, 3, transparent=True, panel=True), 'steering WHEELSPR 0..6 @89,3p [mx_blit_t]')
add(blit('CABFONT', 11, 10, 10, panel=True), '$ CABFONT 11 @10,10p')
for i, d in enumerate((0, 1, 2, 5, 0)):
    blit('CABFONT', d, 17 + 6 * i, 11, panel=True)
add((17, 161, 45, 166), 'money/fare 5 digits CABFONT 0..9 @17+6i,11p')
for x, f in ((16, 23 + 0), (22, 23 + 2), (28, 10), (34, 23 + 3), (40, 23 + 0)):
    blit('CABFONT', f, x, 19, panel=True)
add((16, 169, 44, 174), 'fare timer MM:SS CABFONT red 23+d / idle 0 @16,22,(28 :),34,40 y19p')
add(blit('CABFONT', 3, 34, 30, panel=True), 'CD track digit CABFONT 0..9 @34,30p')
add(blit('WAYP2', 33 + 2, 66, 31, panel=True), 'nitro WAYP2 33..36 @66,31p')
add(font2('PASSENGER PICKUP   ', 4, 42), 'ticker 19 chars FONT2 @4+4i,42p')
ARROWS = [(280, 7), (293, 13), (302, 21), (293, 34), (280, 40), (266, 34), (256, 21), (266, 13)]
for i, (x, y) in enumerate(ARROWS):
    blit('WAYP2', i if i == 1 else 8 + i, x, y, panel=True)
add((256, 157, 314, 198), 'target arrows WAYP2 0..7 lit / 8..15 dim (8 positions)')
add(font2('PICK  UP', 270, 22), 'mode label FONT2 8 chars @270,22p')
for x, f in ((270, 22 + 0), (274, 22 + 1), (278, 21), (282, 22 + 4), (286, 22 + 2)):
    blit('WAYP2', f, x, 28, panel=True)
add((270, 178, 290, 183), 'distance dd.dd WAYP2 22+d, "." 21 @270..286,28p')

ymin, ymax = mask_bounds(cab)
print(f'CAB.IMG view mask bounds (no weapon overlays): ymin={ymin} ymax={ymax}')
ow = cab.copy()
f = SPR['OW11'][0]
sub = ow[40:40 + f.shape[0], 138:138 + f.shape[1]]
sub[f != 0] = f[f != 0]
print(f'with OW11 lvl-1 front-gun overlay: ymin/ymax={mask_bounds(ow)}, '
      f'see-through pixels {int((cab == 0).sum())} -> {int((ow == 0).sum())}')

# ---------------------------------------------------------------------------
# Render
# ---------------------------------------------------------------------------
rgb = pal[screen]
rgb[screen == 0] = (16, 24, 72)          # see-through (colour 0) shown dark blue
base = Image.fromarray(rgb, 'RGB').resize((320 * SCALE, 200 * SCALE), Image.NEAREST)
LEG_W = 620
out = Image.new('RGB', (320 * SCALE + LEG_W, 200 * SCALE + 54), (24, 24, 24))
out.paste(base, (0, 0))
d = ImageDraw.Draw(out)
try:
    font = ImageFont.truetype('/usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf', 13)
    small = ImageFont.truetype('/usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf', 11)
except OSError:
    font = small = ImageFont.load_default()

COLS = [(255, 80, 80), (80, 255, 80), (90, 160, 255), (255, 220, 60), (255, 120, 255),
        (60, 240, 240), (255, 160, 60), (200, 200, 200)]

# structural lines
for yy, txt, col in ((37, 'row 37 = view_ymin', (0, 255, 255)),
                     (149, 'row 149 = view_ymax (last see-through row)', (0, 255, 255)),
                     (150, 'row 150: split line (line compare 299) - HUD panel below = VGA 0..0xF9F', (255, 255, 255))):
    d.line([(0, yy * SCALE), (320 * SCALE, yy * SCALE)], fill=col, width=1)
    d.text((320 * SCALE - 34, yy * SCALE + (-12 if yy == 149 else 2)), f'y{yy}', fill=col, font=small)
d.text((4, 60 * SCALE), 'colour 0 = see-through: 3D view (offscreen_buf) blitted via mask spans',
       fill=(180, 200, 255), font=font)

for i, ((x0, y0, x1, y1), label) in enumerate(boxes):
    c = COLS[i % len(COLS)]
    d.rectangle([x0 * SCALE, y0 * SCALE, x1 * SCALE - 1, y1 * SCALE - 1], outline=c, width=2)
    d.text((x0 * SCALE + 2, y0 * SCALE + 1), str(i + 1), fill=c, font=font)
    ly = 8 + i * 22
    d.text((320 * SCALE + 10, ly), f'{i + 1:2d} {label}', fill=c, font=small)
    d.text((320 * SCALE + 10, ly + 10),
           f'    screen x{x0}..{x1 - 1} y{y0}..{y1 - 1}', fill=(150, 150, 150), font=small)

d.text((4, 200 * SCALE + 34),
       'Lines: y37 = view_ymin (first see-through row), y149 = last see-through row (view_ymax), '
       'y150 = split line (CRTC line compare 299); below it the HUD panel = VGA offset 0..0xF9F.',
       fill=(0, 255, 255), font=small)
d.text((4, 200 * SCALE + 6),
       'CAB.IMG + zone palette (FLOOR.IMG). Rows 0-149: back page (3 Mode X pages), rows 150-199: '
       'fixed HUD panel = CAB rows 150-199.  "p" = panel-relative y (+150).  Values are examples.',
       fill=(220, 220, 220), font=small)
d.text((4, 200 * SCALE + 20),
       'Opaque: mx_blit/mx_blit3.  Transparent (colour 0 skipped): mx_blit_t/mx_blit3_t.  '
       'See notes/cockpit_hud_spec.md.', fill=(220, 220, 220), font=small)
OUT.parent.mkdir(parents=True, exist_ok=True)
out.save(OUT)
print('wrote', OUT)
