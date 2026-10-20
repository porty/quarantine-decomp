# Quarantine – full-screen images, palettes, KPG/ZZZ/FLI animations

All addresses are linear addresses in SKIPIT.EXE (obj1 code @0x10000, obj3 data @0x80000).
Function names below are in `tools/names_img.txt`; annotated listing: `out/obj1_annot_img.asm`.

Tools (run from the project root):

| tool | what it does |
|---|---|
| `tools/qimg.py` | library: IMG (GIF) decoder written to match the game's reader, LZSS decompressor, KPG delta player, 6->8 bit palette expansion |
| `python3 -I tools/img2png.py extracted/Q out/images` | every IMG -> `out/images/img/*.png`, floor tiles, sky strips, KEMOMAP*.ZZZ, all palettes |
| `python3 -I tools/kpg2png.py extracted/Q out/images` | 4 KPG animations -> `out/images/kpg/<NAME>/fNN.png` + `<NAME>.gif` |
| `python3 -I tools/fli2media.py extracted/Q out/images/fli` | FLI stats + mp4 (ffmpeg) + 5 sample PNGs each |

---------------------------------------------------------------------------------------------

## 1. `.IMG` = GIF with the signature replaced by `IMAGEX`

All 43 real IMG files are byte-for-byte GIF files whose 6-byte signature `GIF87a` was overwritten
with `IMAGEX`. Renaming the signature back makes any GIF reader open them (verified: our own
decoder == PIL output for all 43 files). The game reader is the IJG libjpeg `rdgif.c` GIF reader
(strings `Ran out of GIF bits`, `Ignoring GIF extension block of type 0x%02x`,
`Warning: nonsquare pixels in input` at 0x82b10..0x82b50), hacked to write into a 320x200 buffer.

**The 5 `MISSIL0..4.IMG` files are not images**: they are CR/LF text mission scripts
(`:`-separated records of comma lists), loaded per zone by `load_missil_script` (0x454e8,
`sprintf("missil%d.img", zone)`). Not handled by img2png (skipped with a message).

### Byte layout (all files observed)

| off | size | value (observed) | meaning |
|---|---|---|---|
| 0x000 | 6 | `IMAGEX` | signature – game reads 6 bytes and **does not check them** (only the read count) |
| 0x006 | 2 | 0x0140 | logical screen width (ignored by the game) |
| 0x008 | 2 | 0x00C8 | logical screen height (ignored) |
| 0x00A | 1 | 0x97 / 0xD7 / 0xF7 | flags: bit7 = global colour table present, bits0-2 = size → 2<<7 = 256 entries (bits 4-6 colour resolution, ignored) |
| 0x00B | 1 | 0 | background colour (ignored) |
| 0x00C | 1 | 0 | aspect byte; if not 0 and not 49 → "nonsquare pixels" warning only |
| 0x00D | 768 | | global palette, 256 × (R,G,B) 8-bit. Game stores each component **>> 2** (6-bit VGA DAC value). Most values are multiples of 4 but some are 0xFF/0x0B etc. – the >>2 truncates them. |
| 0x30D | 1 | 0x2C | image separator (the game skips any other byte; 0x21 extensions are skipped, 0x3B before an image is a fatal error). No file contains extensions. |
| 0x30E | 2+2 | 0,0 | image left/top – **ignored** |
| 0x312 | 2+2 | 320, 200 | image width, height |
| 0x316 | 1 | 0x07 or 0x00 | bit7 local colour table (never set; would overwrite the palette), bit6 interlace (never set) |
| 0x317 | 1 | 8 | LZW minimum code size (game accepts 2..11) |
| 0x318 | … | | GIF data sub-blocks: `len (1..255)`, `len` bytes, … , `00` |
| end-1 | 1 | 0x3B | trailer |

Every file is 320x200, non-interlaced, 256 colours, no extensions, no local palette.

### Decompression (GIF LZW, exactly as `gif_get_code` 0x3340c / `gif_lzw_read_byte` 0x3356c)

```
clear = 1<<min; eoi = clear+1
code_size = min+1; limit = 2*clear; next = clear+2          # gif_init_lzw / reset
table: prefix[4096] (u16 @[0x93ab0]), suffix[4096] (u8 @[0x93ab6]), stack[4096] (@[0x93aaa])
codes are read LSB-first from the concatenated sub-block data
first code after a CLEAR is output literally (old = first = code)
for each code:
    CLEAR -> reset code_size/limit/next, re-read
    EOI   -> stop (game then drains remaining sub-blocks)
    in = code
    if code >= next: push(first); code = old          # KwKwK
    while code >= clear: push(suffix[code]); code = prefix[code]
    first = code; output first, then pop stack
    if next < 4096: prefix[next]=old; suffix[next]=first; next++
        if next >= limit and code_size < 12: code_size++; limit*=2   # no "early change"
    old = in
```

### Output placement (`gif_rows_to_buffer` 0x33abc)

```
for y in 0..height-1:
    for k = width down to 1:              # k = pixels remaining in this row
        p = next LZW byte
        if y < 200 and k <= 320: dest[y*320 + (320-k)] = p
```
i.e. rows are 320 bytes; an image narrower than 320 would be **right-aligned**; rows ≥200 are
dropped. Interlaced images go through `gif_rows_interlaced` (0x33b48, generic IJG path) – unused.
Destination is a linear 64000-byte buffer (normally `[0x93370]`), then blitted to Mode-X by
`blit_screenbuf_to_backpage` (0x3481e) / `blit_buf_to_backpage` (0x34b7a, 0x34c8c).

### Loader: `load_img` (0x33c3c)

`load_img(eax=filename, edx=dest 64000-byte buffer, ebx=palette buffer (768 bytes, 6-bit), ecx=unused)`
(ecx = 0xfa00 at some call sites is just the caller's own memcpy count; `load_img` saves/restores it).
It fopen()s via `sub_4bc50`, sets up a setjmp-style error context (`sub_54988` @0x93a70), calls
`gif_read_header` (0x3384c, palette → `[0x93a6c]` = ebx), `gif_rows_to_buffer`, then frees the 3 LZW tables.

### Who loads what (all 30 `load_img` call sites)

| file(s) | caller | palette buffer | use |
|---|---|---|---|
| FOLDERF5, FOLDERF6 | 0x10726 / 0x1075b | 0x92dc0 | end-game dossier screens |
| CRED1-4 (table 0x83c24) | 0x1097c | 0x92ac0 | credits |
| BAYS0001 / BAYS0033 | `bay_sequence` 0x10e17 / 0x110c6 | 0x92ac0 | base frames for BAYS/BAYR.KPG |
| WEAPKING, REPAIRMA | 0x1122e / 0x1128e | 0x92ac0 | weapon / repair shop screens |
| BAYL0001 / BAYL0033, BAYLINK | 0x12d27 / 0x12ecc, 0x12dd7 | 0x92ac0 | link bay + KPGs |
| KFLOOR.IMG (hard-coded) | 0x12e07 | 0x92ac0, dest [0x9331c] | bay-link screen |
| q3.img (**file missing**) | 0x2aa2d | 0x92dc0 | dead code |
| OPTION | 0x2aaef, 0x47176 | 0x92ac0 | in-game menu |
| DRAKESS4/2/3/6, ENDSS2/3/4 (table 0x864bc) | 0x2ae4b | 0x92ac0 | story slides |
| GAMETEK, IEGLOW | 0x2b022 / 0x2b09a | 0x92dc0 | publisher/developer logos |
| zone **floor** (table 0x86668) | `load_zone_floor_tiles` 0x2b81c, 0x2b6d7 | 0x92dc0 | sliced into 15 floor textures |
| zone **floor** again (table 0x86680) | `load_zone_palette_and_shade_tables` 0x2b854 | **0x92dc0** | **sets the in-game palette** + builds fog tables |
| zone **sky** (table 0x86698) | `load_zone_sky` 0x2b95c, 0x2b595 | local (discarded) | sky strip |
| CAB | `load_cab_screen` 0x2b9b8, 0x2baf5, 0x2bb38 | local (discarded) | taxi cockpit overlay |
| LDOOR35 | 0x2ba10 (local), `load_ldoor35_screen` 0x2bbb5 (0x92dc0) | | garage door |
| WAIT | 0x2c1a2 | 0x92ac0 | "please wait" |
| SAVESCR / LOADSCR | 0x46fea / 0x46ff6 | 0x92ac0 | save/load menu backgrounds |
| COPY | 0x47c65 | 0x92ac0 | copy-protection screen |

Zone index = word `[0x93918]` (0..5). Tables in obj3: floor `0x86668`/`0x86680`, sky `0x86698`, map `0x866b0`:

| zone | floor | sky | map |
|---|---|---|---|
| 0 | FLOOR.IMG | SKY.IMG | CITY.MAP |
| 1 | KFLOOR.IMG | KSKY.IMG | KCITY.MAP |
| 2 | PFLOOR.IMG | PSKY.IMG | PCITY.MAP |
| 3 | JFLOOR.IMG | JSKY.IMG | JCITY.MAP |
| 4 | WFLOOR.IMG | WSKY.IMG | WCITY.MAP |
| 5 | SFLOOR.IMG | SKY.IMG (reused) | SCITY.MAP |

**Not referenced by the exe:** CABINTRO.IMG, QCREDIT2.IMG, TITLE.IMG (converted anyway).

### Floor textures (`floor_slice_15_tiles_64x64`, 0x33ce0)

`*FLOOR.IMG` is a 5×3 atlas of 64×64 tiles (rows 0-191 used, rows 192-199 unused). The slicer copies
tile t (t = row*5 + col, 0..14) to `dst + t*4096` as 64 rows × 64 bytes (row-major, not transposed):
`dst[t*4096 + y*64 + x] = img[(64*row + y)*320 + 64*col + x]`, dst = `[0x933e8]`.
Output: `out/images/floortiles/<FLOOR>_NN.png` and `<FLOOR>_sheet.png`.

### Sky (`load_zone_sky` 0x2b95c → `linear_to_planar` 0x349cb)

The sky IMG is decoded into `[0x9331c]` and only the **top 100 rows (32000 bytes)** are used:
`linear_to_planar(src, dst=[0x93358], 8000)` splits them into 4 Mode-X planes of 8000 bytes
(plane p = bytes p, p+4, p+8…). The sky palette is discarded, so the sky is drawn with the zone's
floor palette (identical for SKY/KSKY/WSKY; PSKY differs in 81-84,255 and JSKY in 84).
Output: `out/images/sky/<SKY>_<zone>.png` (320×100, zone palette). SKY.IMG under zone 5's
SFLOOR palette comes out magenta (zone 5 probably never shows the sky).

---------------------------------------------------------------------------------------------

## 2. Palettes / VGA DAC

The DAC is never addressed with immediate ports: the ports live in a little table in the code segment
at **0x34e80**: `dd 0x3c8 (write index), 0x3c7 (read index), 0x3c9 (data), 0x3da (status), 8`.
All writes go through `outp_byte` (0x35ebc: `xchg dx,ax; out dx,al`), bracketed by cli/sti.
Values written are 6-bit (0..63).

| addr | name | function |
|---|---|---|
| 0x34e94 | pal_copy_entry | copy entry src→dst inside 0x92ac0 (and to DAC if `[0x8e76a]==1`) |
| 0x34f44 | pal_set_main_entry | 0x92dc0[idx] = (r,g,b) |
| 0x34f74 | dac_black_entry | DAC[idx] = 0, and clears the entry in the given palette |
| 0x34fd0 | dac_set_entry | DAC[idx] = pal[idx] |
| 0x35028 | dac_set_rgb | DAC[ecx] = (al,dl,bl) |
| 0x3507c | dac_set_range | (pal, first, count) |
| 0x350f0 | dac_set_all_vsync | 256 entries in two halves of 128, each after a vretrace |
| 0x351b0 | dac_blank_range | |
| 0x35204 | pal_fade_in | step work copy `0x926a0` towards pal (step `[0x88c56]`) |
| 0x35320 | pal_fade_out | copy pal to `0x926a0`, step towards 0 |
| 0x3547c | dac_set_main_palette | dac_set_range(0x92dc0, 0, 256) |
| 0x35e98 | wait_vretrace | poll 0x3da bit 3 |

Palette buffers (6-bit RGB triplets):
* **0x92dc0 – main / in-game palette.** During driving it holds the palette of the zone's
  `*FLOOR.IMG` (`load_zone_palette_and_shade_tables` 0x2b854). Right after loading it,
  `build_fog_colormaps` (0x34094) builds 16 shade/fog remap tables (pointers 0x93ae0[16], 256 bytes
  each, toward the fog colour at 0x93951..) – not modifying the palette.
* **0x92ac0** – secondary palette for menus, shops, bays, credits, FLI (the FLI player copies its
  final palette from 0xa95f4 to here).
* 0x926a0 – fade work buffer.

### In-game palette layout (all six floor palettes compared)

| indices | content |
|---|---|
| 0-79, 91-175 | **identical in every zone** (sprites, walls, cab, HUD) |
| 80-90 | per-zone sky gradient (sky images use 80-84 mostly) |
| 176-255 | per-zone floor texture colours (176 is magenta in FLOOR.IMG) |

CAB.IMG (cockpit) only uses indices 0-175 and is displayed with the main palette (its own palette has a
purple index 0 = transparent/windscreen key; in the zone palette index 0 is black).

### >>> Palette to use for in-game sprites and walls <<<

**`out/images/palette_ingame_city.bin`** (= FLOOR.IMG palette, zone 0, CITY.MAP). Because indices
0-79 and 91-175 are identical in all zones, this is correct for any sprite/wall pixel in that range.
For exact per-zone floor/sky colours use `palette_ingame_{city,kcity,pcity,jcity,wcity,scity}.bin`.

### Palette files

`out/images/palette_<name>.bin` = 768 bytes, 8-bit RGB, produced from the game's 6-bit value v6 = byte>>2
as `v8 = (v6<<2) | (v6>>4)` (63→255). `palette_<name>.png` = 16×16 swatch (index = row*16+col).
`out/images/palettes.txt` lists which IMG files share each distinct palette (29 distinct + 6 in-game
+ kemomap).

---------------------------------------------------------------------------------------------

## 3. `.KPG` – bay delta animations (`play_kpg`, 0x24f3c)

Used by the bay screens: `play_kpg(eax=filename, edx=work buffer [0x93370], bx=speed)`; every caller
passes speed 15. Delay per frame = 60/speed = 4 vertical retraces (~57 ms at 70 Hz).

| KPG | base image (shown first) | final frame == |
|---|---|---|
| BAYS.KPG (0x10e4c) | BAYS0001.IMG | BAYS0033.IMG |
| BAYR.KPG (0x110fb) | BAYS0033.IMG | BAYS0001.IMG |
| BAYLINK.KPG (0x12d5c) | BAYL0001.IMG | BAYL0033.IMG |
| BAYLKREV.KPG (0x12f01) | BAYL0033.IMG | BAYL0001.IMG |

(verified: our playback reproduces the end image with 0 differing pixels for all four).

### File layout
```
u16  unknown (=1 in all files; read, never used)
u16  nframes (=33)
repeat nframes-1 times:          # the player loops f = 0 .. nframes-2
    u16  clen
    clen bytes  LZSS-compressed frame stream
```

### LZSS (`lzss_decompress`, 0x44a90; args eax=src, edx=src_end, ebx=dst; returns length)
```
while src < end:
    flags = *src++                       # 8 tokens, MSB first
    for bit in 7..0:
        if flags & (1<<bit):             # back-reference, 2 bytes
            b0, b1 = src[0], src[1]; src += 2
            dist = (((b0 | (b1 & 7) << 8) - 1) & 0x7FF) + 1    # 1..2048 (0 means 2048)
            len  = (b1 >> 3) + 3                               # 3..34
            copy len bytes from dst-dist (byte by byte, overlap allowed)
        else:
            *dst++ = *src++              # literal
        if src >= end: stop
```
The compressed frame is read to `buf+0xfa00-clen` and decompressed to `buf` (in place).

### Frame stream (Mode-X planar delta)
```
a = 0                                    # plane address 0..15999 (pixel x,y: a = y*80 + x/4, plane = x&3)
while a < 16000:
    w = s16
    if w >= 0: a += w                    # skip
    else:
        n = -w
        plane 0: n bytes -> addresses a..a+n-1   (pixels x = 4*(a%80)+0)
        plane 1: n bytes, plane 2: n bytes, plane 3: n bytes
        a += n
```
Written straight into VGA memory at the back page `[0x8a040]` via sequencer map-mask (0x3c4 idx 2).

### Triple buffering – important
The base image is blitted to **three** pages first (blit + `page_flip` 0x8a222 ×3); `page_flip`
rotates three page pointers (0x8a040/44/48). Each delta is applied to the current back page, which
holds the frame shown **three steps earlier**. So delta k is relative to frame k-3, not k-1
(applying them sequentially to one buffer leaves wrong pixels; with a 3-page ring the final frame
matches the *0033/*0001 image exactly). `qimg.kpg_frames(base, data, pages=3)` simulates this.
The first two records of BAYS/BAYLINK are "skip 16000" (`00 80 3E`).

---------------------------------------------------------------------------------------------

## 4. `KEMOMAP1..4.ZZZ` – city map (bonus, same LZSS)

`load_zzz_image` (0x44a30): `fread(pal, 0x300)` (6-bit palette, 256×RGB), `fread(tmp, 0x1f40)`
(at most 8000 compressed bytes), `lzss_decompress` → 64000-byte linear 320×200 image.
The four quadrants (1 TL, 2 TR, 3 BL, 4 BR) go into a 640×400 virtual Mode-X screen
(caller 0x50496.., `sub_8a4ab(0x280,…)` sets 640-wide virtual width) – the scrollable Kemo City map.
All four share one palette. Output: `out/images/kemomap/KEMOMAPn.png`, `kemomap_full.png`,
`palette_kemomap.*`. (0x2b5e5 also loads the raw files into memory, ptrs 0x8f110/0x8f100.)

---------------------------------------------------------------------------------------------

## 5. `.FLI` – standard Autodesk FLI (magic 0xAF11)

| file | frames | speed | chunks | played by |
|---|---|---|---|---|
| INTRO.FLI | 258 (+ring) | 5 jiffies (14 fps) | 1 COLOR, 1 BRUN, 258 LC | `fli_play_intro` 0x4b42f (from 0x4a245, repeat count edx, key skips) |
| TITLE.FLI | 30 (+ring) | 5 | 1 COLOR, 1 BRUN, 30 LC | `fli_play_with_voc` 0x4b4e3 (0x2b10b, with qtitle.voc, 4 loops) |
| END.FLI | 201 (+ring) | 5 | 1 COLOR, 1 BRUN, 200 LC | `fli_play_once` 0x4b398 (0x10943) |

Player: reads the whole file (max 0x16e360 bytes) into `[0x93318]` and parses from memory
(`fli_mread` 0x4b36d, cursor 0xa98f8). `fli_play_frames` (0x4b5a0) reads the 128-byte header and
decodes `header.frames` frames (ring frame is not played) with `fli_decode_frame` (0x4b79a, 16-byte
frame header) → `fli_decode_chunk` (0x4b801), jump table at 0x4b7e9 for types 11..16:
11 COLOR → `fli_chunk_color` 0x4b8f4 (palette to 0xa95f4 + DAC), 12 LC → 0x4ba03,
13 BLACK → memset(0xa0000,0,64000), 14 → ignored, 15 BRUN → 0x4bb2b, 16 COPY → 0x4bc13.
Frames are decoded into the linear buffer `[0x93370]`, blitted to the Mode-X back page
(`blit_buf_to_backpage` 0x34b7a) and page-flipped; frame pacing waits until the timer counter word
`[0x937d4]` ≥ speed*18/60. At the end the FLI palette is copied to 0x92ac0.

Outputs: `out/images/fli/{intro,title,end}.mp4` (640×400 nearest-neighbour, 14 fps) and
`<name>_fNNN.png` samples (frames 0, ¼, ½, ¾, last).

---------------------------------------------------------------------------------------------

## 6. Surprises / gotchas

* IMG is just GIF with a fake signature; game ignores the signature entirely.
* Palette bytes in IMG files are 8-bit but the game discards the low 2 bits (some files contain
  0xFF etc.).
* CAB.IMG and the sky images are loaded with a throw-away palette → displayed with the zone palette.
  `img/CAB_ingame_city.png` shows the cockpit as seen in game.
* KPG deltas are against the frame 3 back (triple-buffered Mode-X).
* MISSIL*.IMG are text mission scripts; `q3.img` is referenced but missing; CABINTRO/QCREDIT2/TITLE.IMG are unreferenced.
* `page_flip` (0x8a222) and other Mode-X helpers live in the *data* object (obj3), so they do not
  appear in obj1.asm.
