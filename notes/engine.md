# Quarantine (1994): engine and program structure

This covers SKIPIT.EXE (Watcom C/C++32 1994, DOS/4GW LE, flat model). The other notes cover the file formats: `images.md`, `maps.md`, `sprites.md` and `text_audio.md`.

All addresses are absolute linear addresses:
- obj1 is code at 0x10000.
- obj2 is 16-bit code at 0x70000. It is a dead copy of the joystick routines.
- obj3 is data at 0x80000. BSS runs from 0x8e660 to 0xaa41c.

Function names are in `tools/names_core.txt` and the other `tools/names_*.txt` files. When names clash, `annotate.py` uses the file it loads last. The annotated listing is `out/obj1_annot_core.asm`. Use `tools/core_funcs.py` to rebuild or query the function database (`build`, `dis`, `info`, `tree`, `xref`, `dd`).

"(guess)" marks anything not verified.

---------------------------------------------------------------------------------------------------
## 1. Binary layout

| Range | Contents |
|---|---|
| 0x10000-0x5316a | game code. The last game function is `per_second_update` (0x53108). |
| 0x5316b-0x5402f | Watcom CLIB: stdio, string, rand, `int386`, `_dos_*` |
| 0x540f2-0x5bfff | HMI SOS: TIMER, DIGI and DIGI-DETECT, plus the loader for `hmidrv.386`/`hmidet.386`. Some CLIB is mixed in. |
| 0x5c000-0x6136f | more CLIB: heap, startup, DOS/4G helpers, and the FP emulator (5d7fc...). |
| **0x8a059-0x8a4ea** | **hand-written Mode X assembly stored in the data object.** It is called through self-relative fixups (type 8). |
| 0x8b2e8-0x8b4d8 | table of every object think-function pointer. Saving and loading translate think pointers to and from indices in this table. |

Entry 0x539f0 `_cstart_` jumps past the copyright string to 0x53a6a. That code:
1. detects the DOS extender (`int 21h AH=30h` with EBX='PHAR'; 'DX' = DOS/4G);
2. sets up the PSP and environment;
3. zeroes BSS (0x8e660..0xaa41c);
4. runs `__InitRtns` (0x59b04, table 0x8e620);
5. calls `__CMain` (0x59ab4), which calls **`game_main(argc, argv)` = 0x1015c**, then `exit` (0x53e17).

### Watcom runtime functions found

All use the register calling convention: eax, edx, ebx, ecx.

| Function | Address |
|---|---|
| fopen | 53302 |
| _fsopen | 532e7 |
| fread | 53398 |
| fwrite | 53808 |
| fclose | 53562 |
| fseek | 53ee5 |
| ftell | 53fe1 |
| fgetc | 54825 |
| fputc | 54beb |
| fflush | 54c8f |
| open | 5815a |
| _sopen | 5817e |
| close | 584a8 |
| lseek | 587cb |
| write | 598e3 |
| sprintf | 536b7 (cdecl) |
| printf | 53d11 |
| __prtf | 58843 |
| system | 536e7 |
| getenv | 5923d |
| stricmp | 53750 |
| atoi | 54011 |
| atof (guess) | 54a42 |
| memset | 537f0 |
| memcpy | 5515a |
| rand | 537bc (LCG `*0x41c64e6d+0x3039`, returns `>>16 & 0x7fff`) |
| srand | 537e0 |
| time | 53789 |
| malloc | 53d33 |
| free | 53e45 |
| exit | 53e17 |
| abs | 53d0a |
| setjmp | 54988 |
| segread | 54a1a |
| int386 | 53cc6 |
| int386x | 56f8a |
| _dos_getvect | 54068 |
| _dos_setvect | 5409c |
| inp | 540c7 |
| outp | 540cf |
| getch | 56f6d |
| __CHK (stack probe) | 584b6 |
| qsort | 54d1d (the renderer uses it to sort objects in BSP leaves) |

### HMI SOS (linked statically)

**Timer:**
- `sosTIMERInitSystem` 540f2 (rate, flags). 0xff00 means the DOS rate; otherwise the PIT divisor is 0x1234dc/rate.
- `sosTIMERUnInitSystem` 541ce
- `sosTIMERRegisterEvent` 54208 (Hz, far callback, &handle). It reprograms the PIT to the fastest rate any event needs.
- `sosTIMERRemoveEvent` 5452a
- The ISR body is at 54738.

**Detection:** `sosDIGIDetectInit` 55194 (loads hmidet.386), `FindHardware` 5532d, `GetSettings` 55b9c, `UnInit` 552c2.

**DIGI:**
- `sosDIGIInitSystem` 561d5
- `sosDIGIInitDriver` 5626b (loads hmidrv.386)
- `sosDIGIUnInitDriver` 56acf
- `sosDIGIStartSample` 56fb8
- `sosDIGIStopSample` 575d1
- `sosDIGISampleDone` 583bd
- 57e7d (guess: set sample rate or pitch)
- `sosGetErrorString` 55e25

---------------------------------------------------------------------------------------------------
## 2. Startup: `game_main` (0x1015c)

1. **Command line:**
   - `argv[1]=="sassy" && argv[2]=="version"` sets 0xa9150=1. The only use is in `passenger_random_appearance` (0x44d40), where it switches to a different scheme for picking random portrait parts. What that looks like is a guess.
   - If the last argument is `"noengine"`, 0xa9558=1 and the looping engine sound is not played.
2. `load_install_config` 10010 reads cdtype.dat (to 0x8e700), cd.dat (CD path, to 0x8e660) and normal.dat (install directory, to 0x8e6b0). When running from CD it calls `system("D:")` and `system("cd \\...")`. Config and save files always come from the install directory.
3. `mscdex_init` 4bd7c: CD-audio through MSCDEX (int 2Fh, via DPMI).
4. `srand(time(0))`.
5. `load_game_enc` 455fc: GAME.ENC holds the start money (0x93926), the weapon and repair price tables, and weapon damage.
6. `sound_init` 4a41c:
   1. Read %s\sound.dat, a u16 SOS device id; 0 means no sound.
   2. `sosTIMERInitSystem(0xff00)`.
   3. Detection: `DetectInit`, `FindHardware`, `GetSettings`.
   4. `sosDIGIInitSystem`, then `sosDIGIInitDriver` at 11000 Hz (0x2af8).
   5. Register a 30 Hz timer event for the driver's DMA service.
   6. Set `sound_enabled` (0xa9556).
7. `sound_load_vocs` 4a63a: loads 44 VOC files (name table 0x8bf36) into DOS memory allocated with DPMI int 31h/0100h. Each 12-byte entry at 0xa9280 holds rate, length and pointer.
8. 30924: `sosTIMERRegisterEvent(0x13 = 19 Hz, timer_tick_cb 308fc)`. This is the game clock.
9. Video setup:
   - `video_save_mode` 10ad0, then `video_set_mode13` 10b00.
   - `ModeX_Init` 8a059, then `ModeX_EnableSplitHUD` 8a2a3, then `ModeX_DisableSplitHUD` 8a3ea.
   - `alloc_main_buffers` 2b120 and `alloc_map_buffers` 2b47c. These print "Not enough memory.." and exit on failure.
10. `kbd_install_isr` 2c920: hooks int 9 with `kbd_isr` 2ca64 (old vector saved at 0x8e9c0).
11. 3fd60 (render tables, guess), `obj_clear_all` 32a20, `render_set_funcptrs_init` 3d170 (high detail).
12. `load_input_dat` 30420. INPUT.DAT starts with "TM" (ThrustMaster), "J2" or "J3" (joystick), or anything else for keyboard. It is followed by 20 calibration bytes. For joysticks it registers a 19 Hz SOS event `joy_timer_poll` 2ff60, which times port 0x201 against the PIT.
13. `copy_protection_check` 47c44 (section 9). If it fails, `game_state=0` and the program exits.
14. Front end and attract loop:
   1. `load_effect_sprites` 2c328.
   2. `show_gametek_logo` 2aff4, then `show_ieglow_logo` 2b084.
   3. Loop:
      1. `play_title_fli` 2b0fc (title.fli + qtitle.voc through `fli_play_with_voc` 4b4e3). A key leaves the loop.
      2. Otherwise `slideshow(0)` 2adfc (drakess*.img).
      3. Then `story_scroller(0)` 4a210 (intro.fli, then the prologue text scrolled with font.spr).
      4. Repeat.
15. Zone 1 is selected, then `reset_level_state` 326a8, `reset_player_inventory` 3297c and `options_menu(0)` 2aa7c.

### The state machine

`game_state` is the byte at 0x93956:

| Value | Meaning |
|---|---|
| 0 | quit |
| 1 | playing |
| 2 | game over |
| 3 | (re)start the level (new game, loaded game, next zone) |

Options menu (2aa7c/2ad04, option.img + optionc.spr):

| Item | Action |
|---|---|
| 0 | New game: state 3 |
| 1 | Resume (in-game only) |
| 2 | Load, through `save_load_menu(1)` 46fc0 |
| 3 | Save (in-game only), through `save_load_menu(0)` |
| 4 | Quit: state 0 |

**Level (re)start (0x102d5):**
1. `ldoor35` screen (2bba8), `show_wait_screen` 2c198.
2. `level_load` 2b530 loads per zone: actors, walls (WALLn/OBJECTS sprites), CITY.BLK/BSP, floor image, palette and shade tables, radar icons, COLLDAT/TRIGDAT, sky.
3. `level_start` 2b704, then 45340 (initialises animated blocks).
4. The overlay message is set: `overlay_message_id` 0x9392a = 1 for a new game, 3 when arriving in a new zone. A loaded game starts paused instead.
5. kemomap1.zzz palette, then `render_three_frames` 133e4 to fill all 3 VGA pages.
6. Fade in, start the engine sound and CD music, `game_state=1`.

**Shutdown** (when `game_state` leaves 1):
- Game over (state 2): show folderf5.img and folderf6.img, wait for a key, go back to the menu.
- Quit (state 0):
  1. `free_main_buffers` 2b4a0, mode 13h, `video_shutdown` 2b384 (restores the original video mode), `kbd_restore_isr` 2ca44.
  2. 30944 removes the timer event, `sound_shutdown` 4a9f3, 4c318 stops CD audio.
  3. Open/close q.exe through `fopen_wait_cd`.
  4. `system("%c%c")` and `system("cd %s")` return to the original drive and directory.

---------------------------------------------------------------------------------------------------
## 3. The main loop (inside `game_main`, 0x10458 to 0x106f4)

There is no frame limiter. Three Mode X pages are rotated by `ModeX_PageFlip` without waiting for vsync, so the game runs as fast as it can. All motion is scaled by the measured frame rate `fps_measure` (0x937d0).

```
while (game_state == 1) {
    sound_engine_update   4aca6   engine loop pitch from speed (skipped with 'noengine')
    spawn_dispatch        25240   one of 5 spawn phases per frame + enemy_spawn_periodic 48a40 every 40 frames
    obj_run_all           32b78   think(slot) for slots 0..49 of obj_table 0x8fc20 (see section 4)
                                   - slot 0  player_think 31210: input, physics, collisions, triggers, hotkeys
                                   - slots 1..47: particles, animated textures, smoke, street actors/AI, projectiles;
                                     each visible object queues itself with drawlist_add 412e0/4138c
                                   - slot 48 render_view_think 40e0c: renders the 3D view into offscreen_buf 0x93370
                                   - slot 49 cockpit_overlay_think 2d114: damage/effect overlays
    hud_update            2e380   HUD mode 2: changed gauges drawn straight into the VGA split-screen area (0xa0000)
    obj_hitflash_decay    14a30   (guess)
    if overlay_message_id: draw_start_message 3d2c0 / draw_game_over_message 3d340
    if pause_flag 0x93938:  pause_loop 133b0; continue
    if menu_request 0x9393c: options_menu(1); maybe restart level; continue
    if screen_request 0x9380c (1..4, jump table 0x1014c):
         1 bay_sequence 10df4 (weapon/repair shop), 2 city_map_screen 50260(1),
         3 baylink_exit_terminal 12d04, 4 zone finished -> leave_scity 2c854 or play_ending 10918; continue
    per_second_update     53108   (guess) fare meter / timer bookkeeping when game_seconds changes
    (*fp_blit_view)(offscreen_buf)  390f0: copy see-through spans of the 3D view into the back page
    cockpit_indicators_draw 143f0  weapon icon / warning lights on the back page
    every 4th frame: frame-time sample = 70*4 / (5*ticks_this_window), fps_measure = mean of last 4 samples;
                     game_seconds 0x933f4 = total ticks*5/91; update_framerate_tables 10844
    hud_split_sync        31e80   enable or disable the split-screen HUD to match hud_mode
    ModeX_PageFlip        8a222
}
```

### Timing

- `timer_tick_cb` (0x308fc) is an SOS timer event registered at 19 Hz. It increments `timer_ticks` 0x937ce and `ticks_this_window` 0x937d4.
- Game seconds are ticks × 5/91, which means the code assumes 18.2 ticks per second.
- `update_framerate_tables` rebuilds 0x8f9a0[i] = i·12/fps and 0x8f790[i] = i·fps/12 whenever fps changes by more than 3. Movement code converts per-second quantities to per-frame through these tables, or by dividing by `fps_measure`.
- The SOS sound DMA service runs as a separate 30 Hz timer event. SOS sets the PIT to the fastest registered rate.

---------------------------------------------------------------------------------------------------
## 4. Object system

There are 50 slots of 0x7c bytes at 0x8fc20. The think pointer at +0 is both the type and the state; 0 means the slot is free. The slot currently running is in byte 0x9394e.

| Function | Address | Notes |
|---|---|---|
| `obj_spawn(think, group)` | 32acc | Groups (0x88c40): 0 = slots 0..9, 1 = slots 10..29 (the "street pool", indices at 0x930f8), 2 = slots 30..49. |
| `obj_set_think_self` | 32b38 | state change of the current object |
| `obj_set_think` | 32b5c | |
| `obj_kill_self` | 32bc0 | |
| `level_spawn_core_objects` | 2c030 | fills the fixed slots |

The fixed slots:

| Slot | Think function |
|---|---|
| 0 | player cab (`player_spawn_think` 315f4, then `player_think` 31210) |
| | particles 3e1f8 |
| | animated textures 3609c |
| | smoke puffs 2412c |
| | 20 street-pool slots (idle think 4c640) |
| 30..47 | projectiles and effects |
| 48 | render camera `render_view_think` 40e0c |
| 49 | cockpit overlay 2d114 |

Struct offsets (some are guesses):

| Offset | Meaning |
|---|---|
| +4 | z |
| +8, +0xc | x, y (s32, 512 units per map cell) |
| +0x10, +0x12 | vx, vy |
| +0x14 | rotation angle, 1/16 degree |
| +0x16 | size |
| +0x20 | animation frame |
| +0x24 | collision class |
| +0x28 | behaviour |
| +0x3e | collidable |
| +0x42 | max hp |
| +0x46 | hp |
| +0x48 | active state |
| +0x4a | heading |
| +0x4c | speed |
| +0x6c | spawning map cell |

### Player (`player_think` 31210)

Called in this order:

| Order | Function | Address |
|---|---|---|
| 1 | `map_lookup_cell` | 26744 |
| 2 | spin-out | 32008 |
| 3 | knockback | 25d7c |
| 4 | **`player_drive_physics`** | 1ad98 |
| 5 | ram objects | 2e240 |
| 6 | `player_collide_objects` | 26c48 |
| 7 | `player_block_triggers` | 316c0 |
| 8 | camera bob | 31eac |
| 9 | terrain effects | 26514 |
| 10 | `hud_view_mode_update` | 31e08 |
| 11 | view heading | 1b340 |
| 12 | hazard damage | 32114 |
| 13 | `game_key_commands` | 2cb64 |

Wall collision is `player_collide_map` 260c8 (bounce plus damage). Damage goes through `player_take_damage` 31f88 (armour 0x9259c first, then hull 0x93920).

**Physics (1ad98):**
- Speed 0x93418 is 8.8 fixed point. Up accelerates (curve table 0x852a6), Down brakes and reverses, and drag 0x93806 slows the cab when no key is held. All steps are divided by `fps_measure`.
- Steering 0x937fe ramps by 0x93804 per step up to a limit of ±0x93810.
- Heading 0x8ec90 (1/16 degree) changes by steer × speed / fps >> 6.
- Velocity = speed × cos or sin (1.11 fixed point) >> 7.
- Position is kept at 1/8-unit precision in 0x932f0/0x932f4. The world position is 0x93480/0x93484, with z in 0x93488.

### Input

- `kbd_isr` 2ca64 reads port 0x60, acknowledges the PIC, and keeps 0x91458[scancode] (latched presses), 0x914d8 (held keys) and 0x8fba0 (per-key no-autorepeat flags).
- Driving keys: arrows.
- `game_key_commands` 2cb64:

| Key | Action |
|---|---|
| Ctrl | fire (`weapon_fire` 2d454) |
| Alt | cycle weapon |
| Space | special |
| Tab | boost |
| E | eject passenger / toss package |
| M | city map |
| Esc | menu |
| P | pause |
| Q / W | high / low detail (`render_set_funcptrs` 3d224 / `render_set_funcptrs_lo` 3d274) |
| C | next CD track |
| F1-F3 | HUD/cockpit modes (`hud_mode` 0x93924) |

- Joystick handlers are reached through `input_handler_ptr` 0x932c8 (kbd 2ffa0, TM 2ffa8, J2 30194, J3 30304), called from the physics code.

### Other systems (summary from the objects analysis)

- **AI:**
  - `spawn_dispatch` 25240 probes map cells around the cab. Cell bits 10..15 select a spawn template from the table at 0x85d64.
  - Templates spawn city objects and turrets (4c758...4f524), pedestrians (`ped_think` 1b3ec, behaviours 1..15), and enemy vehicles (`enemy_vehicle_think` 17aa0, actor list from ENEMY.ENC).
  - Enemy shots: 2161c/21a38/21e90/21ff0/22d3c.
- **Weapons:**
  - Table 0x915b8 holds 5 × (level, ammo). The current weapon is 0x93884.
  - Fire routines: 28d40, 29840, 277c0, 238b0, plus 2de50/2dea0.
  - Projectiles move with `projectile_move_and_hit` 2dd18. Damage comes from table 0x925b2.
- **Fares and missions:**
  - 0x88c4c means a passenger is aboard. Money is 0x93926.
  - Mission state 0x9390a: negative values are set-up states (`mission_setup_dispatch` 45b9c), positive values are active (`mission_active_update` 4601c, with a countdown).
  - Fare text comes from FARE*.ENC (XOR 0x55).
  - The package-delivery object is 32324.

---------------------------------------------------------------------------------------------------
## 5. Video

**Mode X.** The code is hand-written assembly in the data object at 0x8a059..0x8a4ea:
- `ModeX_Init` 8a059 sets int10 13h, unchains (SEQ 4, GC 5/6, CRTC 0x14/0x17), and clears the pages.
- `ModeX_PageFlip` 8a222 rotates the three page pointers at `vga_page_ptrs` 0x8a040 (0x8a040 is always the draw/back page) and their CRTC start offsets at 0x8a038. It then writes CRTC 0x0C/0x0D without waiting for vsync. This is triple buffering: pages at VGA offsets 0, 0x3e80 and 0x7d00, each 320×200/4 bytes.
- **Split screen for the HUD:**
  - `ModeX_EnableSplitHUD` 8a2a3 moves all three pages up by 0xfa0 bytes (50 lines × 80) and programs the line compare (CRTC 0x18/0x07/0x09) to `vga_split_lines` × 2 − 1 = 299.
  - The top 150 lines show the flipping page. The bottom 50 lines always show VGA offset 0..0xf9f, which is the HUD panel. `hud_update` draws into it once, directly at 0xa0000, and it never flips.
  - `ModeX_DisableSplitHUD` 8a3ea and `ModeX_ReenableSplitHUD` 8a449 are called around full-screen menus.
- Other helpers:
  - `ModeX_SetLogicalWidth` 8a4ab (CRTC 0x13), `ModeX_SetStartAddress` 8a4be and `ModeX_SetPelPan` 8a4d7 are used by the 640-wide scrolling city map 50260.
  - `WaitVRetrace` 8a1fc, `SetTextMode` 8a17a.
- `video_set_mode13`, `video_save_mode` and `video_restore_mode` (10b00/10ad0/10b28) go through int386 int 10h.

**Blitters.** The sprite and font blitters are `mx_blit` 234bc, `mx_blit_t` 232cc, `mx_blit3` 23690 and `mx_blit3_t` 235eb. All are planar with 80 bytes per row; the "3" variants write to all three pages.

---------------------------------------------------------------------------------------------------
## 6. Renderer (`render_view_think` 40e0c, a.k.a. `render_view_cells`)

**This is not a raycaster.** The renderer:
- draws polygons per block (map cell), with BSP ordering inside each block;
- uses the painter's algorithm, with no z-buffer;
- draws walls column by column with affine texturing;
- draws floors and roofs in horizontal spans with per-scanline perspective.

### 6.1 Frame steps

1. Copy the camera (0x93480 x, 0x93484 y, 0x93488 z) to 0x93474.
2. `set_view_window_for_hud` 38f80 picks the view bounds for the current `hud_mode`.
3. `*fp_draw_sky` 0x932d4 runs `draw_sky_or_clear` 3932c. It draws the sky strip ([0x93358]) or fills with colour 0x93953.
   - The sky scrolls horizontally with heading (0x9387c; column = heading/18) and vertically with camera height/4.
   - Whether a zone has a sky is the flag at 0x897aa[zone].
4. `build_rot_grid_tables` 30e90: 17-entry tables at 0x8eca0/0x8ece4 holding k·cos>>6 and k·sin>>6. Block vertices lie on a 32-unit grid, so transforming a vertex only needs table lookups.
5. **Visible cells.** A fixed list of 49 (dx,dy) offsets at 0x8a9b8/0x8a9ba covers a 7×7 area around the camera's cell. It is ordered far to near (rings 3, 2, 1, 0, corners first) and is the same whatever the heading.
   - Map: u16 cells at [0x932f8], row width 0x937ba/0x937bc. Bits 0-6 are the block id (block pointer table 0x8aba8). Bits 8-9 pick one of 4 rotation variants.
   - Each cell's corners go through `xform_points_to_view` 30cc8. The cell is rejected if it is behind the camera or if |x|·256/z ≥ 160 (a 90° field of view).
   - Accepted cells go to `render_block` 4043c (alias `render_cell_block`).
6. `render_block` passes the dynamic objects queued for that cell (draw-list entries from `drawlist_add`, table 0x8f160) down the block's BSP (`bsp_insert_objects` 3f1f0). It then walks the BSP with `render_block_bsp` 4012c:
   - Node type 0 is a wall plane: side = a·(cx−px) + b·(cy−py), back subtree first, then the node's face, then the front subtree.
   - Node type 1 is a leaf: its objects are sorted far to near with `qsort` (comparator 3ff60).
   - Node type 2 is a height split against camera z.
   - Everything emitted is appended to the draw list at 0x9e690: at most 600 entries of 20 bytes, count 0xa1660.
7. `block_animate` 3fdb4 (guess) handles animated blocks.
8. **`render_draw_list` 40964** draws the list in insertion order (far to near):

   | Entry kind | Drawn by |
   |---|---|
   | 0: map object | `obj_draw_world` 42730 |
   | 1: billboard sprite | `actor_draw` 2da48 |
   | 3..0x31: flat floor/roof polygon (texture = kind − 3) | `draw_floor_poly` 417b0 |
   | ≥ 0x32: pointer to a wall face | `wall_draw_segment` 41d9c / `wall_draw_slices` 42258 |
9. **Water (guess).** If 0x88a6c is set, `wave_draw` 3e88c (wave.spr) is drawn at the horizon row, and colour 0x79 is memset below it in all 4 planes.

### 6.2 Math and fixed-point formats

- **Angles:** 1/16 degree, so 0x1680 = 360°.
- `sincos16` 30ae4 uses a quarter-wave table at 0x871a8 (1441 u16 values) where 1.0 = 0x800, i.e. 1.11 fixed point.
- `set_view_angle` 30bd8 stores cos at 0x8ed28 and −sin at 0x8ed2c. Rotations are `(a*cos − b*sin) >> 11`.
- `atan2_deg` 30980 returns whole degrees using a 257-word table at 0x88868.
- **World units:** 512 per map cell. Positions are s32 integers; the player is internally 1/8 unit.
- **Projection:** focal length 256, centre (160,100).
  - sx = x·256/z + 160
  - sy = (h − cam_z)·256/z + 100
  - Near clip is z = 12 for walls and z = 15 for flats.
  - The view is 320 wide. The visible height depends on the HUD mode: about 150 lines with the split-screen HUD, otherwise the cockpit mask decides.
- Lookup tables:
  - 0x9d500[h] = 0x20000/h, the vertical texture step for a column of screen height h (`build_vstep_table` 3b970).
  - 0xa87e8[row] ≈ row − 100, the floor-depth divisor per screen row (`build_row_dist_table` 43ff0).
  - 0x89e08 holds the plane offsets 0, 0x3e80, 0x7d00, 0xbb80.

### 6.3 Floors and roofs

`draw_floor_poly` 417b0:
1. Transform, near-clip and project the polygon.
2. Cull by comparing the surface height with eye height.
3. Hand off to `floor_texture_mapper` 44184. Its 4 rotation cases go through the jump table at 0x44174.

The mapper walks the left and right edges in 22.10 fixed point. For each scanline:
- depth = Δh·256 / rowdist[row];
- the u/v start and step are depth × cos/sin plus the camera offset. This is exact per scanline, like Doom's visplanes.

The span inner loop is `*fp_span_tex` 0x932dc = `span_tex64_hi` 36134. It is **self-modifying**: it writes a RET into the unrolled 320-pixel loop `span_unrolled_hi` 36225 at the x2 entry (entry table 0x88d9d), calls the x1 entry, then restores the byte. Per pixel:

```
texel = tex64x64[((u>>16)<<6 | (v>>16)) & 0xfff]
pixel = colormap[texel]
```

The result goes straight to one plane of the offscreen buffer. Floor textures are 64×64 tiles in a 64 KB-aligned area [0x933e8].

### 6.4 Walls

`wall_draw_segment` 41d9c:
- transforms the wall polyline;
- near-clips at z = 12;
- projects the top and bottom;
- culls back faces, or flips double-sided faces (flag 0x8f5f8 bit 2);
- computes the shade at each end.

`wall_draw_span` 3c0bc and `wall_draw_multi` 3c514 (`*fp_wall_multi` 0x932e8) step across the screen one column at a time. They interpolate top y, bottom y, u and shade **linearly in screen space**, so wall texturing is affine with no perspective correction.
- V step = 0x9d500[h] >> mip. The mip is 1 or 2 for small parameters (guess).
- Columns are drawn by `col_draw_opaque` 397e0 → `col_unrolled_opaque` 398a6 (200 unrolled rows, stride 80, entry table 0x897c8), or by the transparent version `col_unrolled_transparent` 3a778 (entry table 0x89ae8), which skips texel 0. Both use v in 22.10 fixed point.

### 6.5 Sprites

`actor_draw` 2da48:
- scale = size·128/z;
- rejected if z ≤ 15 or scale ≤ 20;
- shade = min(z>>7, 15);
- multi-part sprites when flag 0x80 is set, mirroring when flag 0x40 is set.

The scaling blitter is `*fp_spr_scale` 0x932e4 = `spr_scale_blit` 3b9c0, column-major with a 10-bit step accumulator. The mirrored version is `*fp_spr_scale_flip` 0x932c0 = 3bc0c. Sprites are depth-sorted only through draw-list order and BSP-leaf qsort; there is no z-buffer.

### 6.6 Depth shading (colormaps)

- shade = z·256 / fog, where fog distance is the word at 0x88c58 (110 in play), clamped to 0..0xfff. shade>>6 gives one of 64 levels.
- 0x929c0[64] maps those levels to pointers into **16 colormaps of 256 bytes** (block [0x93320]); the level-to-map mapping is the byte table 0x88c7a.
- `build_fog_colormaps` 34094 builds the colormaps by blending every palette entry toward a fog RGB with factors 0x88c5a[i]/16, then searching for the nearest palette colour.
- Walls and flats interpolate shade per column or per row. The current colormap pointer is 0x93b20.
- While objects are drawn, fog is temporarily changed according to the angle between the object and the view (0x40cff).
- KEMOMAP*.ZZZ is **not** a shade table. It is the 640×400 overview city map, and kemomap1.zzz also supplies the game palette (0x300 bytes read to 0x92ac0 in `game_main`).

### 6.7 Buffers, the cockpit mask, and the blit

- **`offscreen_buf` [0x93370]** is 64000 bytes in **planar order**: plane p at p·0x3e80, 80 bytes per row, pixel (x,y) at p = x&3, offset y·80 + (x>>2).
- The 3D view is seen through the cockpit graphic. `build_view_mask_spans` 38d30 reads the cockpit overlay out of VRAM one plane at a time and builds run-length skip/copy span lists for every HUD mode (0x99630, indexed by 0x9d4d0), where zero pixels count as see-through. It also derives the view bounds 0x9d4b0..0x9d4c8.
- `*fp_blit_view` 0x932d8 = `blit_view_spans_hi` 390f0 copies only those spans from `offscreen_buf` to the back page, one plane at a time (SEQ map mask).
- **Low detail** (key W, `render_set_funcptrs_lo` 3d274):
  - renders only planes 0 and 2, i.e. 160 effective columns;
  - uses alternate unrolled code (table 0x892a1), 361a6, 3be60 and 3c9c8;
  - blits with `blit_view_spans_lo` 391f4, using map masks 3 and 0xC so every byte becomes two pixels.

---------------------------------------------------------------------------------------------------
## 7. HUD

`hud_update` 2e380 runs only in `hud_mode` 2. Each part redraws only when its value changes, straight into the HUD area at 0xa0000 or into all three pages with the `mx_blit3*` variants.

| Part | Function |
|---|---|
| fare meter and money | `hud_draw_fare_meter_money` 2f3a0 |
| radar | `hud_draw_radar` 2ebec (street-pool objects rotated into the cab's frame) |
| target/compass | `hud_draw_target_compass` 2e4e0 (guess) |
| weapon and ammo | `hud_draw_weapon` 2ed70 |
| hull | `hud_draw_hull` 2ef18 |
| armour | `hud_draw_armor` 2f9a8 (guess) |
| steering | `hud_draw_steering` 2f828 |
| boost | `hud_draw_boost` 2e424 (guess) |
| mission timer | `hud_draw_mission_timer` 2fc04 (guess) |
| other gauges | 2f1e0, 2f738, 2eb84, 2f8c0 |

`cockpit_indicators_draw` 143f0 runs after the view blit and draws the weapon icon and blinking warning lights onto the back page. `cockpit_warning_light_anim` 14850 also starts and stops looping alarm samples (4ad56/4ae36/4ae7b/4af5b).

---------------------------------------------------------------------------------------------------
## 8. Sound

- **SOS DIGI only.** No MIDI functions are referenced. Music is CD audio through MSCDEX (functions 4bd7c and 4c*).
- `sound_play(id)` 4a865 fills a sample struct (0x8bfea) and calls `sosDIGIStartSample`. The rate is converted to a pitch as rate·65536/11000.
- The engine sound loops; `sound_engine_update` 4aca6 sets its pitch from speed.
- Full-length VOCs (title and logos) are streamed with `voc_play_stream` 4b010, `voc_stream_service` 4b17c and `voc_wait_done` 4b27c.

---------------------------------------------------------------------------------------------------
## 9. Copy protection (`copy_protection_check` 47c44)

1. Show copy.img with copyfont.spr.
2. Pick a random record `rand()%468` from **pw.enc**. Each record is 8 bytes: 4 words, each XORed with 0x5555.
3. Ask: "PLEASE GIVE THE RESULT OF A PEDESTRIAN WEIGHING <w1> WITH A CAR TRAVELLING AT <w2>MPH. WHAT IS THE FLESH RATIO FACTOR AS INDICATED IN THE MANUAL?"
   - w0 is probably a manual page or table number (guess).
   - The question strings are in the table at 0x8ae58.
4. The player types 3 digits into 0x8e710 (`copyprot_input` 48210). Enter decrements the attempts counter 0xa9244, which starts at 3.
5. `copyprot_check_answer` 47f14 compares the digits with w3.
   - Correct: "WELCOME TO QUARANTINE", return 1.
   - Wrong: "YOU HAVE n ATTEMPTS LEFT", then "THIS IS YOUR LAST CHANCE".
   - After 3 failures: "SORRY / YOUR RESPONSE WAS INCORRECT", return 0. `game_main` then sets `game_state=0` and exits normally.

---------------------------------------------------------------------------------------------------
## 10. Other screens

- **Bay** (`bay_sequence` 10df4, screen_request 1). The bay type (copied to 0x83c34) picks the screen.
  - Type 3 is Weapon King (weapking.img, 11224); otherwise it is the repairman (repairma.img, 11284). Type 2 opens the city map instead.
  - Stock per zone comes from bstock.enc.
  - Buying subtracts price 0x8e76c from money 0x93926 (`bay_shop_select` 1284c).
  - It enters with bays0001.img/bays.kpg and leaves with bays0033.img/bayr.kpg, then rebuilds the HUD.
- **Exit terminal** (`baylink_exit_terminal` 12d04, screen_request 3). It asks for a password, with 3 tries. `baylink_check_password` 13374 does a prefix compare against the per-zone slogan 0x8413c[zone]. A correct password opens the tunnel (`enter_scity` 2c750, zone 5). Three failures show "TAMPERING DETECTED...".
- **City map** (`overview_map_screen` 50260): the kemomap1-4.zzz 640×400 map, scrolled with logical width and pel panning, plus mission location labels (51d38).
- **Save/load** (`save_load_menu` 46fc0): save%d.gam, 5 slots, 7003 bytes each.
  - 1 byte '1' (valid) followed by a 40-byte description.
  - 104 raw memory blocks listed in the table at 0x8afa0. This includes the whole object table, with think pointers converted to indices into 0x8b2e8 (47ae4/47b78).
- **End** (`play_ending` 10918, when zone 4 is completed): end.fli, the endss* slideshow, the epilogue scroller, then cred1-4.img.
- **Pause** (`pause_loop` 133b0): "GAME PAUSED".
- **Game over:** folderf5.img and folderf6.img.
