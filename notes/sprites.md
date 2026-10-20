# Quarantine – `.SPR` sprite banks

Converter: `python3 -I tools/spr2png.py [extracted/Q] [out/sprites] [--only NAME..] [--palette X.IMG] [--scale N]`
Output: `out/sprites/<NAME>.png` (one contact sheet per file, frames labelled `index:WxH`, 2x scale,
transparent colour 0 shown as purple cell background) and `out/sprites/index.csv`
(file, frame count, pixel order, palette, frame sizes). `GUN1.NEW` -> `GUN1_NEW.png`.
Function names: `tools/names_spr.txt`, annotated listing `out/obj1_annot_spr.asm`.
Helper: `tools/spr_dd.py ADDR COUNT` dumps data-object dwords and the strings they point at.

## 1. File format (one format for all 366 `.SPR` files and `GUN1.NEW`)

| off | size | meaning |
|---|---|---|
| 0 | 1 | `n` = number of frames (1..170) |
| 1 | 2·n | per frame: `u8 w`, `u8 h` (pixels) |
| 1+2n | Σ w·h | pixel data, frames stored back to back, 1 byte = palette index, no padding, no compression |

There is no magic, no offsets table and no RLE. Every file's size is exactly `1 + 2n + Σ w·h`
(verified for all 367 files). Max file 59 570 bytes, so the in-memory 16-bit offsets always fit.
Colour index **0 = transparent** in every drawer that supports transparency.

The pixel *order* differs. The file does not record it; it depends on the loader and drawer the
game uses for that file:

* **linear** – row-major, `pix[y*w + x]`. Used by everything drawn in the 3D view (walls, map
  objects, vehicles, pedestrians, projectiles, explosions) and by `FONT.SPR`, `WAVE.SPR`.
* **planar** – VGA Mode X plane order: 4 blocks, block `p` holds columns `p, p+4, p+8, …`, each
  block is `h` rows of `w/4` bytes: `pix[p*h*(w/4) + y*(w/4) + x/4]` with `p = x & 3`.
  All planar sprites have `w % 4 == 0`. Used by the HUD, menu and shop graphics that go through
  the Mode X blitters (`mx_blit*`).

A pixel-continuity check (comparing neighbour differences for both decodings) agrees with this
code-derived split for every file that has non-trivial content. The only ambiguous ones are
all-zero BODA frames and three small radar icons.

### In-memory form (after loading)

The loaders read the 2-byte size entries into a 4-byte header table:

```
u8 n
n x { u8 a; u8 b; u16 off }    off = byte offset of the frame's pixels from the start of the buffer
pixels
```

* Raw loaders (`spr_load_raw` 0x32c10, `spr_load_raw_into` 0x32d2c): `a=w, b=h`, pixels unchanged
  (planar files, plus `WAVE.SPR` and the second `FONT.SPR` copy).
* Transposing loaders (`spr_load_colmajor` 0x32e38, `spr_load_colmajor_into` 0x3305c): each frame is
  copied to the scratch buffer `[0x93340]` and written back **column-major** (`pix[x*h + y]`). `a` and
  `b` are swapped, so `a = h` (bytes per column), `b = w` (number of columns). The raycaster's scaled
  column drawer then reads each column as a contiguous run.
* The `_into` variants write to the pointer already in `*edx` (a pool pointer: `[0x9334c]` walls,
  `[0x93330]` vehicles, `[0x93338]` peds, `[0x93334]` weapons) and return the byte size so the caller
  can advance the pool. The plain variants `malloc` (`sub_53d33`) and store the pointer in `*edx`.
* All four open the file with mode string 0x82b0c (`sub_53302`) and read it with `sub_53398`.

## 2. Which files use which loader, pixel order and palette

Palette = the IMG whose palette is in the DAC when the sprite is shown. The 768-byte IMG palette
is at offset 0x0D (see notes/images.md; the game keeps component>>2). In-game palette =
the zone's `*FLOOR.IMG` (loaded into 0x92dc0). Indices 0-79 and 91-175 are the same in all zones,
so `FLOOR.IMG` is correct for every in-game sprite. Walls/objects use their own zone's floor
palette, which matters for indices 80-90 and 176-255.

| files | loader / call site | order | dest pointer | palette | drawn by |
|---|---|---|---|---|---|
| `WALL1-15`, `OBJECTS` (zone 0 CITY), `KWALL1-15`,`KOBJECTS` (1), `PWALL1-6`,`POBJECT1-9` (2), `JWALL1-15`,`JOBJECTS` (3), `WWALL…` (4), `SWALL…` (5) | `level_load_walls` 0x2bd40 → `spr_load_colmajor_into`; names table 0x864e8 + zone·64 (16 entries) | linear | 0x8f598[16] (slot 15 = objects; PCITY: slots 6..15 = pobject1-9, 9 twice) | `FLOOR/KFLOOR/PFLOOR/JFLOOR/WFLOOR/SFLOOR.IMG` | `wall_draw_span` 0x3c0bc, `wall_draw_multi` 0x3c514; objects via `obj_draw_world` 0x42730 |
| Vehicles: `PUMTFR1, BOSSGUY1/2, CYCTSPR, 4X4SPR1, CYCTWIN, MAKOCAM, BTANKER1/2, CUBVSPR1/2, CAB1SPR, COMPSPR, OFF2, SPINSPR1/2, BLIMSPR1/2, FALCSPR, CHOPSPR1, RMBKSPR, NOMTSPR, TARGSPR1/2, YZBKSPR, MONSTSPR, JITNSPR` | `level_load_actors` 0x2c1dc → `spr_load_colmajor_into`; 21 lists at 0x86848 → {name, &ptr} pairs (0x866c8..), loaded only for vehicle types present on the map | linear | 0x8f520..0x8f588 | FLOOR | `actor_draw` 0x2da48 |
| Pedestrians: `PEDH1-4` (zones 0,1,5), `PEDK1-3`+`PEDH4`+`HOVRSET` (zones 2,4), `PEDL1-3`+`PEDH4`+`SLUMLORD` (zone 3) | same, per-zone lists 0x86924[zone] | linear | 0x933ac..0x933bc | FLOOR | `actor_draw` |
| `EXPLO, BLAMMOG, FIRE, SHAD8DK, UZISPR, DAMAGE, EFFECTS, EPLASMA, EMISSILE, ETRACERS, EMINES, MINEWALK, CITYOBJ, CITYGUN, MFLASH, SPIKE` | `load_effect_sprites` 0x2c328 → `spr_load_colmajor` | linear | see 0x2c328 (e.g. explo→0x933d0, uzispr→0x8f760) | FLOOR | `actor_draw` / `spr_draw_scaled_c[_flip]` |
| `FONT` | `font_load` 0x3d398: colmajor → 0x9de64 (+ unused raw copy → 0x9de60); also raw at 0x4a22c (intro text) | linear | 0x9de64 | FLOOR | `font_draw_string` 0x3d418 (char c → frame c-0x20, advance = w) |
| `UZISPR2, WHEELSPR, CABFONT, FONT2, WAYP2, RADAR2` | 0x2c328 → `spr_load_raw` | planar | 0x8f764, 0x93360, 0x93354, 0x93364, 0x8f5d8, 0x93348 | FLOOR | `mx_blit_t` / `mx_blit` |
| `WRADAR11..52` (weapon radar icons) | `load_radar_icons` 0x2c2c4 → `spr_load_raw_into`; table 0x8693c (5 per weapon slot) | planar | 0x93388[5] | FLOOR | mx_blit* |
| `OW11..OW52` (cockpit weapon overlays) | `load_weapon_sprites` 0x2c484; table 0x86d00 → lists of 16-byte entries {name, packed x/y, ?, &ptr}; first entry raw | planar | 0x8f710.. | FLOOR | `mx_blit_t` (e.g. 0x1446f) |
| `OW61`, `CANNON1/4, PLASMA1-4, MISSILE1-3, MINE1-4, GUN1` (projectiles) | same table, other entries (and slot 5) → `spr_load_colmajor_into` | linear | 0x8f724, 0x8f738.. | FLOOR | 3D (`actor_draw`) |
| `MONI0001-14`, `PACK0001-14` | `load_passenger_sprites` 0x2c898 → `spr_load_raw_into`; tables 0x86dac / 0x86de4 indexed via 0x86e54 | planar | 0x8e8a0, 0x8e8a4 | FLOOR | `mx_blit_t` 0x500c7, `mx_blit640_t` 0x50dc4 |
| `TOSS0001-14` | same → `spr_load_colmajor_into` (table 0x86e1c) | linear | 0x8e8a8 | FLOOR | 3D |
| `WAVE` | 0x31bc7 → `spr_load_raw_into` | linear (row-major) | 0x8ed40 | FLOOR | `wave_draw` 0x3e88c (samples every 4th pixel per plane) |
| `CWICON1-4, INAMES, RICONS, BFONT1-4` | bay/shop code 0x10efc.. → `spr_load_raw_into` | planar | – | `WEAPKING.IMG` (= `REPAIRMA.IMG` palette) | mx_blit* |
| `EFONT1` (+`CWICON3`) | 0x12d8d | planar | – | `BAYL0001.IMG` | mx_blit* |
| `BODA1..102` (4-frame body views) | `boda_draw` 0x44ee0 (`"boda%d.spr"`) → `spr_load_raw_into` | planar | stack | WEAPKING (best visual match; drawn from bay/shop code) | `mx_blit640_t` |
| `OPTIONC` | 0x2ab1d | planar | – | `OPTION.IMG` | mx_blit* |
| `SAVEFONT, ASKFONT` | 0x47033/0x47050 | planar | – | `SAVESCR.IMG` | mx_blit* |
| `COPYFONT` | 0x47c8e | planar | – | `COPY.IMG` | mx_blit* |
| `MAPICONS` | 0x50668 | planar | 0x9339c | FLOOR | mx_blit* |

Files the code never loads: `KWALL.SPR`, `KWALL0.SPR` (old K-zone walls, 12×64×64), `BOSSGUY3.SPR`
(vehicle and parts), `GUN1.NEW` (11×16 variant of `GUN1.SPR`), and `OW41.SPR`. The table asks for
`"owl41.spr"` (typo), so that open fails. The converter decodes the unused files as linear, except
`OW41`, which is planar like the other OW files.
`MISSIL0-4.IMG` are not graphics. They are text mission scripts (`:` / `,`-separated numbers) read
by 0x454e8 (`"missil%d.img"`).

Wall files are always 12 frames of 64×64 (`49177 = 1 + 24 + 12·4096`). Per-frame flags come from
`TEXTURE<zone>.DAT`: 15 text lines of 12 digits (row = wall file 1..15, column = frame). They are
read as 14-byte records (12 digits + CRLF) into 0x8f5f8 + row·14. Flag bits: bit0 = transparent
(the renderer uses `col_draw_transparent`, so colour 0 shows through), bit1 = double sided,
bit2 = animated. In the wall sheets, transparent frames are tagged `T`. Wall references
(0x99350 map style table) are pairs `(wall file slot 0..15, frame 0..11)`.

Typical frame sets: vehicles have 9 frames, rotation views from front (0) through side (4) to rear (8).
The other side is drawn mirrored (flag 0x40 → `spr_draw_scaled_c_flip`). Pedestrians have ~31-34 walk
and death frames.
Fonts: `FONT` has 96 glyphs for ASCII 0x20..0x7f. `CABFONT/BFONT*/EFONT1/FONT2/MAPICONS` use 4×5 glyphs.

## 3. Renderer and drawing routines

The 3D view is drawn into an off-screen **planar** buffer (`[0x93370]`: 4 planes of 0x3e80 bytes,
80 bytes/row, 320×200). It is copied to VGA by 0x390f0 (`*0x932d8`). HUD/menu graphics are blitted
straight into VGA memory (0xa0000, or the 3-page variants at 0xa0fa0) or into the `[0x8a040]` buffer.

| addr | name | description |
|---|---|---|
| 0x3d224 / 0x3d16e | render_set_funcptrs | sets `*0x932dc=0x36134, *0x932e4=0x3b9c0, *0x932c0=0x3bc0c, *0x932d8=0x390f0, *0x932d4=0x39300, *0x932e8=0x3c514` |
| 0x3cf54 | spr_draw_scaled_tl | `eax`=sprite buffer, `edx`=dest, `ebx`=frame, `ecx`=x, stack: y, scale (0x100 = 1:1), shade level → colormap `0x929a0[shade]` (or `[0x93ae0]`) + row·256. Calls `*0x932e4` |
| 0x3cfdc | spr_draw_scaled_c | same but x,y are the centre |
| 0x3d0a0 | spr_draw_scaled_c_flip | centred, horizontally mirrored (`*0x932c0`) |
| 0x3b9c0 | spr_scale_blit | `eax`=column-major pixels, `edx`=planar dest, `ebx`=src column height, `ecx`=src columns, stack: x, y, dst w, dst h. Clips to the view window (0x88cbc..0x88cc2), uses a 22.10 fixed-point step, walks columns and calls `col_draw_transparent` once per column |
| 0x3bc0c | spr_scale_blit_flip | same, columns walked backwards |
| 0x397e0 | col_draw_opaque | jumps into an unrolled column loop (entry table 0x897c8; temporarily patches `ret` at the end row): `al = colormap[src[v>>10]]; dst[row*80] = al` |
| 0x39843 | col_draw_transparent | same with `or al,al; je skip` (entry table 0x89ae8 → code at 0x3a778): colour 0 skipped |
| 0x3c0bc | wall_draw_span | textured wall run. `eax`=frame pixels (column-major 64×64); the texture flag bit0 selects 0x39843 or 0x397e0 into `*0x932c4`. Called from `wall_draw_segment` 0x41d9c with `0x8f598[slot]` + frame offset |
| 0x3c514 | wall_draw_multi | wall run with a list of per-column texture pointers (`sub_42258`) |
| 0x42730 | obj_draw_world | projects a map object: scale = k/z, fog colormap `0x929c0[min(z',63)]`, bottom-anchored, `*0x932e4` |
| 0x2da48 | actor_draw | actor record: +0x10 sprite ptr, +0x11 frame, +0x14 flags (0x80 composite list of 8-byte parts {&sprite, frame, dx, dy}, 0x40 mirrored, low 5 bits = part count), +0x15 shade |
| 0x3d418 | font_draw_string | text with `FONT.SPR` |
| 0x3d934 | font2_draw_string | text with `FONT2.SPR` via `mx_blit` |
| 0x3e88c | wave_draw | `WAVE.SPR` water strip |
| 0x44ee0 | boda_draw | loads/draws a sequence of `bodaN.spr` |

### Mode X blitters (hand-written asm, 0x232cc..0x23767)
Common interface: `eax` = x, `edx` = y | frame<<8 (80-byte variants) or y | frame<<10 (160-byte
variants), `ebx` = dest base (`0xa0000` or a planar buffer), `ecx` = sprite buffer (raw-loaded).
They read `w/4` and `h` from the 4-byte header entry and `off`. Then, for each of the 4 planes
(map mask `0x11 << (x&3)` rotated, port 0x3c4/0x3c5), they copy `h` rows of `w/4` bytes. That is why
these files are stored in planar order.

| addr | name | variant |
|---|---|---|
| 0x232cc | mx_blit_t | transparent (0 skipped), 80 bytes/row |
| 0x23361 | mx_blit640_t | transparent, 160 bytes/row (640-wide virtual screen) |
| 0x233f9 | mx_blit640_mask | 160 B/row, sets/clears bit 7 of the dest where sprite ≠ 0 (GC read map via 0x85c64) |
| 0x234bc | mx_blit | opaque (`rep movsw`), 80 B/row – most used (80 call sites) |
| 0x23552 | mx_blit640 | opaque, 160 B/row |
| 0x235eb | mx_blit3_t | transparent, writes 3 pages (dest 0xa0fa0, +0x3e80, +0x7d00) |
| 0x23690 | mx_blit3 | opaque, 3 pages |

## 4. Palette notes / caveats
* Colour 0 in the zone palettes is black, so opaque wall textures that contain 0 render black.
  The converter shows 0 as the purple cell background everywhere except opaque wall frames.
* Index 176 is magenta in `FLOOR.IMG` (zone floor range). Sprites rarely use it.
* The shop/bay palette for `CWICON*/INAMES/RICONS/BFONT*/BODA*` was picked by visual match
  (WEAPKING.IMG = REPAIRMA.IMG palette). BAYS/CAB palettes give wrong colours for these. Override
  with `--palette` if needed.
