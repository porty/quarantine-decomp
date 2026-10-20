# Quarantine cockpit and HUD: implementation spec

This covers what the player sees while driving: the cockpit picture, the 3D view through the windscreen, the split-screen HUD panel, every gauge, the side views (F1/F3), palette effects, and in-game text.

It is written for a port that renders into one 320×200 8-bit framebuffer.

- Addresses are linear addresses in SKIPIT.EXE (code 0x10000+, data 0x80000+).
- "word X" means the s16 at X. Ghidra often shows these as `DAT_(X-2)._2_2_` or `dword(X-2) >> 16`.
- Sprite frame numbers are 0-based indices into the .SPR file, as listed in `out/sprites/<NAME>.png`.
- Items marked **GUESS** are not proven from the code.
- New names are in `tools/names_hud.txt`. The reference picture is `out/images/hud_reference.png`, made by `python3 -I tools/hud_reference.py`.

Related notes: engine.md §5/§7, renderer_spec.md §9, images.md (CAB/LDOOR35/palettes), sprites.md (planar HUD sprites, mx_blit*).

---------------------------------------------------------------------------------------------------
## 0. Blitter conventions (needed to read every coordinate below)

All HUD sprites are **planar** .SPR files, drawn by the Mode X blitters in sprites.md §3. A port should decode them to normal row-major bitmaps; `tools/spr2png.py frame_to_2d(..., 'planar')` does this.

The call is `mx_blit*(eax = x, edx = y | frame << 8, ebx = dest, ecx = sprite)`. (x, y) is the **top-left** corner. There is no clipping.

| blitter | colour 0 | destination | coordinates mean |
|---|---|---|---|
| `mx_blit` 0x234bc | copied (opaque) | `ebx`: either 0xa0000 (HUD panel) or `[0x8a040]` (back page) | panel: y is 0..49 and appears on screen row 150+y. Back page: screen row y |
| `mx_blit_t` 0x232cc | skipped | same | same |
| `mx_blit3` 0x23690 | opaque | **always all 3 pages** (0xa0fa0, +0x3e80, +0x7d00). `ebx` is ignored | screen row y (0..149 visible) |
| `mx_blit3_t` 0x235eb | skipped | all 3 pages | same |

Port model (recommended):

- **Panel canvas** (320×50, persistent). Everything drawn to 0xa0000 goes here. It is shown at screen rows 150..199.
- **Cockpit canvas** (320×200, persistent). This is CAB.IMG plus everything drawn with `mx_blit3*`. A 3-page draw is the same as "draw once, permanently".
- **Per-frame overlays.** These are things drawn with `mx_blit`/`mx_blit_t` to the back page only (`[0x8a040]`). The original redraws them every frame, or they are short animations. Draw them after the 3D-view composite each frame.
  - In the original, a back-page-only draw persists on that page, so it reappears 3 frames later unless it is overdrawn. This is a triple-buffer artefact and is not needed for a faithful look.

Fonts:

- **CABFONT.SPR** (170 frames). Glyphs used by the HUD:

| frames | glyphs |
|---|---|
| 0-9 | cyan 4×5 digits |
| 10 | ':' |
| 11 | '$' (4×7) |
| 13-22 | green 4×5 digits |
| 23-32 | red 4×5 digits |
| 34-43 / 44-53 | 4×6 "odometer" digits (final / rolling) |
| 54-63 | green 8×9 digits |
| 64-73 | yellow 8×9 digits |
| 74-83 | red 8×9 digits |
| 84 | blank 8×9 |
| 128-159 | 24×5 heading strip |
| 160-169 | white 4×5 digits |

  Frames 85..127 are not used by the HUD code.
- **FONT2.SPR** (69 frames, 4×5). Character c is frame `c − 0x20`. Frames 59..68 are red digits; they are reached through the characters `'['+d`, i.e. 0x5b+d.
- **WAYP2.SPR** (37 frames):

| frames | glyphs |
|---|---|
| 0-7 | lit direction arrows |
| 8-15 | dim arrows |
| 16-20 | 32×5 words (unused by the HUD) |
| 21 | '.' |
| 22-31 | digits 0-9 |
| 32 | 48×45 empty porthole ring |
| 33-36 | nitro dots (0..3 lit) |

---------------------------------------------------------------------------------------------------
## 1. Screen composition in driving mode (`hud_mode` word 0x93924 = 2)

### 1.1 Video memory layout

At startup `game_main` calls `ModeX_EnableSplitHUD` 0x8a2a3 and then immediately `ModeX_DisableSplitHUD` 0x8a3ea (0x10205/0x1020a). The first call moves the three page pointers (0x8a040/44/48) and CRTC start offsets (0x8a038/3a/3c) up by 0xfa0 bytes (50 rows × 80), permanently. The second only resets the line compare.

Resulting layout:

| VGA offset | content |
|---|---|
| 0x0000..0x0f9f | **HUD panel**, 320×50. It is written only by `blit_bottom50_to_vga` 0x3478a and by the HUD code. It never flips. |
| 0x0fa0 + k·0x3e80, k = 0..2 | three 320×200 pages, rotated by `ModeX_PageFlip` 0x8a222. `[0x8a040]` is always the back (draw) page. |

**Split screen** (`ModeX_ReenableSplitHUD` 0x8a449, used in mode 2):

- The line compare is set to `vga_split_lines`·2 − 1 = 150·2 − 1 = **299**: CRTC 0x18 = 0x2b, bit 4 of reg 7 = 1, bit 6 of reg 9 = 0. The mode is double-scanned, so this is screen row **150**.
- Enabling the split also sets bit 5 of the attribute mode control register (the split ignores pel panning).

The final picture:

| screen rows | shows |
|---|---|
| 0..149 | rows 0..149 of the current page |
| 150..199 | VGA offset 0 = the HUD panel |

Rows 150..199 of each page exist but are hidden in mode 2. They hold CAB rows 150..199, a copy of the panel art.

`ModeX_DisableSplitHUD` sets the line compare to 399 (no split). It is used in the side views and in full-screen menus. The pages stay at +0xfa0.

### 1.2 Loading and splitting CAB.IMG

There are three entry points. All decode CAB.IMG into a linear 64000-byte buffer with a throw-away palette; the image is shown with the zone palette (§4).

**`load_cab_screen_level` 0x2bb24** (from `level_start` 0x2b704, right after `ModeX_ReenableSplitHUD`):
1. `load_img("cab.img", [0x9331c])`. The linear CAB copy stays in `[0x9331c]` for later redraws.
2. memcpy it to `offscreen_buf` `[0x93370]`.
3. `blit_screenbuf_to_backpage` 0x3481e. Despite the name, this copies all 200 rows to **all three** pages (`[0x8a040]`, `[0x8a044]`, `[0x8a048]`).
4. `blit_bottom50_to_vga(offscreen_buf)` copies rows 150..199 (bytes 48000..63999), plane by plane, to VGA offset 0. **This creates the HUD panel.**
5. `cockpit_draw_weapon_overlays(0)` 0x2c530 draws weapon overlay sprites into all 3 pages (§3.14), before the mask is built.
6. `build_view_mask_spans(2)` 0x38d30 scans the back page and builds the skip/copy span lists for mode 2 (renderer_spec §9).
7. `hud_mode = 2`, and word 0x93930 (look offset in degrees) = 0.

**`load_cab_screen` 0x2b9a4** (after bays, the exit terminal and the options menu):
- Steps 1-7 the same, except that it loads into `offscreen_buf` and copies to `[0x9331c]`.
- It also loads LDOOR35.IMG into `[0x93340]`, builds the row-mirrored copy in `[0x93344]` (`dst[y*320 + 319 − x] = src[y*320 + x]`), and calls `load_radar_icons` 0x2c2c4.

**`reload_cab_screen` 0x2bae4** (after the city map):
- It does load + 3-page blit + panel + overlays only.
- It does **not** rebuild the mask, so the old spans are kept.

### 1.3 Final picture in mode 2

| screen rows | content |
|---|---|
| 0..36 | cockpit roof console: CAB rows 0..36 (no colour-0 pixels) plus the gauges of §3 that live there |
| 37..149 | cockpit and windscreen. Every CAB pixel with **colour 0** shows the 3D view (`offscreen_buf`); every other pixel shows the cockpit canvas. Rows 57..132 are fully see-through (320 px). Rows 37..56 widen from 4 to 213 px under the roof console. Rows 133..144 lose 7..69 px to the dashboard ornaments. Rows 145..149 keep only 104, 68, 38, 18 and 4 px. |
| 150..199 | HUD panel = CAB rows 150..199 plus the panel gauges |

CAB.IMG facts (from the file):
- Colour 0 occurs only in rows 37..149: 30107 pixels with no weapon overlay, 29703 with the level-1 front-gun overlay OW11.
- Rows 150..199 contain no colour 0.
- Maximum colour index is 175.

View window for mode 2 (`set_view_window_for_hud` 0x38f80; bounds from the mask rule):
- ymin = 37 (word 0x88cbe), ymax = 149 (word 0x88cc0), xmin = 0, xmax = 320.
- `tools/hud_reference.py` reproduces 37/149 from the file.
- Whether row 149 itself is rendered depends on how the renderer uses ymax (renderer_spec §9 treats it as exclusive). If it is not rendered, the 4 see-through pixels on row 149 show whatever `offscreen_buf` holds there. **GUESS**: insignificant.

### 1.4 Per-frame update order (main loop, engine.md §3)

**The cockpit overlay is never redrawn per frame.** Only the 3D view is copied through the mask spans. CAB pixels persist on all three pages from load time.

1. `render_view_think` (object slot 48) renders the 3D view into `offscreen_buf` (planar 320×200), within rows 37..149.
2. `cockpit_overlay_think` 0x2d114 (slot 49) draws windscreen splats and side-gun flashes into `offscreen_buf` (§3.15). In side views it also draws the uzi.
3. `hud_update` 0x2e380 (mode 2 only) draws only the gauges that changed, to the panel (0xa0000) or to all pages (`mx_blit3*`). The radar and the deferred icon queue are redrawn on the back page every frame.
4. If `overlay_message_id` is set, draw the start / zone / game-over text into `offscreen_buf` (§5.3).
5. `(*fp_blit_view)(offscreen_buf)` = `blit_view_spans_hi` 0x390f0 (or `_lo` 0x391f4 in low detail). It copies only the see-through runs of each plane to the back page (SEQ map mask per plane).
6. `cockpit_indicators_draw` 0x143f0 (mode 2 only) draws weapon firing animations on the back page, over the view (§3.14).
7. `hud_split_sync` 0x31e80 applies a split-screen change (§2).
8. `ModeX_PageFlip`.

Port recipe for one frame in mode 2:

```
frame[0..149]   = cockpit_canvas[0..149]
frame[y][x]     = view[y][x]   where cab_mask[y][x] (CAB colour 0 and no opaque overlay pixel), y in 37..149
draw per-frame overlays (radar, armour flash frame, weapon animations)
frame[150..199] = panel_canvas
```

`cab_mask` must be rebuilt whenever the weapon overlays change (after the shops). A port can compute it directly as "pixel == 0" on the canvas after step 5 of §1.2. `build_view_mask_spans` is only a run-length encoding of that.

---------------------------------------------------------------------------------------------------
## 2. HUD modes and F-keys

### 2.1 Keys and modes

`hud_view_mode_keys` 0x2cf0c reads the latched-press bytes 0x91458[scancode]: F1 = 0x91493, F2 = 0x91494, F3 = 0x91495. It checks F1 first, then F3, then F2, and clears the latch.

| key | hud_mode | look offset word 0x93930 | view heading | picture |
|---|---|---|---|---|
| F1 | 0 | +90 (0x5a) | car heading + 90° = **look left** | LDOOR35.IMG as stored (`[0x93340]`) |
| F3 | 1 | −90 (0xffa6) | **look right** | LDOOR35 mirrored per row (`[0x93344]`) |
| F2 | 2 | 0 | forward | CAB.IMG + split HUD |

- A key only acts if the mode actually changes.
- When it does, the routine calls `player_update_view_heading` (the view heading becomes car heading + look offset·16; renderer_spec §1.1) and sets **`hud_redraw_count`** (word 0x93918, the low word of the `zone_fx` dword) to 3.
- **There is no full-screen or no-cockpit mode.** The game always renders through a mask. For a port option, see renderer_spec §9 ("No cockpit").

### 2.2 Redraw sequence (`hud_view_mode_update` 0x31e08, called from `player_think` every frame)

```
if (hud_redraw_count == 0) { hud_view_mode_keys(); if (hud_redraw_count == 0) return; }
hud_redraw_count--;
mode 0: blit_buf_to_backpage([0x93340])           // 200 rows LDOOR35 -> back page
mode 1: blit_buf_to_backpage([0x93344])           // mirrored
mode 2: hud_reset_caches() 0x2f0b0;                // every gauge redraws next hud_update
        blit_linear150_to_backpage([0x9331c]) 0x34c03;  // CAB rows 0..149 only
        cockpit_draw_weapon_overlays(1);           // overlays on the back page only
```

This runs on 3 consecutive frames, so all 3 pages receive the picture.

`hud_split_sync` (main loop) acts when `hud_redraw_count == 2`, i.e. in the frame of the key press:
- mode 2 → `ModeX_ReenableSplitHUD`;
- otherwise → `ModeX_DisableSplitHUD`.

The HUD panel at VGA 0 is not touched by the side views, so it reappears intact.

`set_view_window_for_hud` switches the 3D clip window at the next render.

### 2.3 Side-view composition (modes 0/1)

- The full screen (rows 0..199) is the page: the LDOOR picture, with the 3D view shown through LDOOR colour-0 pixels.
- The span lists for modes 0 and 1 are built once, in `load_ldoor35_screen` 0x2bba8 at game start (`build_view_mask_spans(0)` on the original and `(1)` on the mirror).
- View windows (renderer_spec §9): mode 0 rows 30..199; mode 1 rows 29..199. The projection is unchanged.
- `hud_update` and `cockpit_indicators_draw` do nothing in these modes. The ticker, gauges and radar freeze; the panel is not visible.
- **Uzi arm** (`cockpit_uzi_side_draw` 0x27258, called from `cockpit_overlay_think`) is drawn only when special type word 0x915e0 ≥ 2 (**GUESS**: the uzi has been bought):
  - Arm: UZISPR2 frame k (84×44), transparent, back page, at (54,156) for F1 (k = 0..2) or (182,156) for F3 (k = 3..5).
  - Gun: UZISPR (linear, through `spr_draw_scaled_c[_flip]` into `offscreen_buf`, scale 0x100, so it is only visible through the window), frame 0..2:
    - not firing (word 0x938c4 == 0): frame 0 at (127,130) for F1, or flipped at (194,130) for F3;
    - firing: frame = anim counter word 0x86276 (0→1→2→0), at the positions in table 0x86278 (F1: (127,130), (128,130), (125,131)) or 0x86284 (F3: (194,130), (193,130), (193,131)).
  - Muzzle flash: UZISPR frames 3+m (m = word 0x86274, cycling 0..2) on every anim wrap, at 0x862a8 (F1: (159,107), (160,105), (159,107)) or 0x862b4 (F3, flipped: (161,107), (160,105), (161,107)).
  - Note: the arm is drawn to the back page **before** the view blit. Wherever it overlaps see-through door pixels, the 3D view overwrites it.
- LDOOR35.IMG's own palette is loaded into 0x92dc0 by `load_ldoor35_screen`, but `level_load` overwrites 0x92dc0 with the zone palette before play. The door is therefore shown with the zone palette (`out/images/img/LDOOR35_ingame_city.png`).

---------------------------------------------------------------------------------------------------
## 3. Gauges, element by element

`hud_update` 0x2e380 runs every frame in mode 2. Its call order matters where elements overlap:

```
hud_deferred_blit_flush (2f8c0), hud_draw_steering, hud_draw_special_count (2f1e0),
hud_draw_battery (2f738), hud_draw_radar, hud_draw_boost, hud_draw_fare_meter_money,
hud_draw_weapon, hud_draw_armor, hud_draw_hull, hud_draw_target_compass,
hud_draw_heading_strip (2eb84), hud_draw_ticker (2fc04), then the CD track digit.
```

Most elements keep a "last drawn" cache, set to −1 by `hud_reset_caches` 0x2f0b0, and redraw only when the value changes. All digit maths uses C (truncating) division on s16 values.

Screen coordinates below are absolute. "panel (x,y)" means VGA offset 0 at screen (x, 150+y).

### 3.1 Summary table

| # | element | screen position | sprite / frames | drawn with | variable(s) |
|---|---|---|---|---|---|
| 1 | Steering wheel | (89,153), 140×47 | WHEELSPR 0..6 | `mx_blit_t` panel | steer word 0x937fe |
| 2 | Special item count | (178,144),(186,144),(194,144) | CABFONT 34+d / 44+d | `mx_blit3` | word 0x915e4 |
| 3 | Battery | (126,142),(134,142) | CABFONT 23+d red, 160+d white | `mx_blit3` | word 0x92594, flash 0x88a68 |
| 4 | Radar | screen (176,3) 40×28; blips at (197+rx, 16+ry) | RADAR2 11 / 8,9,10 | `mx_blit`/`mx_blit_t` back page | street-pool objects |
| 5 | Nitro | (66,181) 20×5 | WAYP2 33+n (34+n blink) | `mx_blit` panel | nitro_count word 0x925a4, nitro_timer 0x937d8 |
| 6 | Money / fare value | '$' (10,160); digits x = 17,23,29,35,41, y = 161 | CABFONT 11; 0..9 | `mx_blit` panel | money word 0x93926 / fare word 0x938e8 |
| 7 | Fare timer MM:SS | x = 16,22,(28 ':'),34,40, y = 169 | CABFONT 23+d red / 0 idle; 10 | `mx_blit` panel | 0x93500 − 0x934fe |
| 8 | Weapon icon | (76,18) 44×24 | WRADARsl | `mx_blit` + 2-page deferral | current weapon word 0x93884 |
| 9 | Ammo | (104,11),(108,11),(112,11) | CABFONT 13+d green / 23+d red | `mx_blit3` | word 0x915bc + 8·w, flash 0x93892 |
| 10 | Armour type | (240,5) 48×37 | RADAR2 0..3 (red 4..7) | `mx_blit3` / `mx_blit` | type word 0x92598 |
| 11 | Armour value | (272,28),(276,28),(280,28) | CABFONT 0..9 | `mx_blit3` | word 0x9259c >> shift[type] |
| 12 | Hull % | (265,6),(273,6),(282,6), 8×9 | CABFONT 54/64/74+d, 84 blank | `mx_blit3` | hull word 0x93920 / 4 |
| 13 | Target arrows | 8 positions around (285,177) | WAYP2 0..7 / 8..15 | `mx_blit` panel | target vector |
| 14 | Target label | panel (270,22) = screen (270,172), 8 chars | FONT2 | `mx_blit` panel | word 0x87156 |
| 15 | Target distance | x = 270,274,(278 '.'),282,286, y = 178 | WAYP2 22+d, 21 | `mx_blit` panel | distance |
| 16 | Heading strip | (138,11) 24×5 | CABFONT 128..159 | `mx_blit3` | view heading |
| 17 | Message ticker | x = 4+4i (i = 0..18), y = 192 | FONT2 | `mx_blit` panel | 0x937aa / 0x937a6 / 0x937a2 |
| 18 | CD track | (34,180) | CABFONT 0..9 | `mx_blit` panel | word 0x8ed44 |
| 19 | Passenger porthole | (4..51, 0..44) | WAYP2 32, MONI*, portrait | 3 pages | passenger flag word 0x88c4c |
| 20 | Weapon overlays and firing animations | §3.14 | OW11..OW52 | 3 pages / back page | weapon_table 0x915b8 |

There is **no speedometer, rev counter or fuel needle**. The speed dials in WHEELSPR and CAB are static art; no HUD routine reads speed (0x93418).

### 3.2 Steering wheel (`hud_draw_steering` 0x2f828)

Input: `s = word 0x937fe` (player steer). Left arrow increases it and Right arrow decreases it (`player_drive_physics` 0x1af15/0x1af60). Positive means turning left. Its limit is ±word 0x93810 (480 per names_core).

```
frame = s < -350 ? 0 : s < -210 ? 1 : s < -70 ? 2 : s <= 70 ? 3 : s <= 210 ? 4 : s <= 350 ? 5 : 6
```

- When the frame changes, draw WHEELSPR[frame] **transparently** onto the panel at panel (89,3), i.e. screen (89..228, 153..199).
- Frame 3 is centred. Frames 4..6 are a left turn and 0..2 a right turn.
- The frames are almost opaque. Pixels left from the previous frame stay under colour-0 holes, so keep the panel persistent.
- Cache: word 0x8ec14.

### 3.3 Special item count (`hud_draw_special_count` = `hud_draw_gauge_915e2` 0x2f1e0)

- v = word 0x915e4: the Space-key item count, which `special_launch` 0x26d40 decrements. `reset_player_inventory` sets it to 250 and the special type word 0x915e0 to 1.
- Digits: h = v/100, t = (v%100)/10, u = v%10, at x = 178, 186, 194, y = 144, using `mx_blit3`.
- **Rolling digit:** when a digit changes, it is first drawn with CABFONT 44+d for one frame, then with 34+d on the next frame, and only then is the cache committed.
  - Per-digit state: cache 0x8ebf0/2/4, roll counter 0x8ebf6/8/a.
  - `hud_reset_caches` sets the roll counters to 100. The first draw after a reset therefore uses 34+d directly.

### 3.4 Battery (`hud_draw_battery` = `hud_draw_gauge_92592` 0x2f738)

- v = word 0x92594, the charge of the repair-shop "battery" item. The type is word 0x92590 (1 dry cells, 2 alkaline, 3 ni-cad; **GUESS** from INAMES/RICONS).
  - `player_hazard_damage` 0x32114 drains it by 1 per tick of word 0x937cc while terrain word 0x937be is 14 or 15. At 0 the player takes damage instead.
  - Elsewhere it recharges (+1, or +2 when word 0x937b0 == 0x71) up to the maximum for its type in table 0x9156c.
- Digits: t = v/10 (not reduced mod 10), u = v%10, at (126,142) and (134,142), using `mx_blit3`.
- Colour base 23 (red). In hazard terrain, word 0x88a68 counts frames. When it exceeds word 0x8f792 (= fps/12 table entry, ≈ 1 at 12 fps), this frame uses base **160 (white)** and 0x88a68 is reset to 0. The result is a white blink about every fps/12 frames while draining.
- Caches: 0x8ebd4 (t+base) and 0x8ebd6 (u+base).

### 3.5 Radar (`hud_draw_radar` 0x2ebec), redrawn every frame on the back page

1. `mx_blit` (opaque) RADAR2 frame 11 (40×28 dark screen) at (176,3).
2. For each of the 20 street-pool slots `o = street_pool_slots[i]` (word array 0x930f8; object = 0x8fc20 + o·0x7c):
   - Skip the object if state +0x48 is 0 or 3.
   - Keep it only if class +0x24 == 3, or (class == 4 and state == 2).
   - Transform (obj+8, obj+0xc) with `xform_points_to_view(1, pt, out, view_cam_pos, cam_pos)` (renderer_spec §1.4) to get s16 (vx, vz). vx is lateral, positive right; vz is depth, positive ahead.
   - `rx = vx / 64`, `ry = -vz / 64` (C division, truncating toward 0).
   - Draw only if `-12 < rx < 12` and `-11 < ry < 11`.
   - Blip = RADAR2 frame 10 (green) for class 4; otherwise frame 8 (yellow) if behaviour +0x28 == 11, else frame 9 (red).
   - `mx_blit_t` the blip (4×4, top-left anchored) at (197+rx, 16+ry).
3. `mx_blit` RADAR2 frame 10 (the player, green) at (197,16).

Scale and range:
- 1 radar pixel = 64 world units = 1/8 map cell.
- Range ±11 px lateral (|vx| < 768 units, 1.5 cells) and ±10 px ahead/behind (|vz| < 704, 1.375 cells).
- The radar rotates with the view (ahead = up). It uses the view heading, so it includes the look offset; in mode 2 that offset is 0.
- vx/vz are s16, so very distant objects could wrap into range. This is the same as the original.

Object classes:
- Class 3 = enemy vehicles (`enemy_spawn_init` 0x17aa0 sets +0x24 = 3, +0x28 = vehicle type from ENEMY.ENC).
  - Type 11 is drawn yellow, all others red.
  - **GUESS**: type 11 = SPINSPR1/2 (12th entry of the vehicle list 0x86848). Its meaning (police / neutral) is unknown.
- Class 4 = pedestrians (`ped_init` 0x1eec6).
  - Only state 2 is shown, in green. **GUESS**: a waiting fare.
- Each blip is 4×4: a 1-pixel border of colour 79 (the radar background; it is not transparent) around a 2×2 core.
  - frame 8 core = indices 1,2,2,4 (yellow, idx 1 = (63,63,0));
  - frame 9 core = 91,27,27,102 (red/orange, idx 91 = (63,17,0));
  - frame 10 core = 37,38,38,39 (green, idx 37 = (21,47,2)).
- These indices are identical in every zone palette.

### 3.6 Nitro (`hud_draw_boost` 0x2e424)

- n = nitro_count word 0x925a4 (0..3, "argon cells").
- Tab (`game_key_commands` 0x2cd53): if n > 0 and nitro_timer word 0x937d8 == 0, then nitro_timer = 40, speed = 0x2bc00, n−−, and sound 0x1e plays. `player_think` decrements the timer.
- While nitro_timer ≠ 0: toggle byte 0x8ec16 every frame. Draw WAYP2 frame 0x21+n when the toggled value is 1, and 0x22+n when it is 0. The just-used dot blinks. The draw is `mx_blit` at panel (66,31) = screen (66,181).
- Otherwise draw 0x21+n when n ≠ cache (word 0x8ec1a).

### 3.7 Money / fare value and fare timer (`hud_draw_fare_meter_money` 0x2f3a0)

**Fare timer** (panel y = 19 → screen 169):
- If no passenger (word 0x88c4c == 0): all four digits are CABFONT frame 0 (cyan '0').
- Otherwise r = max(0, word 0x93500 − word 0x934fe). These are fare_limit and fare_elapsed, in game seconds.
  - Digits: r/600, (r%600)/60, (r%60)/10, r%10, as frames 23+d (red).
  - x = 16, 22, 34, 40. The ':' (CABFONT 10) is at x = 28.
- So the timer is a **countdown, MM:SS**.
- `per_second_update` 0x53108 does elapsed++ once per game second. When elapsed exceeds the limit, elapsed = limit and fare_value −= 10 (minimum 0).
- At pickup (0x45496..) elapsed = 0 and limit = rand%10 + 30. Other mission code adds time (+60, ...).

**Money** (panel y = 11 → screen 161):
- v = fare_value word 0x938e8 while a passenger is aboard, otherwise money word 0x93926.
- Digits: v/10000, (v%10000)/1000, (v%1000)/100, (v%100)/10, v%10, as CABFONT frames 0..9 (cyan) at x = 17, 23, 29, 35, 41.
- '$' is CABFONT 11 at panel (10,10). The '$' and ':' are drawn once (caches 0x8ebd2 = 11, 0x8ebe0 = 10).
- v is s16. Negative values would index garbage frames; this is not guarded.

### 3.8 Weapon icon and ammo (`hud_draw_weapon` 0x2ed70)

**Icon.** When the current weapon slot w = word 0x93884 changes and w ≠ −1:
- call `hud_blit_3pages_deferred(76, 18, [0x93388 + 4w])` 0x2f928;
- this `mx_blit`s frame 0 of the slot's WRADAR icon (44×24, opaque) at (76,18) on the back page;
- it then queues the same blit for the next 2 frames (queue 0x8eb50: 10 × {u16 count = 2, x, y, ?, sprite ptr}), flushed by `hud_deferred_blit_flush` 0x2f8c0 at the start of `hud_update`.
- Net effect: the icon ends up on all 3 pages.

Icon file per slot s and level L = word 0x915b8 + 8s (1..4), from table 0x8693c[5s + L − 1] via `load_radar_icons`:

| slot | L1 | L2 | L3 | L4 |
|---|---|---|---|---|
| 0 | WRADAR11 | WRADAR14 | WRADAR12 | WRADAR13 |
| 1 | WRADAR21 | WRADAR22 | WRADAR23 | WRADAR24 |
| 2 | WRADAR31 | WRADAR34 | WRADAR32 | WRADAR33 |
| 3 | WRADAR41 | WRADAR42 | WRADAR43 | WRADAR44 |
| 4 | WRADAR52 | WRADAR51 | - | - |

**Ammo.**
- a = word 0x915bc + 8w. Digits are a/100 (not reduced mod 10), (a%100)/10 and a%10, at (104,11), (108,11), (112,11), using `mx_blit3`.
- Base frame: if `ammo_flash_ctr` word 0x93892 > 0, it is decremented and the base is 23 (red). Otherwise the base is 13 (green). The fire routines set the counter.
- If w == −1, all three digits show base+0.
- Caches: 0x8ec06/0x8ec02/0x8ec04.

### 3.9 Armour (`hud_draw_armor` 0x2f9a8)

Type t = word 0x92598: 0 none, 1 steel, 2 titanium, 3 plastisteel. RADAR2 frames 0..3 show a car outline with the type plate; frames 4..7 are the same in red.

- **Flash.** `player_take_damage` 0x31f88 calls `hud_armour_flash_add` 0x2eef0, which adds to `armour_flash_ctr` word 0x8ec22, clamped to word 0x8f7a4. While the counter is nonzero, each frame:
  1. decrement it, flooring at 0;
  2. if (counter & 2), draw frame t with `mx_blit3`; otherwise draw frame t+4 with `mx_blit` (back page only);
  3. invalidate the hull and armour-digit caches.
  The plate therefore blinks red for 2 frames, then normal for 2 frames.
- **Normal.** When t ≠ cache (word 0x8ec24), draw frame t with `mx_blit3` at (240,5) and invalidate the same caches. The 48×37 sprite covers the hull digits, so they must be redrawn after it. `hud_draw_hull` is called next.
- **Value.** v = word 0x9259c >> shift[t], with shift = [0, 0, 1, 2] (words 0x8715a + 2t).
  - **GUESS**: this scales each type's maximum to 100.
  - Digits: v/100, (v%100)/10, v%10, as CABFONT 0..9 (cyan) at (272,28), (276,28), (280,28), using `mx_blit3`.

### 3.10 Hull (`hud_draw_hull` 0x2ef18)

- h = hull word 0x93920 (`reset_player_inventory` sets 400). The displayed value is v = h >> 2, i.e. **percent**.
- Colour base: h < 120 → 74 (red); h < 240 → 64 (yellow); otherwise 54 (green). These are 8×9 digits.
- If v ≥ 100: draw "100" in green (frame 55 at x = 265; frame 54 at x = 273 and 282), once (cache 0x8ec08 = 0x37).
- Else: draw frame 84 (blank) at x = 265, base + (v%100)/10 at x = 273, and base + v%10 at x = 282.
- All at y = 6, using `mx_blit3`. Redraw when the cache ≠ 0x54 or a digit changed.
- The '%' sign is part of CAB.IMG at about (290,8).

### 3.11 Target / compass panel (`hud_draw_target_compass` 0x2e4e0)

This is the bottom-right monitor (screen x 256..313, y 157..197), with "KM" printed in CAB.

**Mode label.** Index `target_label_id` word 0x87156 into string table 0x87114:

| index | label | index | label |
|---|---|---|---|
| 0 | `FOR HIRE` | 8 | `BOMB JOB` |
| 1 | ` REPAIR ` | 9 | `DROP OFF` |
| 2 | ` WEAPON ` | 10 | `FLY BOSS` |
| 3 | `PICK  UP` | 11 | `MAD MOB!` |
| 4 | `  EXIT  ` | 12 | `ZOMBIES!` |
| 5 | `GANG JOB` | 13 | `TOILETS!` |
| 6 | `HIT CAR ` | 14 | `FOOTBALL` |
| 7 | `PACKAGE ` | 15 | `ZOO MOB!` |

Each label is 8 FONT2 characters. They are drawn opaque at panel (270,22) when the index ≠ cache word 0x87158.

**Target vector** (dx, dy) in map cells, as camera − target. The kind of target is `target_kind` word 0x937c0. **GUESS**: it is set from the city-map destination choice; 2 = mission.

- If kind == 0 or mission state word 0x9390a == 99: label = 0.
- No passenger and kind == 0:
  - if `target_pickup_ping` word 0x937ae ≠ 0 (set by fare code 0x1fb36, cleared at the end of this function every frame): label = 3, target = (dword 0x93490, dword 0x9348c);
  - otherwise, if the drawn label ≠ 0, redraw all 8 arrows dim (`hud_compass_helper` 0x2eb28).
- zone 5 (tunnel): target = cell (table 0x86d8a/0x86d8c)[byte 0x9313e]; label = 4.
- kind 2 (mission): the target depends on |0x9390a|:
  - 1: a street-pool object (word 0x870b0 index) or 0x93490/0x9348c;
  - 4..5: object word 0x93912 or 0x93490/0x9348c;
  - 2..3 and 6..10: 0x93490/0x9348c;
  - 99: (0,0).
  - Other values leave dx/dy uninitialised (bug).
  - Variants round toward zero ((a−b)/512) or floor ((a>>9) − (b>>9)).
- Other kinds: `sub_51710` gives camera cell − (map destination [0x932cc]/[0x932d0] >> 9 − per-zone offset/2 from table 0x8c70c). Label = 2 if kind == 3, else the kind.

**Arrow** (only if kind ≠ 0 or ping ≠ 0):

```
if (dx == 0 && dy == 0) sector = (++word 0x87154) & 7                     // spins one step per frame
else {
  a = atan2_deg(dx, dy)                                                   // 0..359, atan2(dy, dx) in degrees, table 0x88868
  a = a + (view_heading_word 0x9387c >> 4) + 90 + 11                       // the >>4 converts 1/16° to degrees
  if (a > 359) a -= 360;  if (a > 359) a -= 360;
  sector = a / 45                                                         // 0 = ahead (top), clockwise
}
```

- When the sector ≠ cache word 0x8ec20: redraw the old sector dim (frame 8+old), then the new one lit (frame `sector`), both `mx_blit` opaque at the panel position for that sector (table 0x870b2, words x, y per sector):

| sector | 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 |
|---|---|---|---|---|---|---|---|---|
| panel x,y | 280,7 | 293,13 | 302,21 | 293,34 | 280,40 | 266,34 | 256,21 | 266,13 |
| screen y | 157 | 163 | 171 | 184 | 190 | 184 | 171 | 163 |

- `atan2_deg` 0x30980 uses the table t[i] = trunc(deg(atan(i/256))), i = 0..255. Ties |x| == |y| return 45/135/225/315.

**Distance** (always drawn):
- d = trunc(sqrt(dx² + dy²) × 10.0) when kind ≠ 0 or ping ≠ 0, else 0. The ×10 constant is the double at 0x82ae2; `__CHP` 0x53ce2 truncates.
- Shown as `D3 D2 . D1 D0`: (d%10000)/1000 at x = 270, (d%1000)/100 at 274, '.' (WAYP2 21) at 278, (d%100)/10 at 282, d%10 at 286.
- All at panel y = 28 (screen 178), as WAYP2 frames 22+digit, `mx_blit`.
- 1 map cell reads "00.10". **GUESS**: 1 cell = 0.1 km on the "KM" display.

Known quirks: `hud_reset_target_caches` 0x2f1c4 resets the arrow and label caches. When the label returns to FOR HIRE, the arrows are dimmed but the arrow cache is not reset. The next target in the same sector would then not light up.

### 3.12 Heading strip (`hud_draw_heading_strip` = `hud_draw_gauge_9387a` 0x2eb84)

```
deg = view_heading_word >> 4  (0..359)
idx = deg*4/45  (0..31)
frame = 128 + ((16 - idx) & 31)   // table 0x870d2
```

- Draw with `mx_blit3` at (138,11), CABFONT 24×5, when the frame changes (cache word 0x8ec0e).
- Frames 128..159 are a scrolling N/NE/E/... strip; see the CABFONT sheet.

### 3.13 CD track digit (end of `hud_update`)

When word 0x8ed44 (set by key C → `cd_music_next_track`) ≠ cache 0x8ec1c, draw CABFONT frame (track % 10) at panel (34,30) = screen (34,180), opaque. It sits next to the "CD [TRK]" text in CAB.

### 3.14 Weapon overlays and firing animations

**Static overlays.** `cockpit_draw_weapon_overlays(p)` 0x2c530 draws one overlay per weapon slot s = 0..4 whose level L (word 0x915b8 + 8s) > 0.

- The entry is `*(0x86d00 + s·0x14 + L·4)` → {name, s16 x, s16 y, s16 frame (−1 = none), &sprite ptr}.
- p = 0: `mx_blit3_t` (load time, before the mask is built, so overlays **block the windscreen**). p = 1: `mx_blit_t` on the back page.

| slot | L1 | L2 | L3 | L4 |
|---|---|---|---|---|
| 0 front gun | OW11 @138,40 | OW14 @126,41 | OW12 @126,40 | OW13 @127,40 |
| 1 | OW21 @244,118 | OW22 @276,106 | OW23 @280,108 | OW24 @274,122 |
| 2 | OW31 @0,119 | OW31 @0,119 | OW31 @0,119 | OW31 @0,119 |
| 3 | "owl41.spr" (file missing), frame −1: nothing | | | |
| 4 | OW52 @49,105 | OW51 @62,124 | - | - |

All overlays use frame 0.

If slot 4 has level 2 (OW51), `cockpit_ow51_covers` 0x2df9c also draws covers over the empty launcher tubes, using ammo word 0x915dc:
- 0 → covers 1, 2, 3;
- 1 → covers 2, 3;
- 2 → cover 3.
Cover i is OW51 frame (3, 2, 1)[i−1] at x = (198, 143, 81)[i−1], y = 124. `weapon5_launch_cover` 0x2df1c adds a cover when a tube fires (**GUESS**).

**Firing animations** (`cockpit_indicators_draw` 0x143f0, mode 2, after the view blit; all on the back page unless noted):

- **Front gun**, when flag word 0x938ac ≠ 0 (cleared after the draw). The behaviour depends on slot-0 level word 0x915b8 (jump table 0x143e0):
  - **L1** (`cockpit_weapon_icon_b` 0x145b8, OW11):
    - i = word 0x938a8, incremented, wraps after 13.
    - `mx_blit_t` frame `tbl[i].a` at (138,40). If `tbl[i].b` ≠ 0, also frame `tbl[i].b` at (148,57) (muzzle flash).
    - tbl 0x841be: (1,0) (0,2) (1,0) (0,3) (1,0) (0,4) (1,0) (0,5) (1,0) (0,6) (1,0) (0,7) (1,0) (0,4).
    - If 0x938ac == 99: frame 0 via `mx_blit3_t` (rest).
  - **L2** (`cockpit_weapon_icon_c` 0x14688, OW14):
    - i = word 0x938bc. Frame i at (126 + dx[i], 41 + dy[i]), `mx_blit3_t`.
    - dx,dy table 0x841f6: (0,0) (30,3) (28,3) (−6,0) (−6,0) (−2,0). Value 99 → frame 0 at (126,41).
  - **L3** (`cockpit_weapon_icon_a` 0x144d4, OW12):
    - Every word 0x8f792 frames (≈ 12 Hz), i = (i+1) % 3.
    - Frame i at (126,40), plus frame (3, 4, 5)[i] at (133,61). Value 99 → frame 0 via `mx_blit3_t`.
  - **L4** (OW13): frame = word 0x8423e[word 0x93888] (0, 1, 0, 1, ...; −1 = none) at (127,40).
- **Slot 1**:
  - word 0x938be == 1: OW21 sequence (1, 2, 1, 0, 0, 0, stop) at (244,118).
  - word 0x938be == 2: OW23 sequence (0, 1, 2, 1, 0, 0, 0, stop) at (280,108).
  - Sequence tables are 0x8421e and 0x8422c; the index is word 0x938ba, and 99 ends the sequence.
  - word 0x9388e ≠ 0: OW2x frame word 0x9387e + 1 at (276,122), or frame 0 via `mx_blit3_t` when the value is 99.
- **Slot 2** (word 0x938a6 ≠ 0): OW31 sequence (0, 1, 2, 3, 0, 0, 0, stop) at (0,119); table 0x8420e, index word 0x938c2.
- **Slot 4 L1** (`cockpit_warning_light_anim` 0x14850, flag word 0x938ae): **this is not a warning light.**
  - The fire code keeps the flag > 0 while firing. Each frame the flag's sign is flipped; a frame that finds it < 0 restores frame 0 (`mx_blit3_t` at (49,105)) and stops.
  - Active: OW52 frames 1..5 cycle at (95,104).
  - While word 0x938a0 ≠ 0: also frame 6+k (count down) or 8+k (count up), k = word 0x93896 cycling 0..2, at (56,64).
  - It starts looping sample 0x29 (with 0x938a0) or 0x28 (without), and stops the other loop.

Transparent animation frames are drawn over whatever the page holds. A port should draw them over the static overlay every frame and drop them when the flag clears.

### 3.15 Effects drawn into the 3D view buffer (visible only through the windscreen)

Called by `cockpit_overlay_think` 0x2d114; the windscreen splats are drawn only in mode 2.

**Windscreen splats** (12-slot list 0x8ea90, 16 bytes each: {x, y, seq ptr, step timer}):
- `windscreen_splat_spawn(type, variant or −1)` 0x2cff0 picks variant = rand%3 when −1. Callers include `player_ram_objects` 0x2e240 and the 0x14a6c/0x1d854/0x1dcd4 hit code.
- Position:
  - type 0/1: x = (rand%100)·2 + 40, y = rand%60 + 70;
  - type 2: x = rand%200 + 60, y = 138, plus sound 0x14.
- Frame sequences of DAMAGE.SPR (pointers 0x86fa4[type·3 + variant], terminated by 99):

| type | variant 0 | variant 1 | variant 2 |
|---|---|---|---|
| 0 | 28, 29, 30×19, 31, 32, 33 | 34, 35, 36×20, 37, 38 | 39, 40, 41×20, 42, 43 |
| 1 | 0..9 | 10..16 | 17..23 |
| 2 | 25, 25 | 26, 26 | 27, 27 |

- Draw `spr_draw_scaled_c(DAMAGE, offscreen_buf, frame, x, y, 0x100, shade 0)`, centred, scale 1:1. Advance one step every word 0x8f792 frames (≈ 12 Hz).

**Side-gun muzzle flashes** (mode 2, or special type < 2):
- OW61 (linear) via `spr_draw_scaled_tl` at (32,130) frame word 0x938b0, when flag word 0x938a4 is set;
- at (259,130) frame word 0x938c0 + 6, when flag word 0x9389c is set;
- each flag is cleared after one draw.

In side views with special type ≥ 2, the uzi is drawn instead (§2.3).

### 3.16 Passenger porthole (`cockpit_draw_porthole` 0x50040)

CAB has a round area of **colour 79** at top left (x 5..48, y 1..43).

When a passenger is aboard (word 0x88c4c), the code draws into all 3 pages. This happens at level start, after bays and options, and when returning from the city map (where passengers are picked up).

- Fare type word 0x9390e ∈ {5, 7, 11}: WAYP2 frame 32 (48×45 ring) transparent at (4,0), then the MONI sprite (`[0x8e8a0]`, 40×27) transparent at (8,8). **GUESS**: these fare types carry an object, not a person.
- Otherwise: a 40×45 passenger portrait (`build_passenger_portrait` 0x4fbfc, from a BODA render) is copied to x = 8 (x 10 rounded down to a 4-pixel boundary), y = 0. **Only pixels whose current value is 79** are replaced (`blit_keyed_colour79` 0x4f990). Rows 50, 250 and 450 of VGA memory are row 0 of each page.

`cockpit_clear_porthole` 0x50150 (E key eject) draws WAYP2 frame 32 at (4,0) on all pages.

---------------------------------------------------------------------------------------------------
## 4. Palette in the cockpit

- **The cockpit uses the zone palette.** In-game the DAC holds 0x92dc0, which `load_zone_palette_and_shade_tables` 0x2b854 loads from the zone's `*FLOOR.IMG`. `game_main` fades in from it (0x10435). CAB.IMG and LDOOR35.IMG are decoded with throw-away palettes.
- CAB uses indices up to 175. In the variable ranges (80..90, 176..255) it only uses 85..87; LDOOR35 uses 85..90. Between zones these entries differ by at most 1/63, so the cockpit looks the same in every zone. WAYP2, RADAR2, FONT2, OW* and WRADAR* use no zone-dependent indices; WHEELSPR, CABFONT and UZISPR2 use 85..87. Use `palette_ingame_<zone>.bin`.
- Colour 0 in the zone palette is black. Opaque HUD blits draw black where their sprites have 0.
- **No palette cycling and no damage/hull palette flash.** The only DAC writes during play are:
  - `screen_flash_white_think` 0x354b4. This is an object think spawned by `random_explosions_think` 0x46561 (mission explosions) and by `sub_297bc` → 0x296ac (**GUESS**: a big weapon blast). It sets all 256 DAC entries to (63,63,63) for one frame. Its think then becomes `dac_set_main_palette` 0x3547c, which reloads 0x92dc0 to the DAC on every later frame of that object.
  - `fopen_wait_cd` (CD prompt) and the fades when entering or leaving menus, bays and the map.
  - `pal_copy_entry` is used only in the shop screens.
- Damage feedback is entirely sprite-based: the red armour plate blink (§3.9), red ammo digits (§3.8), windscreen splats (§3.15), and the white battery blink (§3.4).

---------------------------------------------------------------------------------------------------
## 5. Text shown while driving

### 5.1 Message ticker (`hud_draw_ticker` = `hud_draw_mission_timer` 0x2fc04)

Every frame in mode 2 while `ticker_msg_id` word 0x937aa ≠ 0. The string is the pointer at 0x87164 + 4·id:

| id | text | id | text |
|---|---|---|---|
| 1 | NOW ENTERING COMMERCIAL ZONE | 8 | PASSENGER PICKUP |
| 2 | 2 MINUTES FOR ROUGHING | 9 | PACKAGE EJECTED, EXIT AREA! |
| 3 | MISSION COMMENCING | 10 | ENEMIES LEFT =nnn |
| 4 | TIME UP...MISSION FAILURE | 11 | BOSS STRENGTH=nnn% |
| 5 | MISSION COMPLETED | 12 | KILLING IS NOT NICE |
| 6 | PACKAGE EJECTED. | 13 | TOILETS LEFT =nnn |
| 7 | "  " | 14 | (spaces; used to clear) |

Rendering (19 cells of 4×5 FONT2 at panel x = 4 + 4i, y = 42, i.e. screen x 4..79, y 192..196, opaque):

```
p   = ticker_pos (word 0x937a6)
s   = str + max(0, p - 18)
if (*s == 0) {                         // text has scrolled completely out
    ticker_pos = 0; ticker_count++ (word 0x937a2)
    if (ticker_count >= 1) { draw 19 blanks; ticker_msg_id = 0; return; }   // always true after set
}
lead = max(0, 18 - p): draw 'space' (FONT2 frame 0) in cells 0..lead-1
cells lead..18: next char of s, or ' ' after the terminator
if (!paused word 0x93934) {
    if (id is 10, 11 or 13) { if (p < 18) p++; }    // these stop when left-aligned and stay
    else p++;
}
```

- The text enters at the right edge and moves 4 px per **frame** (frame-rate dependent). It scrolls out to the left once, then the ticker clears.
- Messages 10, 11 and 13 park left-aligned and stay until something else changes the id.
- Setters:
  - `hud_ticker_set(id)` 0x2fbbc always restarts. Ids used: 11, 10, 6, 14, 5, 13.
  - `hud_ticker_set_if_idle(id)` 0x2fbdc only starts a message if none is running. Ids used: 8 (pickup), 3 (mission start).
- `hud_ticker_set_number(id, 14, value)` 0x2fd88 writes three characters `'['+digit` into the string at offset 14, over the "...". FONT2 frames 59..68 are **red digits**. It is used for ENEMIES LEFT (word 0x9390c), TOILETS LEFT, and BOSS STRENGTH (a percentage).

### 5.2 Target label

The 8-character FONT2 label in the compass monitor (§3.11), redrawn when it changes.

### 5.3 Centre-screen messages (FONT.SPR, through the windscreen)

`draw_start_message` 0x3d2c0, `draw_game_over_message` 0x3d340 and `draw_paused_message` 0x3d360 run every frame from the main loop while `overlay_message_id` word 0x9392a is set. They use `font_draw_string` 0x3d418, which draws FONT.SPR (linear) glyphs into **`offscreen_buf`**:

- `spr_draw_scaled_tl` at scale word 0x88cba = 0x100 (1:1), shade word 0x88cbc = 0;
- glyph = frame c − 0x20, advance = glyph width;
- '\n' or x > word 0x89e22 (320) wraps to x = word 0x89e20 (0) with y += 8.

So the messages are visible only through see-through pixels:

| id | line 1 at (96,88) | line 2 at (96,96) |
|---|---|---|
| 1 | WELCOME TO QUARANTINE | PRESS ANY KEY TO START |
| 3 | WELCOME TO OLD KEMO / THE CORE / THE PARK / THE PROJECTS / THE WHARF (by zone word 0x9391a) | PRESS ANY KEY TO CONTINUE |
| 2 | "                  GAME OVER" | - |
| pause | "                  GAME PAUSED" | PRESS ANY KEY TO CONTINUE |

They last until the player presses a key (state machine in `game_main` / `pause_loop`).

### 5.4 Not shown while driving

- The passenger dialogue (`fare_text_typewriter_step` 0x4fdd8, MAPICONS font with `mx_blit640_t`) and the MONI/PACK pictures belong to the **city map screen** 0x50260.

---------------------------------------------------------------------------------------------------
## 6. Corrections to existing names / notes

| address | current name | what it is |
|---|---|---|
| 0x2fc04 | hud_draw_mission_timer | 19-character scrolling **message ticker** (§5.1). The fare countdown is in 0x2f3a0. |
| 0x2eb84 | hud_draw_gauge_9387a | heading strip at (138,11) |
| 0x2f1e0 | hud_draw_gauge_915e2 | special-item count (rolling digits) |
| 0x2f738 | hud_draw_gauge_92592 | battery charge |
| 0x2f8c0 | hud_draw_gauge_8eb50 | flush of the 3-page deferred blit queue |
| 0x14850 | cockpit_warning_light_anim | slot-4 (OW52) weapon firing animation plus its loop sounds; the "cockpit_*" functions at 0x144d4..0x147b8 are per-weapon firing animations, not lights |
| 0x2e4e0 | hud_draw_target_compass | not a guess; see §3.11 |
| 0x93918 | zone_fx | its low word is the 3-frame cockpit redraw counter (§2.2); the zone is word 0x9391a |
| engine.md §7 | "hud_update draws once, never flips" | correct for the panel. The top gauges (ammo, hull, armour, heading, special count, battery) are drawn into all three pages with `mx_blit3`; the radar is redrawn on the back page every frame. |

