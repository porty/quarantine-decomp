# Quarantine (1994) actors: objects, spawning, traffic, enemies, pedestrians, street objects

Implementation spec for the dynamic world of SKIPIT.EXE: the object table, every spawner, the vehicle AI (traffic and enemies run the same code), pedestrians and the hazards placed by map tags. Addresses are absolute linear addresses: code at 0x10000, data object at 0x80000.

Every rule was read from the disassembly (`tools/core_funcs.py dis`), with the Ghidra C used only as a guide. **GUESS** marks anything not verified instruction by instruction. New names are in `tools/names_actors.txt`. Many of these functions were named in parallel in `tools/names_weapons.txt` / `names_fares.txt`; §8.2 maps between the two sets of names. The address is always given, so either set works.

Read this with:
- `engine.md` §3-4 (main loop, object table);
- `driving_spec.md` §2 (timing) and §4.5 (cab vs street objects);
- `renderer_spec.md` §7.3 (`actor_draw`, the billboard drawer);
- `maps.md` (map cells, tags, COLLDAT/TRIGDAT);
- `sprites.md` (sprite files);
- `text_audio.md` (ENEMY.ENC).

## 0. Conventions

- **Arithmetic.** `>>` on signed values is arithmetic. `/` and `%` are C operators (truncate toward 0). `s16(x)` truncates to 16 bits.
- **"16.16" globals.** Many globals are read as `dword[X] >> 16`, which is really the s16 word at X+2. This spec always names the word that is actually used.
- **World units.** 512 per map cell. A position's cell is `(x>>9, y>>9)`; "cell origin" is the position with the low 9 bits cleared. z is **down-positive**: the ground floor is z = 20, and smaller z is higher.
- **Angles.** Two units are used, and the spec always says which:
  - `a16`: 1/16 degree (0x1680 = 360°). Used by the cab, `sincos16` and some objects.
  - `deg`: **whole degrees 0..359**. Used by vehicles, peds and most object headings.

  Both use the compass convention: 0 = +y, 90 = +x, a larger value turns left, forward = (sin h, cos h).
- **`atan2_deg(a, b)`** 0x30980 returns whole degrees 0..359 for the vector whose first component is `a` (0° = +a axis, 90° = +b axis). Called as `atan2_deg(dx, dy)` it gives a math angle; called as `atan2_deg(dy, dx)` it gives a compass bearing. The pseudocode always shows the exact argument order the code uses.
- **Timing tables** (driving_spec §2):
  - `fps` = `fps_measure` (word 0x937d0). The port runs at a fixed 38 Hz with fps = 28.
  - `fps_div[i]` = word table 0x8f9a0 = i·12/fps, at least 1 for i > 0. Speed index → units per frame.
  - `fps_mul[i]` = word table 0x8f790 = i·fps/12, at least 1. Game-time ticks → frames.
  - At fps 28: fps_div[4] = 1, [6] = 2, [8] = 3, [16] = 6, [32] = 13, [128] = 54, [224] = 96; fps_mul[1] = 2, [3] = 7, [8] = 18, [16] = 37, [30] = 70, [80] = 186, [100] = 233, [120] = 280.
  - A "speed index" s moves `fps_div[s]` units per frame, i.e. 12·s units per game-second.
- **`anim_tick`**: true on frames where word 0x93934 == 0. `player_think` reloads that counter from `fps_mul[1]`, so it fires about 12 times per game-second, once every 3 frames at fps 28.
- **`rand8()`** 0x41460: `idx = (idx+1) & 0xff; return rand8_table[idx]`. The index is word 0xa1664 (starts at 0); the table is 0x8aa7e (Appendix A). It always returns 0..255. All actor randomness uses it, not the CLIB `rand`; the only exception is fare text ids.
- **`city`**: word 0x9391a, 0..5 (CITY, KCITY, PCITY, JCITY, WCITY, SCITY). It is the same as the level index.
- **`o.+N`**: field at offset N of an object record. **`cur`**: the slot whose think is running, byte 0x9394e.

---------------------------------------------------------------------------------------------------
## 1. Object system

### 1.1 Table and slot groups

`obj_table` 0x8fc20 holds 50 records of 0x7c bytes. `o = 0x8fc20 + 0x7c*slot`. The dword at +0 is the think function pointer; **0 means the slot is free**. Group ranges (u16 start, end) are at `obj_group_slot_ranges` 0x88c40:

| group | slots | used for |
|---|---|---|
| 0 | 0..9 | 0 player, 1 particles, 2 animated textures, 3 smoke puffs; 4..9: tossed package, screen flashes, random-explosion event (`obj_spawn(…,0)` callers) |
| 1 | 10..29 | the **20-slot street pool** (§1.4); never allocated by `obj_spawn` after level start |
| 2 | 30..49 | 30..47 projectiles, shots, explosions, muzzle flashes; 48 render camera `render_view_cells` 0x40e0c; 49 `cockpit_overlay_think` 0x2d114 |
| −1 | 0..49 | any slot (only `mortar_spawn_fragments` 0x2a009) |

```
obj_spawn(think, group) 0x32acc:            // lowest free slot of the group
    (lo, hi) = group == -1 ? (0, 50) : ranges[group]
    for s = lo .. hi-1: if obj[s].think == 0: obj[s].think = think; obj[s].+0x1c = 0; return s
    return 0                                 // failure returns 0 (callers test "!= 0"; slot 0 is always the player)
obj_spawn_from_top(think, group) 0x32a60:   // highest free slot, searching down from hi-1 to lo+1
    same; failure also returns 0             // (it never tests slot lo)
obj_set_think_self(f) 0x32b38:   obj[cur].think = f
obj_set_think(slot, f) 0x32b5c:  obj[slot].think = f
obj_kill_self() 0x32bc0:         obj[cur].think = 0; obj[cur].+0x1c = 0
obj_clear_all() 0x32a20:         for all 50: think = 0, +0x1c = 0, +0x6c = 0
```

`obj_spawn` does **not** clear any other field. Every spawner sets the fields it needs, and anything else keeps the previous occupant's value. Sections 3-6 list the uninitialised fields that matter. A port should zero the record on spawn and then apply the original initialisation, except where a stale value is documented as visible.

**Level start** (`level_start` 0x2b704): `obj_clear_all`, then `level_spawn_core_objects` 0x2c030. That function runs:
```
obj_spawn(player_spawn_think, 0)      -> slot 0
obj_spawn(particles_init_think, 0)    -> slot 1
obj_spawn(anim_textures_think, 0)     -> slot 2
obj_spawn(smoke_puffs_think, 0)       -> slot 3
for i in 0..19: street_pool_slots[i] (word 0x930f8 + 2i) = obj_spawn(street_slot_idle, 1)   -> slots 10..29
obj_spawn_from_top(cockpit_overlay_think, 2)   -> slot 49
obj_spawn_from_top(render_view_cells, 2)       -> slot 48
```
So street-pool index i is always slot 10+i.

### 1.2 Per-frame order

Main loop (engine.md §3): `spawn_dispatch` (§2.1) runs **before** `obj_run_all` 0x32b78. The latter is:
```
for slot = 0 .. 49: if obj[slot].think: cur = slot; obj[slot].think(slot)     // eax = slot
```
Consequences:
- Slot 0, the player, moves first. Every actor reacts to the cab's new position in the same frame.
- Street objects (slots 10..29) think in slot order, then shots/effects (30..47), then the renderer (48), then the cockpit overlay (49).
- **A think set during this pass on a slot above `cur` runs in the same frame.** A think set on a slot at or below `cur` first runs next frame. The map-tag spawner (§2.3) installs an init think on a street slot before `obj_run_all`, so the init runs in the same frame. The init then replaces itself with the steady-state think, which first runs next frame.
- Objects queue their sprites with `drawlist_add` while they think (§1.5). Slot 48 renders the queue and clears it, so anything slot 49 queues is drawn next frame.

`obj_hitflash_decay` 0x14a30 (main loop, after `obj_run_all`) increments word `0x93494[slot]` for all 50 slots, saturating at 4. Vehicle-vs-vehicle collisions use it as a cooldown (§4.7).

### 1.3 The 0x7c-byte record (common fields)

Each class reuses the free words differently; sections 3-6 give the per-class meaning, and §7 is the consolidated map. The fields every system agrees on:

| off | type | meaning |
|---|---|---|
| +0x00 | u32 | think pointer (0 = free). It is the type and the state at once. Saving translates it to an index into 0x8b2e8 (engine.md §10). |
| +0x04 | s16 | z (down-positive) |
| +0x08, +0x0c | s32 | x, y world units |
| +0x10, +0x12 | s16 | per-frame velocity vx, vy (written by `obj_set_velocity_polar`) |
| +0x16 | s16 | draw size for `actor_draw`. Screen scale = size·128/z, so one texel is size/512 world units. |
| +0x1c | u32 | cleared by `obj_spawn` and `obj_kill_self`. Only the missile code uses it (weapons). |
| +0x20 | u8 | animation or explosion frame |
| +0x24 | s16 | **class**. It drives `player_collide_objects` (driving_spec §4.5): 0 pushable, 3 vehicle, 4 pedestrian, 5/6/7/8/10 street objects; 1, 2, 9, 99 and −1 never react to the cab. |
| +0x28 | s16 | vehicle type 0..20 (class 3) or ped type 1..15 (class 4). engine.md calls this "behaviour". |
| +0x34 | s16 | tag variant (written by `map_tag_spawn_actor`), then reused per class |
| +0x3e | s16 | collision half-size in x and y; **0 = not collidable and not shootable** |
| +0x42 | s16 | collision half-height in z |
| +0x44 | u8 | last damage cause (weapon category from `enemy_take_weapon_damage` 0x2e1f8, etc.) |
| +0x46 | s16 | hp |
| +0x48 | s16 | state. **For street slots, 0 means "free" (§1.4).** |
| +0x6c | u32 | pointer to the map cell that spawned the object (its tag cell), or 0 |
| +0x70 | s16 | mission flag: counted in word 0x9390c and never despawned by distance. `street_pool_alloc` clears it. |

Engine.md's "+0x3e collidable / +0x42 max hp" is corrected here: +0x3e is the xy half-size and +0x42 the z half-height. The cab test is `obj_overlaps_player` 0x43e58. Object-vs-object tests use 0x43d70 with closed-interval boxes `[c−r, c+r]` per axis.

### 1.4 The street pool (20 slots)

All map actors live in the 20 slots listed at `street_pool_slots` (word 0x930f8[20] = slots 10..29). This covers vehicles, pedestrians, tag hazards, turrets and generators. The radar, `player_collide_objects`, `obj_find_colliding` (weapon hits) and the vehicle/ped avoidance code only ever look at these 20 slots.

**Free test.** A street slot is free when `+0x48 == 0`, not when think == 0. The idle think is:
```
street_slot_idle(slot) 0x4c640:  obj[slot].+0x48 = 0            // runs every frame while the slot is idle
```

**Entering the pool.** There are three ways in:
1. **`map_tag_spawn_actor`** (§2.3). It writes the init think, x/y, +0x24 = −1, +0x34, **+0x48 = 1** and +0x6c.
2. **`street_pool_alloc(first, last)`** 0x254e0 returns the first pool index i in [first, last) whose slot has `+0x48 == 0`, or −1:
   ```
   for i = first .. last-1:
       s = street_pool_slots[i]
       if obj[s].+0x48 == 0: obj[s].+0x70 = 0; obj[s].+0x24 = 99; return s    // returns the SLOT number
   return -1
   ```
   The caller then sets the think, and must set +0x48 ≠ 0 in the same frame, before the idle think could run again.
3. **Direct scans** by the ambient spawners. Vehicles take pool indices 0..9 (§3.2). Peds take 10..19 (§5.8). Both pick the first slot with +0x48 == 0.

Allocation ranges in use:

| caller | pool indices |
|---|---|
| ambient vehicles | 0..9 |
| ambient peds | 10..19 |
| map tags, trigger zones, generators, mission/periodic spawns | 0..19 (`street_pool_alloc(0,20)`) |
| mission vehicles | `street_pool_alloc(0,10)` |
| tag "extras" | `street_pool_alloc(5,20)` (§6.2) |
| walking enemy mines | `street_pool_alloc(0,18)` |

**Leaving the pool.**
```
obj_despawn_release_cell() 0x19e58:          // always on cur
    if obj[cur].+0x6c: map_cell_clear_flag80(+0x6c); obj[cur].+0x6c = 0     // the tag may fire again
    obj[cur].think = street_slot_idle                                         // +0x48 is cleared when it runs (next frame)
```
Every street object leaves this way. That covers going out of range, finishing an explosion (`explosion_think_release` 0x3db4c) and sinking. The slot is reusable from the frame after the idle think first runs. **A map-tag object that is destroyed therefore respawns** the next time the probe hits its cell (§2.3). Nothing remembers that a tag's object was destroyed.

**Distance despawn.** Each think tests its own range, in Chebyshev cell distance from the cab:

| object | test | removed when |
|---|---|---|
| peds (`ped_should_despawn` 0x1c9dc), street objects (`obj_far_from_player` 0x2569c) | `|cab.x>>9 − o.x>>9| > 5 or |cab.y>>9 − o.y>>9| > 5` | 6+ cells away |
| vehicles (`vehicle_despawn_check` 0x197a4) | same with limit 5, **3 for wrecks** (state 3) | 6+ cells away (4+ for wrecks) |
| mission objects (+0x70 ≠ 0), the hover boss | never (until the mission clears +0x70) | |

Map-tag spawning happens on a row 5 cells ahead (§2.2), just inside the despawn range.

### 1.5 Draw-list hookup (`render_obj_table` 0x8f160)

Objects never draw directly. Each frame a think calls one of these:
```
drawlist_add(flags_or_frame /*al*/, sprite /*edx*/, x /*ebx*/, y /*ecx*/, z, size)         0x412e0
drawlist_add_ex(flags_or_frame, sprite, x, y, z, size, tint)                               0x4138c
    if count (word 0xa166a) >= 40: return                  // silently dropped
    e = 0x8f160 + 24*count++
    e.+0x00 = &map[(x>>9) + W*(y>>9)]                      // u16 cell pointer; W = map width (word 0x937bc)
    e.+0x04 = x; e.+0x08 = y; e.+0x0c (s16) = z; e.+0x0e (s16) = size
    e.+0x10 = sprite; e.+0x14 (u8) = flags_or_frame; e.+0x15 (s8) = tint     // tint only by _ex; drawlist_add leaves +0x15 stale
```
`render_view_cells` (slot 48) attaches each entry to the BSP leaf of its cell (renderer_spec §3.3), draws it with `actor_draw` 0x2da48, and resets the count after `render_draw_list`. **At most 40 billboards per frame, in slot order.** A vehicle uses 2-4 entries (shadow, body, flames, turret), so on a crowded screen the highest slots (shots and effects) are dropped first.

`actor_draw` (renderer_spec §7.3) interprets byte +0x14 in two ways:
- **Bit 0x80 clear:** single sprite. `e.+0x10` is the sprite-set buffer itself, and **byte +0x14 is the frame number**. Bit 0x40 still selects the mirrored blitter, so single sprites are only drawn with frames < 0x40, unmirrored in practice.
- **Bit 0x80 set:** composite. `e.+0x10` points to `n = flags & 0x1f` part records of 8 bytes `{u32 *setvar (address of the set pointer), u8 frame, s8 dx, s8 dy, u8 0}`. Bit 0x40 = mirrored. Each part is centred at `(sx ± dx·s>>8, sy + dy·s>>8)`, with `s = size·128/z` and `−` when mirrored.

The projected point is the sprite **centre** (x, y, z), not its foot. Shade is `min(z_view>>7, 15)`. Tint −1 means the plain colormap; otherwise `tint_tables[tint]` 0x929a0 (8 tables). For entries made with plain `drawlist_add` (shadows, flames, explosions, most street objects) the tint byte is whatever the previous user of that table entry left. **GUESS: draw them untinted.**

---------------------------------------------------------------------------------------------------
## 2. Spawning

### 2.1 `spawn_dispatch` 0x25240 (once per frame, before `obj_run_all`)

```
spawn_dispatch():
    if player_state (word 0x9393a) != 2 || city == 5 /*SCITY*/: return
    phase (word 0x860e6) = phase + 1; if phase > 4: phase = 0          // first frame of a level -> phase 1
    nullsub_52fdc()
    if city == 2 && mission_state (word 0x9390a) in {1,5,6,8,9,10,11}: return     // PCITY scripted missions: no spawning
    if (city == 3 || city == 4) && mission_state == 5: return
    if (city == 2 || city == 3) && anim_counter (word 0x93934) == 0:
        if --periodic_timer (word 0x85d60, starts 0) <= 0: periodic_timer = 40; enemy_spawn_periodic()  // §3.4
    switch phase:
        0: spawn_pick_probe_cell(); spawn_trigger_zones()     // §6 turrets / guns (block-id triggers)
        1: spawn_pick_probe_cell(); map_tag_spawn_actor()     // §2.3
        2: spawn_ambient_enemy()                              // §3.2 traffic
        3: spawn_ambient_peds()                               // §5.8
        4: spawn_pick_probe_cell(); map_tag_spawn_actor()
```

At 38 Hz each of the five phases runs 7.6 times per second, so map tags are probed 15.2 times per second. There is no global actor cap other than the 20 pool slots and the index ranges in §1.4. The periodic flyer runs about once every 120 frames (40 anim ticks) in PCITY/JCITY.

### 2.2 The probe cell (`spawn_pick_probe_cell` 0x25590)

```
q = heading_quantize4(view_heading (word 0x9387c, a16)) / 16    // 0, 90, 180, 270 deg
view_q (word 0x93846) = q                                        // also used by the ambient spawners
c = probe_seq[probe_idx]          // u16 table 0x860b4; probe_idx = word 0x860e0, starts 0
probe_idx++; if c == 99: probe_idx = 0
(dx, dy) = probe_off[q/90][c]     // u16 pairs at 0x86064 + 20*(q/90) + 4*c
probe_x (0x9330c) = cam.x + dx*512;  probe_y (0x93308) = cam.y + dy*512
map_lookup_cell(probe_x, probe_y)            // cur_block_id 0x937b0, cur_road_type 0x937be
probe_x &= ~0x1ff; probe_y &= ~0x1ff           // the low 16 bits are masked; same as the cell origin for x,y >= 0
```

`heading_quantize4` 0x25cd0 works in a16:
- 0x870..0xd70 → 0xb40;
- 0x2d0..0x870 → 0x5a0;
- 0xd70..0x13b0 → 0x10e0;
- everything else → 0.

The tests run in that order, with inclusive bounds.

`probe_off` is a row of 5 cells, 5 cells ahead in the quantised view direction, perpendicular to it:

| q | cells c = 0..4 (dx, dy) |
|---|---|
| 0 (+y) | (−2,5) (−1,5) (0,5) (1,5) (2,5) |
| 90 (+x) | (5,−2) (5,−1) (5,0) (5,1) (5,2) |
| 180 (−y) | (−2,−5) (−1,−5) (0,−5) (1,−5) (2,−5) |
| 270 (−x) | (−5,−2) (−5,−1) (−5,0) (−5,1) (−5,2) |

`probe_seq` (21 entries) = `2 2 1 2 3 2 2 1 2 3 1 2 2 2 1 0 3 2 3 1 99`. The centre column is probed most often.

**Quirk (reproduce or ignore):** the 21st probe uses c = 99 and reads past the table, at 0x861f0 + 20·(q/90). That gives (dx, dy) = (3, 10) for q 0, (0, 1) for q 90, (3, 2) for q 180 and (1, 2) for q 270. These values are constant data, so the stray probe is deterministic.

The probe has no map-bounds check. Off-map cells index neighbouring rows or memory outside the map. **Port: treat any cell outside the map as 0** (no tag, block 0, road type 0).

### 2.3 Map-tag spawner (`map_tag_spawn_actor` 0x253e8)

```
cell = map_cell_ptr(probe_x, probe_y)               // u16*; no bounds check
tag = *cell >> 10
if tag == 0 || (*cell & 0x80): return               // bit 7 = "this cell's actor exists"
for i = 0..19:
    s = street_pool_slots[i]
    if obj[s].+0x48 != 0: continue
    f = spawn_table[tag].fn                          // 12-byte records at 0x85d64 + 12*tag
    if f == 0: continue                              // (same for every i, so nothing happens)
    obj_set_think(s, f)
    o.+0x6c = cell; o.+0x24 = -1; o.x = probe_x; o.y = probe_y   // cell origin
    o.+0x34 = spawn_table[tag].variant               // s16 at +4 of the record
    o.+0x48 = 1
    *cell |= 0x80                                    // map_cell_set_flag80 0x44b4c
    return
```

Record layout: `{u32 fn, s16 variant, s16 w6, s16 w8, s16 0}`. Words +6 and +8 are never read: (8, 12) for objects and (5|10|0, 15|10|2) for peds/vehicles. They are probably editor data.

The init `fn` runs in the same frame (§1.2). It positions the object inside the cell, fills the record and installs the steady-state think. It may also free the slot at once through `obj_despawn_release_cell`: for example the toilet outside PCITY, or the molotov thrower on the wrong road type. That clears bit 7 again, so the cell is re-tried (and re-freed) every time the probe passes it.

Fare tags 60..63 hold their slot (and the cell bit) while fares are switched off (§5.8).

**Complete tag table.** The counts are the number of map cells in CITY/KCITY/PCITY/JCITY/WCITY; SCITY has no tags.

| tag | init fn (variant) | spawns | class | section | counts C/K/P/J/W |
|---|---|---|---|---|---|
| 1, 2, 3 | 0x4c758 `cityobj_spawn_a` (0,1,2) | spiked disc, centre / lane 1 / lane 2 | 5 | 6.3 | 21/211/285/25/1, 13/65/6/1/0, 12/42/4/0/0 |
| 4, 5, 6 | 0x4ceec (0,1,2) | burning drum (pushable) | 0 | 6.3 | 24/40/0/43/15, 20/9/0/9/1, 18/5/0/8/1 |
| 7, 8, 9 | 0x4c9f4 (0,1,2) | hanging chain bomb (always centre) | 6 | 6.3 | 0/10/0/1/1, 4/0/0/0/0, 3/0/0/0/2 |
| 10, 11, 12 | 0x4cb54 (0,1,2) | balloon bomb | 10 | 6.3 | 32/34/130/15/16, 14/10/5/10/31, 15/7/4/10/31 |
| 13, 14, 15 | 0x4e780 (0,1,2) | spike strip, phase A | 8 | 6.3 | 22/9/58/5/37, 13/6/4/2/4, 7/4/2/1/4 |
| 16, 17, 18 | 0x4e780 (−1,−2,−3) | spike strip, phase B | 8 | 6.3 | 25/3/3/41/63, 0/4/0/1/6, 0/6/0/2/4 |
| 19 | 0x4e944 | 2 spiked discs | 5 | 6.2 | 2/107/182/3/7 |
| 20 | 0x4e918 | 2 drums | 0 | 6.2 | 32/26/0/42/0 |
| 21, 22 | 0x4e870 (0,1) | 2 spike strips A / B | 8 | 6.2 | 6/8/4/3/8, 16/3/1/6/78 |
| 23 | 0x4e970 | 2 balloon bombs | 10 | 6.2 | 14/11/79/1/72 |
| 24 | 0x4e99c | 2 hanging bombs | 6 | 6.2 | 4/2/0/0/0 |
| 25, 26 | 0x4ea2c (0,1) | disc + spikes + disc | 5/8 | 6.2 | 2/2/0/10/3, 3/0/0/5/6 |
| 27, 28 | 0x4e8bc (0,1) | full-width spike strip A / B | 8 | 6.2 | 3/0/0/29/21, 3/0/0/16/16 |
| 29, 30 | 0x4e9c8 (0,1) | spikes, disc, spikes | 8/5 | 6.2 | 3/13/10/41/26, 1/9/0/29/16 |
| 31, 32 | 0x1df04 (0,1) | corpse, twitching / still | 4 | 5.8 | 1/0/0/9/0, 10/0/0/23/0 |
| 33 | 0x1788c | burnt-out wreck (vehicle state 3) | 3 | 3.4 | 43/9/0/79/0 |
| 34 | 0x177ac | parked armed vehicle across the road (state 14) | 3 | 3.4 | 18/41/0/46/0 |
| 35 | 0x17920 | parked vehicle, random heading (state 11) | 3 | 3.4 | 20/109/0/100/0 |
| 36 | 0x1e4c0 | ped gunman (type 5) | 4 | 5.8 | 1/42/0/10/0 |
| 37 | 0x1d474 | jumper generator (spawns type-6 peds) | – | 5.8 | 0/35/0/0/0 |
| 38 | 0x49894 | blimp/flyer, z −220 (state 22) | 3 | 3.4 | 29/40/44/0/41 |
| 39 | 0x4d0e8 | invisible molotov thrower | 2 | 6.3 | 7/5/0/3/3 |
| 40 | 0x1d2b0 | dropper generator (spawns type-6 peds) | – | 5.8 | 13/3/0/11/0 |
| 41 | 0x1df98 | manhole thrower ped (type 3) | 4 | 5.8 | 31/91/16/32/118 |
| 42, 45 | 0x1e020 (0,1) | street walker (type 8) | 4 | 5.8 | 80/28/0/149/347, 7/57/0/101/220 |
| 43 | 0x1e430 | standing bystander (type 4) | 4 | 5.8 | 40/24/0/61/9 |
| 44 | 0x1e6a4 | lurking thrower (type 9) | 4 | 5.8 | 97/79/0/92/134 |
| 46, 47, 49, 52, 56..59 | 0 | nothing (46 has variant 0x5a; 56..59 are gate keys, maps.md) | | | |
| 48 | 0x48cd4 | hovering flyer, group 5 (state 22) | 3 | 3.4 | 0/4/58/59/0 |
| 50 | 0x4edf0 (0) | flying drone dropping walking mines | – | 6.3 | 15/65/0/63/20 |
| 51, 55 | 0x4df6c | invisible missile launcher | – | 6.3 | 0/2/0/0/0, 3/4/0/0/0 |
| 53 | 0x4edf0 (1) | flying drone dropping bombs (unused in maps) | – | 6.3 | 0 |
| 54 | 0x4e574 | portable toilet (PCITY only; frees itself elsewhere) | 7 | 6.3 | 0/8/0/1/0 |
| 60..63 | 0x1e62c | fare waiting at the kerb (ped type 10) | 4 | 5.8 | 167/250/162/127/244 (tag 60), K: 13 (tag 63) |

### 2.4 Ambient spawning summary

| spawner | phase | where | gate | cap | details |
|---|---|---|---|---|---|
| traffic `spawn_ambient_enemy` 0x259ac → `enemy_spawn_ambient` 0x16f20 | 2 | the cell reached by walking 5 cells along COLLDAT roads from the cab (`road_walk_cells` 0x25a3c) | TRIGDAT value 1 or 3 (bit 0); no other vehicle within ±384; the walk must not hit void (after 4 cells) or road type 16 | pool indices 0..9 → at most 10 ambient vehicles | §3.2 |
| peds `spawn_ambient_peds` 0x25828 | 3 | 4 or 5 road cells from the cab in the quantised view direction | TRIGDAT ≥ 2 (bit 1) | pool indices 10..19 → at most 10 ambient peds | §5.8 |
| periodic flyer `enemy_spawn_periodic` 0x48a40 | every 40 anim ticks (PCITY, JCITY) | 2048 units from the cab, at a random angle | a free pool slot | any of the 20 | §3.4 |
| map tags | 1, 4 | probe row 5 cells ahead (§2.2) | tag ≠ 0, cell bit 7 clear | any of the 20 | §2.3 |
| trigger zones `spawn_trigger_zones` 0x25350 | 0 | probe cell whose **block id** is in the per-city table 0x860e8 | **no** bit-7 check (duplicates possible) | any of the 20 | §6.3 (turrets, guns) |

**TRIGDAT** (word table 0x8e8b0[block id], maps.md) is the ambient spawn mask:
- **bit 0 (values 1, 3) allows vehicles**;
- **bit 1 (values 2, 3) allows pedestrians**.

maps.md has the two bits swapped (§8.1).

Each attempt is a single try. It fails silently and the phase is spent.

---------------------------------------------------------------------------------------------------
## 3. Vehicles: spawning, ENEMY.ENC data, sprites and drawing

All vehicles (ordinary "traffic", gangs, flyers, bosses) are the same kind of object: think
`enemy_vehicle_think` 0x17aa0, class `+0x24 = 3`, living in the 20-slot street pool. "Traffic" is just
an enemy group whose group record has no weapon (f4 = f5 = 0). Behaviour and AI states are in §4;
this section covers how they are created, which data they get, and how they are drawn.

Conventions: `rand8()` 0x41460 = `rand8_table[idx = (idx+1) & 0xff]` (table 0x8aa7e, index word 0xa1664,
Appendix A), always 0..255. `city` = word 0x9391a (0..4; SCITY = 5 never spawns, see spawn_dispatch).
Headings of vehicles (+0x4a, +0x52, +0x54) are **whole degrees** in the compass convention (0 = +y,
90 = +x). "cell origin" = position with the low 9 bits cleared. Several "16.16" globals here are only
used as words: the round-robin counter below is the **low** word of the map-width dword 0x937ba
(the width itself is the high word 0x937bc).

### 3.1 Spawn paths (who calls `enemy_spawn_init` 0x1759c)

| path | caller / trigger | street slots searched | group | variant | state (+0x48) | notes |
|---|---|---|---|---|---|---|
| ambient road traffic | `spawn_ambient_enemy` 0x259ac (spawn_dispatch phase 2, i.e. every 5th frame) -> `enemy_spawn_ambient` 0x16f20 | pool indices 0..9 only, first with +0x48 == 0 | `enemy_pick_group` | rand%4 | 2 | placed 5 road cells away, §3.2 |
| tag 33 | map tag spawner 0x1788c | (map_tag_spawn_actor, all 20) | 0 | 0 | 3 + byte +0x20 = 0xc | burning wreck, never moves |
| tag 34 | map tag spawner 0x177ac | all 20 | word 0x842c6[city] = 1,1,0,3,1 | 3 | 14 | centred, heading from road type |
| tag 35 | map tag spawner 0x17920 | all 20 | word 0x842d0[city*2 + (rand8&1)] = (4,5),(1,3),(0,3),(1,2),(4,5) | rand%4 | 11 | centred, random heading 0..255 deg |
| tag 38 | 0x49894 | all 20 | word 0x8b4ec[city] = 6,6,5,4,0 | 0 | 22 | blimp/flyer, z = -220, size 0x400 |
| tag 48 | 0x48cd4 | all 20 | 5 | 0 | 22 | hovering flyer, z = -120, parked |
| periodic flyer | `enemy_spawn_periodic` 0x48a40 (spawn_dispatch, cities 2 and 3 only) | `street_pool_alloc(0,20)` | word 0x8b4ec[city] | 0 | 22 | 2048 units from the cab, §3.4 |
| mission vehicles | `mission_setup_dispatch` 0x45bc6 / 0x45e3e | `street_pool_alloc(0,10)` | word 0x93150 (mission record) | 0 | 2 | position/heading/fields from the mission record 0x9314a.. (mission spec) |

The map-tag rows run as the *think* of the street slot: `map_tag_spawn_actor` 0x253e8 stores the
spawner as the think pointer (with +8/+0xc = cell origin, +0x34 = table variant, +0x48 = 1,
+0x6c = cell pointer, cell flag 0x80 set); on the next `obj_run_all` the spawner runs with
`eax = slot`, fills the record and `enemy_spawn_init` replaces the think with `enemy_vehicle_think`.

Resulting group -> vehicle type for the tag spawners (via the ENEMY.ENC type table, §3.6):

| city | tag 34 (group: type) | tag 35 (groups: types) | tag 38 / periodic (group: type) | tag 48 (group 5: type) | tag 33 (group 0: type) |
|---|---|---|---|---|---|
| 0 CITY | 1: 6 BTANKER | 4,5: 5 MAKOCAM, 18 YZBK | 6: 12 BLIMP | 18 YZBK | 8 CAB |
| 1 KCITY | 1: 0 PUMTFR | 1,3: 0 PUMTFR, 4 CYCTWIN | 6: 12 BLIMP | 13 FALC | 8 CAB |
| 2 PCITY | 0: 19 MONST | 0,3: 19 MONST, 3 4X4 | 5: 11 SPIN | 11 SPIN | 19 MONST |
| 3 JCITY | 3: 1 BOSSGUY | 1,2: 16 NOMT, 14 CHOP | 4: 11 SPIN | 5 MAKOCAM | 8 CAB |
| 4 WCITY | 1: 17 TARG | 4,5: 15 RMBK, 14 CHOP | 0: 12 BLIMP | 14 CHOP | 12 BLIMP (sic) |

(Tag counts per map, from `out/maps/*.json`: tag 33 CITY 43 / K 9 / J 79; tag 34 CITY 18 / K 41 / J 46;
tag 35 CITY 20 / K 109 / J 100; tag 38 CITY 29 / K 40 / P 44 / W 41; tag 48 K 4 / P 58 / J 59.)
Only the vehicle types of the current level's 7 groups are loaded (§3.7); every type above is in the
corresponding level's group list, so all sprites exist.

### 3.2 Ambient road traffic: `enemy_spawn_ambient(slot)` 0x16f20

```
enemy_spawn_ambient(slot):
    spawn_slot (word 0x9382a) = slot
    dir = enemy_spawn_pick_dir()            // 0x16f38
    enemy_spawn_on_road(dir)                // 0x170d8
```

`view_q` = word 0x93846 = `heading_quantize4(view_heading) / 16` in degrees (0/90/180/270); it is written
by `spawn_pick_probe_cell` (§2.2) and is therefore up to 5 frames old.

**One-way streets** (`oneway_flags_update` 0x1a374, evaluated for the block the *cab* is on):
- KCITY (city 1): map block id in 0x39..0x41, 0x55, 0x56, 0x57, 0x72, 0x73 -> `oneway_k` (word 0x93842) = 1.
  `oneway_dir_kcity` 0x1a3f8(block) = 90 for blocks 0x39,0x3b,0x3d,0x3f,0x41,0x55,0x57,0x73, else 270.
- CITY (city 0): block id 0x27..0x2c -> `oneway_c` (word 0x8e798) = 1.
  `oneway_dir_city` 0x1a44c(block) = 270 for blocks 0x27,0x29,0x2b,0x32, else 90.
- Other cities: both flags 0.
These are E-W carriageways (headings 90/270 only).

```
enemy_spawn_pick_dir():                                  // 0x16f38
    map_lookup_cell(cam.x, cam.y); oneway_flags_update()
    c = rr (low word 0x937ba)
    if (oneway_k || oneway_c):
        c = (c+1) & 3
        a   = oneway_k ? oneway_dir_kcity(cur_block) : oneway_dir_city(cur_block)
        opp = (a == 90) ? 270 : 90
        if a == view_q:   c==0||c==2: H=a,   ret=a ;  c==1: H=a,   ret=opp ;  c==3: H=opp, ret=a
        else:             c==0||c==2: H=a,   ret=opp; c==1: H=opp, ret=a   ;  c==3: H=opp, ret=opp
        want_heading (word 0x93822) = H
    else if alt (low word 0x93844) == 0:
        alt = 1; ret = view_q                              // every 2nd attempt: straight ahead
    else:
        ret = c*90; c = (c+1) & 3; alt = 0                 // otherwise cycle N,E,S,W
    rr = c
    return ret
```

**Road walk** `road_walk_cells(dir, steps)` 0x25a3c (also used by the ambient ped spawner with 4..5
steps). It starts at the cab position (not snapped) and follows COLLDAT road types; the junction table
0x88cd6 is `jt[type-3][dir/90] = {s16 a, s16 b}` (-1 = none):

| type | dir 0 | dir 90 | dir 180 | dir 270 |
|---|---|---|---|---|
| 3 | 90, 270 | 0, 180 | 270, 90 | 180, 0 |
| 4 | -1,-1 | -1,-1 | 90,-1 | 0,-1 |
| 5 | -1,-1 | 0,-1 | 270,-1 | -1,-1 |
| 6 | 90,-1 | -1,-1 | -1,-1 | 180,-1 |
| 7 | 270,-1 | 180,-1 | -1,-1 | -1,-1 |
| 8 | 270,-1 | 180,0 | 270,-1 | -1,-1 |
| 9 | 270,90 | 180,-1 | -1,-1 | 180,-1 |
| 10 | 90,-1 | -1,-1 | 90,-1 | 180,0 |
| 11 | -1,-1 | 0,-1 | 270,90 | 0,-1 |

```
road_walk_cells(dir, steps):            // dir in degrees
    x = cam.x; y = cam.y
    for i = 0 .. steps-1:
        t = COLLDAT road type of the cell under (x,y)        // map_lookup_cell -> cur_road_type
        k = dir / 90                                          // C division; dir = -1 gives k = 0
        switch t:
          0:            if i > 3: return -1                   // void tolerated for the first 4 cells
          1 (N-S):      if dir==90 || dir==270: dir = (rand8()%2) ? 180 : 0
          2 (E-W):      if dir==0  || dir==180: dir = (rand8()&1) ? 270 : 90
          3:            r = rand8()%3; if r < 2: dir = jt[0][k][r]
          4..7:         dir = jt[t-3][k].a                    // may become -1 (treated as k=0 later)
          8..11:        r = rand8()%2; (a,b) = jt[t-3][k]
                        if a != -1 && b != -1: dir = (r ? b : a)
                        else if r == 0: dir = a               // a may be -1
          12..15, 17:   if i >= 3: (as type 3: r = rand8()%3; if r < 2: dir = jt[0][k][r])
          16, >17:      return -1
        k = dir / 90
        x += step[k].dx; y += step[k].dy     // 0x86164: k0 (0,+512) k1 (+512,0) k2 (0,-512) k3 (-512,0)
    spawn_x (0x9330c) = x; spawn_y (0x93308) = y; return 0
```

Note: types 13/14/15 (buildings / other) are *not* rejected here; only the TRIGDAT test below filters them.

```
enemy_spawn_on_road(dir):                                // 0x170d8
    if road_walk_cells(dir, 5) == -1: return
    map_lookup_cell(spawn_x, spawn_y)
    t = TRIGDAT[cur_block_id]                            // word table 0x8e8b0
    if t == 0 || t == 2: return                          // vehicles need TRIGDAT value 1 or 3 (bit 0)
    o = &obj[spawn_slot]
    o.x = spawn_x & ~0x1ff; o.y = spawn_y & ~0x1ff       // cell origin
    enemy_spawn_place_lane(dir)                          // 0x171f8
    if vehicle_box_overlap_any(spawn_slot, o.x, o.y, 0x180, 0x180) != -1: return   // slot stays free
    enemy_pick_group()                                   // -> group 0x9382c
    state (0x9383a) = 2
    variant (0x93838) = rand8() % 4
    enemy_clear_motion_fields()                          // 0x174ec
    enemy_spawn_init()
```

(The ped spawner `spawn_ambient_peds` uses the opposite test, `TRIGDAT > 1`, so TRIGDAT bit 0 = vehicle
spawn allowed, bit 1 = pedestrian spawn allowed. This corrects the bit naming in maps.md.)

`vehicle_box_overlap_any(self, x, y, w, h)` 0x26b58: for the 20 street slots s != self with
`+0x48 != 0`, `+0x24 == 3` and `r = +0x3e != 0`: `rect_overlap` 0x43d0c of `[x-w, x+w] x [y-h, y+h]`
against `[s.x-r, s.x+r] x [s.y-r, s.y+r]` (closed intervals). Returns the first hit slot or -1.

```
enemy_spawn_place_lane(dir):                             // 0x171f8 ; o = &obj[spawn_slot]
    if oneway_k || oneway_c:                             // flags of the CAB's block
        a = oneway dir of the SPAWN cell's block (cur_block_id now = spawn cell)
        if a != want_heading: o.y += (a == 270) ? +512 : -512     // switch to the parallel carriageway
        o.x += 0x100
        lane = oneway_c ? (rand8() & 1) + 1 : rand8() % 3
        o.y += lane_tab[lane]; o.lane(+0x14) = lane_tab[lane]     // lane_tab 0x88c50 = {0x100, 0x170, 0x90}
        o.lane_dir(+0x4a) = o.heading(+0x52) = o.target_heading(+0x54) = want_heading
        return
    // two-way roads: drive towards the cab, or randomly when the spawn was straight ahead
    toward_y = (spawn_y < cam.y) ? 0 : 180 ;  away_y = 180 - toward_y   (as 0/180 pair)
    toward_x = (spawn_x < cam.x) ? 90 : 270;  away_x = opposite
    if cur_road_type == 2 (E-W): toward = toward_x, away = away_x
    else:                        toward = toward_y, away = away_y
    if dir != view_q: h = toward
    else:             r = rand8() % 2 (stored 0x93840); h = r ? toward : away
    switch h:   0:   o.x += 0xb0;  o.y += 0x100
                180: o.x += 0x150; o.y += 0x100
                270: o.y += 0xb0;  o.x += 0x100
                else (90): o.y += 0x150; o.x += 0x100
    o.+0x4a lane_dir = o.+0x52 heading = o.+0x54 target heading = h;  o.+0x14 = 0
```

So two-way traffic runs 80 units (0x50) off the cell centre line: heading 0 (+y) at x = +0xb0,
heading 180 at x = +0x150, heading 90 at y = +0x150, heading 270 at y = +0xb0. With the game's
"larger heading = left" convention this is driving on the right.

**Rate and cap.** One attempt every 5 frames (phase 2 of the 5-phase dispatcher), only while
`player_state == 2`; at most 10 ambient vehicles (pool indices 0..9). Each attempt fails silently
(walk ran into type 16 / void, TRIGDAT 0/2, or another vehicle within 384 units).

### 3.3 `enemy_pick_group` 0x17a18 and `enemy_spawn_init` 0x1759c

```
enemy_pick_group():
    g = group_rr (word 0x842ac)            // persists across calls and levels
    loop:
        g = g + 1; if g == 7: g = 0
        if type_tab[city][g] == 99: continue                 // 0x93660 + city*14 + g*2
        c = cond_tab[city][g]                                // 0xa9188 + city*14 + g*2
        if c == 3: break
        if 1 <= cur_road_type <= 11: ok = (c == 1) else ok = (c == 2)
        if ok: break
    group (0x9382c) = g; group_rr = g
```
`cur_road_type` is the road type of the spawn cell (last `map_lookup_cell`). Condition 0 is never
accepted (those groups only come from tag/periodic spawners). There is no exit if nothing qualifies
(cannot happen with the shipped data: every level has a cond-3 group).

```
enemy_spawn_init():                       // uses spawn_slot 0x9382a, group 0x9382c, variant 0x93838, state 0x9383a
    o = &obj[spawn_slot]
    o.think = enemy_vehicle_think
    o.+0x24 class = 3;  o.+0x70 persist = 0;  o.+0x48 state = state
    o.+0x66 tint (s8) = (variant == 3) ? 0 : rand8() % 7 + 1
    t = type_tab[city][group];  o.+0x28 = t                  // also copied to word 0x8e780
    vr = &vehicle_rec[t]                                     // 0x936a6 + t*10, 5 words
    o.+0x3e radius = vr.f0
    o.+0x04 z = get_ground_height(o.x, o.y, 20) + vr.hover - 25     // get_ground_height 0x41594
    o.+0x68 mass = vr.f2;  o.+0x16 size = vr.f3;  o.+0x42 half-height = vr.f4
    gi = group*4 + variant;  o.+0x26 = gi
    gr = &group_rec[gi]                                      // 0x8ee40 + gi*16 (current level only)
    o.+0x46 hp = gr.hp
    o.+0x4e cruise speed = gr.speed + rand8() % 8
    o.+0x5c = gr.f4;  o.+0x5e = gr.f5
```
`gr.accel` / `gr.decel` are read later through +0x26 by the speed controller 0x19010 (§4).
`enemy_clear_motion_fields` 0x174ec zeroes words +0x10 +0x12 +0x2c +0x2e +0x30 +0x36 +0x38 +0x3a
+0x3c +0x4c +0x50 +0x56 +0x58 +0x60 +0x62 +0x64 and bytes +0x22 +0x44. It does not touch the fields set
by `enemy_spawn_init`, so the call order (before or after init) does not matter.

### 3.4 The other spawners in detail

```
tag33 wreck 0x1788c(slot):      o.x += rand8() + 0x80; o.y += rand8() + 0x80     // 128..383 inside the cell
                                state = 3; group = 0; variant = 0; o.+0x04 = 0 (overwritten by init)
                                o.byte+0x20 = 0x0c                                // explosion frame 12 = finished
                                enemy_spawn_init(); enemy_clear_motion_fields()
    -> drawn by the state-3 handler as EXPLO.SPR frame 12 at floor-10 plus FIRE flames (§3.8).
tag34 0x177ac(slot):            group = 0x842c6[city]; variant = 3 (tint 0); state = 14
                                enemy_spawn_init(); clear; map_lookup_cell(o.x, o.y)
                                o.x += 0x100; o.y += 0x100
                                h = word[0x842b2 + 12*(cur_road_type-1)]  // rt 1 -> 270, rt 2 -> 0
                                o.+0x52 = o.+0x54 = o.+0x4a = h; clear again
    The table at 0x842ae looks like 6-word records per road type {x, y, heading, x, y, heading}:
    rt1 = (0xc0,0x100,270, 0x140,0x100,90), rt2 = (0x100,0xc0,0, 0x100,0x140,180); the code only reads
    the first heading (rt1 -> 270, rt2 -> 0, rt3 -> 0, rt4 -> 3 = garbage) and ignores the x/y.
    The heading is perpendicular to the road direction (rt1 traffic runs along y), i.e. a vehicle
    parked across the road / road block (GUESS; state 14 behaviour is in §4).
tag35 0x17920(slot):            map_lookup_cell(o); group = 0x842d0[city*2 + (rand8()&1)]
                                variant = rand8() % 4; state = 11; o.x += 0x100; o.y += 0x100
                                o.+0x52 = o.+0x54 = rand8()          // 0..255 degrees (never 256..359)
                                enemy_spawn_init(); clear
tag38 0x49894(slot):            group = 0x8b4ec[city]; variant 0; state 22; o.x += 0x100; o.y += 0x100
                                enemy_spawn_init(); clear
                                o.+0x04 z = -220; o.+0x4e = 0; o.+0x4c = 0; o.+0x66 tint = 5
                                o.+0x34 = 0 (fly_bob's phase); o.+0x16 size = 0x400   // (§8.1: not +0x54)
tag48 0x48cd4(slot):            group = 5; variant 0; state 22; enemy_spawn_init(); clear
                                o.+0x52 = o.+0x54 = o.+0x4a = 0; o.+0x4e = 0; o.+0x66 = 2; o.+0x64 = 0
                                o.x += 0x100; o.y += 0x100; o.+0x04 z = -120
                                if o.+0x34 (tag variant) == 1:     // dead code: tag 48 has variant 0
                                    o.+0x74/+0x78 = o.x/o.y (home); o.+0x3a = o.x/512; o.+0x3c = o.y/512
                                    o.+0x4e = 12; if cur_road_type == 1: heading 0, o.+0x3c += 5
                                    else: heading 90, o.+0x3a += 5;   o.+0x56 = 0
enemy_spawn_periodic 0x48a40:   // spawn_dispatch: cities 2,3 only, every 40 "animation ticks"
    s = street_pool_alloc(0, 20); if s == -1: return
    o.think = enemy_vehicle_think; variant 0; state 22; group = 0x8b4ec[city]
    enemy_spawn_init(); clear
    if city == 2 or 3:
        o.z = -140 - rand8()%64; o.+0x4e = 40 + rand8()%32; o.+0x4c speed = 64; o.+0x64 = 5
        o.+0x66 tint = (city == 2) ? 2 : 0
    obj_place_polar_from_cab(s, rand8()*16, 0x800)       // 0x2d99c
    o.+0x52 = atan2_deg(s16(cam.x - o.x), s16(o.y - cam.y)) + 90  (wrapped to 0..359); o.+0x54 = o.+0x52
                                                          // = the bearing to the cab (§8.1)
    o.+0x3c = 200; o.+0x3a = rand8() % 2
obj_place_polar_from_cab(s, off, dist):   a = wrap_0x1680(word 0x8ec90 cab heading + off*16)
    sincos16(a, &sn, &cs); o.x = cam.x + (sn*dist >> 11); o.y = cam.y + (cs*dist >> 11)
    // off is in degrees and = rand8()*16, so a = cab heading + rand8()*256 in 1/16 degree, i.e.
    // rand8()*16 degrees; the single wrap leaves it out of range and sincos16 reduces it. The
    // spinners come from 45 directions, multiples of 8 degrees from the cab heading (§8.1).
```
The periodic timer: word 0x85d60 starts at 0; it is decremented only on frames where the animation
tick counter word 0x93934 == 0 (that counter runs `fps_mul_table[1]`..0, reloaded from 0x8f792; at
fps_measure 28 it is 0 every 3rd frame). When it reaches <= 0 it is reset to 40 and
`enemy_spawn_periodic` runs: one spinner every 120 frames (3.2 s at 38 Hz) in PCITY and JCITY,
as long as a street slot is free (it can take all 20).

Note for `atan2_deg` 0x30980: with `eax = a`, `edx = b` it returns the math angle of (a, b)
(0 = +a axis, 90 = +b axis), whole degrees 0..359. Passing (dx, dy) gives "math" angles; passing
(dy, dx) gives compass bearings. The code above passes (dx, dy).

### 3.5 Despawning

At the end of every `enemy_vehicle_think` frame, `vehicle_despawn_check` 0x197a4:
```
if o.+0x70 == 0:                                   // mission vehicles set +0x70 (cleared when mission state 0x9390a == 0)
    dcx = (cam.x >> 9) - (o.x >> 9); dcy = (cam.y >> 9) - (o.y >> 9)
    lim = (o.state == 3) ? 3 : 5
    if |dcx| > lim || |dcy| > lim: obj_despawn_release_cell()   // think = street_slot_idle, cell flag 0x80 cleared
```
Other despawns (§4): state 0 -> despawn immediately; state 23 (entered when the vehicle is on a
road-type-16 cell, except types 11/12 and state 23 itself) falls: `+0x3a` += 1 per animation tick up to
word 0x8f7b0 (`fps_mul_table[16]`), `z += +0x3a` every frame, despawn when `z > floor + 20`.
Tag-spawned vehicles keep `+0x6c` = their cell, so the cell's tag can fire again after they despawn.

### 3.6 ENEMY.ENC (`load_enemy_enc` 0x45748, called from `level_load_actors`)

2730 bytes = 1365 little-endian s16. Loaded every level start:

| words | destination | layout |
|---|---|---|
| 0..34 | type_tab 0x93660 | [5 levels][7 groups] vehicle type, 99 = unused |
| 35..69 | cond_tab 0xa9188 | [5][7] spawn condition: 3 always, 1 only if spawn cell road type 1..11, 2 only otherwise, 0 never (ambient) |
| 70..194 | vehicle_rec 0x936a6 | 25 x 5 words {f0 radius, f1 hover, f2 mass, f3 size, f4 half-height}; after loading, `if f1 > 100: f1 = -(f1-100)` (0x45954) |
| 195..244 | dmg_tab 0xa9160 | only the current level's 10 words: `0xa9160[i] = w[195 + city*10 + i]` (damage to the player per attack kind; used indices 2,3,4,6,7,8, see weapons/§4) |
| 245..1364 | group_rec 0x8ee40 | only the current level: 28 records x 8 words, `0x8ee40 + i*16 = w[245 + city*224 + i*8 ..]`, i = group*4 + variant |

Group record words: `{hp -> +0x46, speed -> +0x4e (+rand%8), accel (0x19010), decel (0x19010), f4 -> +0x5c, f5 -> +0x5e, w6, w7}`; w6/w7 are never read.

Vehicle types (rec values; `hover` after the >100 conversion):

| type | sprites | f0 radius +0x3e | f1 raw | hover h (after load) | z at spawn = floor + h - 25 | f2 mass +0x68 | f3 size +0x16 | f4 half-height +0x42 |
|---|---|---|---|---|---|---|---|---|
| 0 | PUMTFR1 | 32 | 3 | 3 | floor-22 | 12 | 512 | 10 |
| 1 | BOSSGUY1+2 | 48 | 107 | -7 | floor-32 | 15 | 512 | 15 |
| 2 | CYCTSPR | 16 | 1 | 1 | floor-24 | 7 | 512 | 10 |
| 3 | 4X4SPR1 | 16 | 107 | -7 | floor-32 | 15 | 512 | 10 |
| 4 | CYCTWIN | 16 | 1 | 1 | floor-24 | 7 | 512 | 12 |
| 5 | MAKOCAM | 32 | 4 | 4 | floor-21 | 15 | 512 | 15 |
| 6 | BTANKER1+2 | 48 | 112 | -12 | floor-37 | 25 | 640 | 15 |
| 7 | CUBVSPR1+2 | 48 | 102 | -2 | floor-27 | 25 | 512 | 15 |
| 8 | CAB1SPR | 32 | 3 | 3 | floor-22 | 12 | 512 | 10 |
| 9 | COMPSPR | 32 | 3 | 3 | floor-22 | 11 | 512 | 10 |
| 10 | OFF2 | 24 | 103 | -3 | floor-28 | 15 | 512 | 10 |
| 11 | SPINSPR1+2 | 48 | 102 | -2 | floor-27 | 75 | 512 | 15 |
| 12 | BLIMSPR1+2 | 64 | 102 | -2 | floor-27 | 20 | 512 | 50 |
| 13 | FALCSPR | 24 | 6 | 6 | floor-19 | 10 | 512 | 10 |
| 14 | CHOPSPR1 | 16 | 0 | 0 | floor-25 | 10 | 512 | 10 |
| 15 | RMBKSPR | 16 | 0 | 0 | floor-25 | 8 | 512 | 10 |
| 16 | NOMTSPR | 24 | 102 | -2 | floor-27 | 22 | 512 | 10 |
| 17 | TARGSPR1+2 | 40 | 118 | -18 | floor-43 | 100 | 512 | 20 |
| 18 | YZBKSPR | 32 | 0 | 0 | floor-25 | 9 | 512 | 10 |
| 19 | MONSTSPR | 48 | 117 | -17 | floor-42 | 75 | 640 | 30 |
| 20 | JITNSPR | 24 | 102 | -2 | floor-27 | 50 | 512 | 15 |

Words 21..24 of vehicle_rec are all zero (unused types). Sprite frame counts: every listed file has
9 frames (views 0..8) except BOSSGUY1 7 + BOSSGUY2 2, BTANKER1 7 + 2, CUBVSPR1 7 + 2, BLIMSPR1 5 +
BLIMSPR2 4, SPINSPR1 8 + SPINSPR2 9 (frame 0 used; 1..8 are small debris-like frames, unused by
`vehicle_draw`), 4X4SPR1 12 (frames 9..11 unused by `vehicle_draw`), TARGSPR1 9 + TARGSPR2 9.

Vehicle names (GUESS, from the file names): 0 pumper/fire truck?, 1 boss car, 2 motorcycle, 3 4x4,
4 twin-cycle, 5 Mako camper, 6 big tanker, 7 cube van, 8 cab (other taxis), 9 compact, 10 off-roader,
11 "spinner" flying car (the periodic flyer; altitude -140..-203), 12 blimp, 13 Falcon flyer,
14 chopper, 15 road bike, 16 nomad truck, 17 "target" tank with a turret (two sprites), 18 YZ dirt bike,
19 monster truck, 20 jitney.

Groups per level: `type / condition` (99 = unused group):


| level | g0 | g1 | g2 | g3 | g4 | g5 | g6 |
|---|---|---|---|---|---|---|---|
| 0 | 8 / c3 | 6 / c3 | 2 / c3 | 4 / c3 | 5 / c3 | 18 / c3 | 12 / c0 |
| 1 | 8 / c3 | 0 / c3 | 2 / c3 | 4 / c3 | 9 / c3 | 13 / c3 | 12 / c0 |
| 2 | 19 / c3 | 15 / c1 | 18 / c1 | 3 / c2 | 10 / c2 | 11 / c0 | 99 (unused) |
| 3 | 8 / c3 | 16 / c3 | 14 / c3 | 1 / c3 | 11 / c0 | 5 / c3 | 99 (unused) |
| 4 | 12 / c0 | 17 / c3 | 7 / c3 | 20 / c3 | 15 / c3 | 14 / c3 | 99 (unused) |

Damage table (current level copied to 0xa9160[10]):


| level | idx 0..9 |
|---|---|
| 0 | 9 0 0 40 80 30 0 40 30 0 |
| 1 | 7 0 0 30 70 15 0 40 30 0 |
| 2 | 8 0 0 40 75 25 0 35 30 0 |
| 3 | 10 0 0 50 85 40 0 50 50 0 |
| 4 | 15 0 0 60 45 45 0 60 50 0 |

Group records (`hp, speed, accel, decel, f4, f5, w6, w7`; index = group.variant). Group 6 of levels
2..4 is all zero (unused). Variant 3 is drawn untinted (tint 0); variants 0..2 get a random tint 1..7.


Level 0 (word 0xf5.. in the file; loaded to 0x8ee40):

| group.variant | hp | speed | accel | decel | f4 (+0x5c) | f5 (+0x5e) | w6 | w7 |
|---|---|---|---|---|---|---|---|---|
| 0.0 | 20 | 18 | 1 | 8 | 0 | 0 | 0 | 0 |
| 0.1 | 30 | 20 | 2 | 8 | 0 | 0 | 0 | 0 |
| 0.2 | 35 | 22 | 3 | 8 | 0 | 3 | 0 | 0 |
| 0.3 | 40 | 20 | 4 | 8 | 0 | 0 | 0 | 0 |
| 1.0 | 30 | 20 | 2 | 6 | 0 | 0 | 0 | 0 |
| 1.1 | 40 | 20 | 2 | 6 | 0 | 0 | 0 | 0 |
| 1.2 | 50 | 20 | 2 | 6 | 0 | 5 | 0 | 0 |
| 1.3 | 56 | 20 | 2 | 6 | 0 | 1 | 0 | 0 |
| 2.0 | 10 | 30 | 2 | 8 | 0 | 0 | 0 | 0 |
| 2.1 | 12 | 32 | 3 | 8 | 0 | 2 | 0 | 0 |
| 2.2 | 14 | 34 | 4 | 8 | 1 | 2 | 0 | 0 |
| 2.3 | 16 | 20 | 6 | 8 | 1 | 2 | 0 | 0 |
| 3.0 | 12 | 28 | 2 | 8 | 0 | 0 | 0 | 0 |
| 3.1 | 14 | 29 | 3 | 8 | 0 | 2 | 0 | 0 |
| 3.2 | 16 | 35 | 4 | 8 | 1 | 2 | 0 | 0 |
| 3.3 | 18 | 34 | 6 | 8 | 1 | 2 | 0 | 0 |
| 4.0 | 20 | 20 | 2 | 10 | 0 | 0 | 0 | 0 |
| 4.1 | 20 | 20 | 4 | 10 | 0 | 3 | 0 | 0 |
| 4.2 | 22 | 22 | 6 | 10 | 1 | 3 | 0 | 0 |
| 4.3 | 24 | 22 | 6 | 10 | 1 | 3 | 0 | 0 |
| 5.0 | 20 | 26 | 2 | 8 | 0 | 0 | 0 | 0 |
| 5.1 | 20 | 40 | 4 | 8 | 1 | 2 | 0 | 0 |
| 5.2 | 20 | 30 | 6 | 8 | 1 | 2 | 0 | 0 |
| 5.3 | 20 | 30 | 8 | 8 | 1 | 2 | 0 | 0 |
| 6.0 | 50 | 10 | 4 | 8 | 0 | 0 | 0 | 0 |
| 6.1 | 50 | 16 | 4 | 8 | 0 | 0 | 0 | 0 |
| 6.2 | 50 | 20 | 4 | 8 | 0 | 0 | 0 | 0 |
| 6.3 | 50 | 24 | 4 | 8 | 0 | 0 | 0 | 0 |

Level 1 (word 0x1d5.. in the file; loaded to 0x8ee40):

| group.variant | hp | speed | accel | decel | f4 (+0x5c) | f5 (+0x5e) | w6 | w7 |
|---|---|---|---|---|---|---|---|---|
| 0.0 | 24 | 23 | 6 | 8 | 0 | 0 | 0 | 0 |
| 0.1 | 28 | 22 | 6 | 8 | 0 | 0 | 0 | 0 |
| 0.2 | 35 | 22 | 6 | 8 | 0 | 0 | 0 | 0 |
| 0.3 | 38 | 17 | 4 | 8 | 0 | 0 | 0 | 0 |
| 1.0 | 20 | 25 | 6 | 8 | 0 | 0 | 0 | 0 |
| 1.1 | 20 | 25 | 6 | 8 | 0 | 0 | 0 | 0 |
| 1.2 | 25 | 20 | 4 | 8 | 1 | 0 | 0 | 0 |
| 1.3 | 25 | 17 | 4 | 8 | 1 | 0 | 0 | 0 |
| 2.0 | 10 | 26 | 6 | 8 | 0 | 0 | 0 | 0 |
| 2.1 | 12 | 50 | 6 | 8 | 0 | 0 | 0 | 0 |
| 2.2 | 14 | 38 | 6 | 8 | 1 | 2 | 0 | 0 |
| 2.3 | 16 | 24 | 6 | 8 | 1 | 2 | 0 | 0 |
| 3.0 | 12 | 28 | 6 | 8 | 0 | 0 | 0 | 0 |
| 3.1 | 14 | 40 | 6 | 8 | 0 | 0 | 0 | 0 |
| 3.2 | 16 | 30 | 6 | 8 | 1 | 2 | 0 | 0 |
| 3.3 | 18 | 20 | 6 | 8 | 1 | 2 | 0 | 0 |
| 4.0 | 10 | 20 | 6 | 8 | 0 | 0 | 0 | 0 |
| 4.1 | 12 | 20 | 6 | 8 | 1 | 0 | 0 | 0 |
| 4.2 | 14 | 20 | 6 | 8 | 1 | 3 | 0 | 0 |
| 4.3 | 16 | 15 | 6 | 8 | 1 | 3 | 0 | 0 |
| 5.0 | 20 | 25 | 4 | 8 | 0 | 0 | 0 | 0 |
| 5.1 | 22 | 30 | 8 | 0 | 0 | 3 | 0 | 0 |
| 5.2 | 24 | 25 | 4 | 8 | 1 | 3 | 0 | 0 |
| 5.3 | 26 | 20 | 4 | 8 | 1 | 3 | 0 | 0 |
| 6.0 | 50 | 10 | 4 | 8 | 0 | 0 | 0 | 0 |
| 6.1 | 50 | 12 | 4 | 8 | 0 | 0 | 0 | 0 |
| 6.2 | 50 | 17 | 4 | 8 | 0 | 0 | 0 | 0 |
| 6.3 | 50 | 20 | 4 | 8 | 0 | 0 | 0 | 0 |

Level 2 (word 0x2b5.. in the file; loaded to 0x8ee40):

| group.variant | hp | speed | accel | decel | f4 (+0x5c) | f5 (+0x5e) | w6 | w7 |
|---|---|---|---|---|---|---|---|---|
| 0.0 | 50 | 10 | 3 | 8 | 0 | 0 | 0 | 0 |
| 0.1 | 50 | 10 | 3 | 8 | 0 | 0 | 0 | 0 |
| 0.2 | 50 | 10 | 3 | 8 | 1 | 5 | 0 | 0 |
| 0.3 | 50 | 10 | 4 | 8 | 1 | 5 | 0 | 0 |
| 1.0 | 20 | 10 | 4 | 8 | 0 | 0 | 0 | 0 |
| 1.1 | 25 | 32 | 6 | 8 | 0 | 2 | 0 | 0 |
| 1.2 | 30 | 14 | 4 | 8 | 1 | 2 | 0 | 0 |
| 1.3 | 40 | 16 | 4 | 8 | 1 | 2 | 0 | 0 |
| 2.0 | 20 | 10 | 4 | 8 | 0 | 0 | 0 | 0 |
| 2.1 | 25 | 32 | 6 | 8 | 0 | 2 | 0 | 0 |
| 2.2 | 30 | 14 | 4 | 8 | 1 | 2 | 0 | 0 |
| 2.3 | 40 | 15 | 6 | 8 | 1 | 2 | 0 | 0 |
| 3.0 | 20 | 14 | 4 | 8 | 0 | 0 | 0 | 0 |
| 3.1 | 22 | 14 | 6 | 0 | 0 | 3 | 0 | 0 |
| 3.2 | 24 | 14 | 4 | 8 | 1 | 3 | 0 | 0 |
| 3.3 | 26 | 10 | 4 | 8 | 1 | 3 | 0 | 0 |
| 4.0 | 20 | 14 | 4 | 8 | 0 | 0 | 0 | 0 |
| 4.1 | 22 | 14 | 6 | 0 | 0 | 3 | 0 | 0 |
| 4.2 | 24 | 14 | 4 | 8 | 1 | 3 | 0 | 0 |
| 4.3 | 26 | 10 | 4 | 8 | 1 | 3 | 0 | 0 |
| 5.0 | 50 | 20 | 1 | 8 | 0 | 0 | 0 | 0 |
| 5.1 | 50 | 20 | 2 | 8 | 0 | 0 | 0 | 0 |
| 5.2 | 50 | 20 | 3 | 8 | 0 | 0 | 0 | 0 |
| 5.3 | 50 | 20 | 4 | 8 | 0 | 0 | 0 | 0 |
| 6.0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |
| 6.1 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |
| 6.2 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |
| 6.3 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |

Level 3 (word 0x395.. in the file; loaded to 0x8ee40):

| group.variant | hp | speed | accel | decel | f4 (+0x5c) | f5 (+0x5e) | w6 | w7 |
|---|---|---|---|---|---|---|---|---|
| 0.0 | 20 | 18 | 4 | 8 | 0 | 0 | 0 | 0 |
| 0.1 | 25 | 24 | 6 | 8 | 0 | 0 | 0 | 0 |
| 0.2 | 30 | 22 | 4 | 8 | 0 | 0 | 0 | 0 |
| 0.3 | 35 | 20 | 4 | 8 | 0 | 0 | 0 | 0 |
| 1.0 | 30 | 20 | 4 | 8 | 1 | 3 | 0 | 0 |
| 1.1 | 30 | 24 | 4 | 8 | 1 | 3 | 0 | 0 |
| 1.2 | 40 | 28 | 6 | 8 | 1 | 3 | 0 | 0 |
| 1.3 | 40 | 22 | 4 | 8 | 1 | 3 | 0 | 0 |
| 2.0 | 20 | 20 | 6 | 8 | 1 | 2 | 0 | 0 |
| 2.1 | 20 | 40 | 8 | 8 | 1 | 2 | 0 | 0 |
| 2.2 | 30 | 20 | 6 | 8 | 1 | 2 | 0 | 0 |
| 2.3 | 30 | 20 | 6 | 8 | 1 | 2 | 0 | 0 |
| 3.0 | 20 | 22 | 6 | 8 | 1 | 2 | 0 | 0 |
| 3.1 | 22 | 24 | 6 | 8 | 1 | 2 | 0 | 0 |
| 3.2 | 24 | 20 | 6 | 8 | 1 | 2 | 0 | 0 |
| 3.3 | 26 | 20 | 6 | 8 | 1 | 2 | 0 | 0 |
| 4.0 | 50 | 20 | 4 | 8 | 0 | 0 | 0 | 0 |
| 4.1 | 50 | 20 | 4 | 0 | 0 | 0 | 0 | 0 |
| 4.2 | 50 | 20 | 4 | 8 | 0 | 0 | 0 | 0 |
| 4.3 | 50 | 20 | 4 | 8 | 0 | 0 | 0 | 0 |
| 5.0 | 20 | 24 | 2 | 8 | 1 | 2 | 0 | 0 |
| 5.1 | 22 | 26 | 3 | 8 | 1 | 2 | 0 | 0 |
| 5.2 | 24 | 20 | 4 | 8 | 6 | 2 | 0 | 0 |
| 5.3 | 26 | 20 | 6 | 8 | 6 | 2 | 0 | 0 |
| 6.0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |
| 6.1 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |
| 6.2 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |
| 6.3 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |

Level 4 (word 0x475.. in the file; loaded to 0x8ee40):

| group.variant | hp | speed | accel | decel | f4 (+0x5c) | f5 (+0x5e) | w6 | w7 |
|---|---|---|---|---|---|---|---|---|
| 0.0 | 50 | 20 | 4 | 8 | 0 | 0 | 0 | 0 |
| 0.1 | 50 | 20 | 4 | 8 | 0 | 0 | 0 | 0 |
| 0.2 | 50 | 20 | 4 | 8 | 0 | 0 | 0 | 0 |
| 0.3 | 50 | 20 | 4 | 8 | 0 | 0 | 0 | 0 |
| 1.0 | 50 | 9 | 1 | 2 | 0 | 0 | 0 | 0 |
| 1.1 | 50 | 7 | 1 | 2 | 0 | 0 | 0 | 0 |
| 1.2 | 50 | 5 | 1 | 2 | 0 | 0 | 0 | 0 |
| 1.3 | 50 | 5 | 1 | 2 | 0 | 0 | 0 | 0 |
| 2.0 | 30 | 15 | 2 | 8 | 1 | 5 | 0 | 0 |
| 2.1 | 30 | 20 | 2 | 8 | 1 | 5 | 0 | 0 |
| 2.2 | 30 | 18 | 4 | 8 | 1 | 5 | 0 | 0 |
| 2.3 | 30 | 24 | 6 | 8 | 1 | 5 | 0 | 0 |
| 3.0 | 20 | 10 | 4 | 8 | 0 | 0 | 0 | 0 |
| 3.1 | 22 | 24 | 8 | 0 | 0 | 3 | 0 | 0 |
| 3.2 | 24 | 18 | 4 | 8 | 1 | 3 | 0 | 0 |
| 3.3 | 26 | 10 | 4 | 8 | 3 | 3 | 0 | 0 |
| 4.0 | 20 | 16 | 2 | 8 | 1 | 2 | 0 | 0 |
| 4.1 | 22 | 30 | 4 | 8 | 1 | 2 | 0 | 0 |
| 4.2 | 24 | 26 | 6 | 8 | 1 | 2 | 0 | 0 |
| 4.3 | 26 | 20 | 6 | 8 | 1 | 2 | 0 | 0 |
| 5.0 | 20 | 18 | 2 | 8 | 1 | 2 | 0 | 0 |
| 5.1 | 22 | 24 | 4 | 8 | 1 | 2 | 0 | 0 |
| 5.2 | 24 | 26 | 6 | 8 | 1 | 2 | 0 | 0 |
| 5.3 | 26 | 24 | 6 | 8 | 1 | 2 | 0 | 0 |
| 6.0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |
| 6.1 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |
| 6.2 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |
| 6.3 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |

### 3.7 Sprite loading (`level_load_actors` 0x2c1dc)

```
load_enemy_enc()
pool = [0x93324]; groups_used (word 0x8e9b0) = 0
for g in 0..6:
    t = type_tab[city][g]; if t == 99: continue
    groups_used++
    for (name, setvar) in vehicle_sprite_lists[t]:          // 0x86848[t] -> {char* name, u32* setvar} pairs, name 0 ends
        *setvar = pool; pool += spr_load_colmajor_into(name, setvar)
pool = [0x93328]
for (name, setvar) in ped_sprite_lists[city]: same (0x86924[city]; peds are §5)
```
A type used by two groups is loaded twice (harmless; the pointer is simply overwritten).

| type | sprite files -> set pointer variable |
|---|---|
| 0 | pumtfr1 -> 0x8f520 |
| 1 | bossguy1 -> 0x8f524, bossguy2 -> 0x8f528 |
| 2 | cyctspr -> 0x8f52c |
| 3 | 4x4spr1 -> 0x8f530 |
| 4 | cyctwin -> 0x8f534 |
| 5 | makocam -> 0x8f538 |
| 6 | btanker1 -> 0x8f53c, btanker2 -> 0x8f540 |
| 7 | cubvspr1 -> 0x8f544, cubvspr2 -> 0x8f548 |
| 8 | cab1spr -> 0x8f54c |
| 9 | compspr -> 0x8f550 |
| 10 | off2 -> 0x8f554 |
| 11 | spinspr1 -> 0x8f558, spinspr2 -> 0x8f55c |
| 12 | blimspr1 -> 0x8f560, blimspr2 -> 0x8f564 |
| 13 | falcspr -> 0x8f568 |
| 14 | chopspr1 -> 0x8f56c |
| 15 | rmbkspr -> 0x8f570 |
| 16 | nomtspr -> 0x8f574 |
| 17 | targspr1 -> 0x8f578, targspr2 -> 0x8f57c |
| 18 | yzbkspr -> 0x8f580 |
| 19 | monstspr -> 0x8f584 |
| 20 | jitnspr -> 0x8f588 |

Types loaded per city (= the level's group list): CITY {8,6,2,4,5,18,12}, KCITY {8,0,2,4,9,13,12},
PCITY {19,15,18,3,10,11}, JCITY {8,16,14,1,11,5}, WCITY {12,17,7,20,15,14}.
Shared effect sets used by vehicles (loaded once by `load_effect_sprites` 0x2c328): SHAD8DK -> 0x8f5dc
(shadow), EFFECTS -> 0x8f994 (muzzle flashes, frames 0..5), FIRE -> 0x93350, EXPLO -> 0x933d0.

### 3.8 Drawing (`vehicle_draw` 0x18154)

Called at the end of `enemy_vehicle_think` (unless state == 3), from the explosion handlers
0x3dd54 / 0x3df08 (explosion frames 0..1) and from 0x48694. It reads the vehicle position from the
think's copies `veh_x` 0x93434 / `veh_y` 0x93438 (= o.x, o.y), the floor height dword 0x8e790
(= `floor_height_below(o.x, o.y, o.z)` computed by the think) and the object fields.

```
vehicle_draw():                                   // o = current object
    h  = (state == 16) ? o.+0x2a : o.+0x52        // draw heading, degrees
    dx = s16(cam.x - o.x); dy = s16(cam.y - o.y)  // 16-bit differences
    phi = atan2_deg(dx, dy)                       // math angle of the vector vehicle->camera, 0 = +x, 90 = +y
    s = phi + h + 101;  if s > 359: s -= 360;  if s > 359: s -= 360
    sec = (2*s) / 45                              // 16 sectors of 22.5 degrees, 0..15
    // 1. shadow (always drawn first)
    floor = word 0x8e790
    sh_frame = (o.type == 11 || o.type == 12) ? 8 : (sec & 7)        // SHAD8DK: 0..7 directional (180-deg symmetric), 8 round
    drawlist_add(flags = sh_frame, sprite = *0x8f5dc, o.x, o.y, z = floor, size = 0x200 - (floor - o.z))
    // 2. body
    k = (sec + 8) & 15;  mirror = 0
    if k > 8: k = 16 - k; mirror = 0x40          // views 0..8: 0 front, 4 side, 8 rear; 9..15 mirrored
    idx = k; nparts = 1
    switch o.type:                                // jump table 0x18100
      0: if o.+0x64 == 4 && k < 3: idx = 9 + k*4 + (o.+0x30 & 3); nparts = 2;     table 0x84770
      1: if o.+0x64 == 4 && k < 3: idx = 9 + k*4 + (o.+0x30 & 3); nparts = 2
         elif o.+0x64 == 5 && k > 3: idx = 0x15 + (k-4)*2 + (o.+0x30 & 1); nparts = 2;   table 0x84ba0
      2: if o.+0x64 == 4 && k < 3: idx = 9 + k*4 + (o.+0x30 & 3); nparts = 2;     table 0x843ec
      3: if o.+0x64 == 4 && k < 2: idx = 9 + k*4 + (o.+0x30 & 3); nparts = 2;     table 0x848cc
      4: if o.+0x64 == 4 && k < 3: idx = 9 + k*2 + (o.+0x30 & 1); nparts = 2;     table 0x844e8
      5: if o.+0x64 == 4 && k < 2: idx = 9 + k*2 + (o.+0x30 & 1); nparts = 2;     table 0x84cc4
      6: 0x849d4  7: 0x84db4  8: 0x84d48  9: 0x84e20  10: 0x84968  11: 0x84e8c  12: 0x84f64
      13: 0x84fd0 14: 0x8456c 15: 0x845d8 16: 0x84ef8 17: 0x850a8 18: 0x84644 19: 0x85114 20: 0x85180
    size = o.+0x16; tint = (s8) o.+0x66
    if o.type == 8: tint = 3                       // other cabs are always drawn with tint table 3
    if o.type == 9: size = 0x180                   // compacts are always drawn at size 384
    drawlist_add_ex(flags = 0x80 | nparts | mirror, partlist = table[idx], o.x, o.y, z = o.+0x04, size, tint)
    if o.type == 17: vehicle_draw_turret_t17()
```

`vehicle_draw_turret_t17` 0x18bbc repeats the sector computation with `h = o.+0x34` (turret heading),
then `drawlist_add_ex(0x81 | mirror, table 0x85084[k], o.x, o.y, o.z, o.+0x16, o.+0x66)` (TARGSPR2 frame
k at offset (0,0)). Type 17's base list (0x850a8) is TARGSPR1 frame k shifted down by dy = 30..31.

Sanity check of the formula: camera straight in front of the vehicle (vector = forward = (sin h, cos h),
phi = 90 - h) gives s = 191, sec = 8, k = 0 = front view; camera behind gives k = 8; camera on the
vehicle's right (compass bearing h - 90) gives k = 4 unmirrored, on its left k = 4 mirrored.

`+0x64 == 4` = firing forward (front views get a muzzle flash from EFFECTS.SPR), `+0x64 == 5` = boss
firing backwards; `+0x30` is the flash animation counter (both written by the AI/weapon code, §4).
`drawlist_add_ex` 0x4138c is `drawlist_add` plus the tint byte at entry +0x15; plain `drawlist_add`
leaves +0x15 untouched (stale from the previous use of that entry - GUESS: use tint -1 = untinted
colormap for shadows/fire/wrecks in a port). Rendering of entries: renderer_spec.md §7.3 (`actor_draw`):
composite parts are `{u32 *setvar, u8 frame, s8 dx, s8 dy, u8 pad}`, centred at
`(sx +/- dx*s>>8, sy + dy*s>>8)` with s = size*128/z (`-` when mirrored).

**Fire / damage** (end of `enemy_vehicle_think` 0x180c5): if `o.hp (+0x46) <= 7`, or `type == 11 &&
o.+0x64 == 3`: `vehicle_draw_fire(2)`.
```
vehicle_draw_fire(dz):                          // 0x18cac
    f = (slot & 2) ? word 0x93936 : word 0x93932  // two 0..5 counters, +1 every animation tick (player_think 0x31287), both reset to 0
    list = (slot & 1) ? fireB[f] (0x85238) : fireA[f] (0x851dc)
    drawlist_add(0x81, list, o.x, o.y, z = o.z - dz, size = o.+0x16)
```
fireA (FIRE.SPR frame, dx, dy): f0 (0,0) f1 (0,-1) f2 (2,-1) f3 (-2,2) f4 (-1,2) f5 (-1,2) [f6 (1,1) unused].
fireB: FIRE frames 7, 8, 9, 10, 11, 12 at (0,0) [entries 6,7 = frame 13, unused].
(Both counters are always equal, so slot bit 1 has no visible effect.)

**State 3 (destroyed)** `vehicle_state_destroyed` 0x3dbdc switches on byte +0x21 (explosion style 0..3
-> 0x3df08 / 0x3dd54 / 0x3de3c / 0x3dca4; §4 / effects). Style 0 (`0x3df08`), per frame:
```
if o.b20 == 0 && o.+0x3c != 0x291: o.+0x3c = 0x291; sound_play_at_distance()     // explosion sound once
if o.b20 == 12: vehicle_draw_wreck(); return                                      // final state, stays forever
if o.b20 < 2: vehicle_draw() else vehicle_draw_wreck()
drawlist_add(flags = o.b20, EXPLO (*0x933d0), o.x, o.y, z = o.+0x04, size = o.+0x16)   // explosion frame 0..11
o.b20++
```
`vehicle_draw_wreck` 0x3dfe4: temporarily `o.z = floor - 10` (restored on return), `drawlist_add(12, EXPLO, o.x, o.y, o.z, o.+0x16)`
(EXPLO frame 12 = charred wreck), then `vehicle_draw_fire(8)`. The state-3 handler also zeroes +0x3e
(radius) every frame, so wrecks no longer collide with the cab or block spawns.
Tag-33 wrecks start directly in this final wreck state.

### 3.9 rand8 table

Moved to Appendix A.

### 3.10 Composite part tables (one pointer per index; each part list = `{u32 *setvar, u8 frame, s8 dx, s8 dy, u8 0}` x nparts)

Indices 0..8 are the 9 views (1 part). Indices >= 9 exist only for types 0..5 and are 2-part lists: body view + EFFECTS.SPR muzzle-flash frame (§3.8 formulas).

| type (table) | idx: sprite frame (dx,dy) [+ EFFECTS frame (dx,dy)] |
|---|---|
| 0 (0x84770) | 0: PUMTFR1 0 (0,0); 1: PUMTFR1 1 (0,1); 2: PUMTFR1 2 (-1,0); 3: PUMTFR1 3 (-1,0); 4: PUMTFR1 4 (0,0); 5: PUMTFR1 5 (-1,1); 6: PUMTFR1 6 (-5,1); 7: PUMTFR1 7 (-5,0); 8: PUMTFR1 8 (1,1); 9: PUMTFR1 0 (0,0) + FX 1 (-19,2); 10: PUMTFR1 0 (0,0) + FX 0 (21,3); 11: PUMTFR1 0 (0,0) + FX 0 (-17,3); 12: PUMTFR1 0 (0,0) + FX 1 (20,2); 13: PUMTFR1 1 (0,1) + FX 2 (4,3); 14: PUMTFR1 1 (0,1) + FX 3 (38,3); 15: PUMTFR1 1 (0,1) + FX 3 (5,4); 16: PUMTFR1 1 (0,1) + FX 2 (37,2); 17: PUMTFR1 2 (-1,0) + FX 4 (25,2); 18: PUMTFR1 2 (-1,0) + FX 5 (51,1); 19: PUMTFR1 2 (-1,0) + FX 5 (28,3); 20: PUMTFR1 2 (-1,0) + FX 4 (50,0) |
| 1 (0x84ba0) | 0: BOSSGUY1 0 (0,0); 1: BOSSGUY1 1 (0,1); 2: BOSSGUY1 2 (-1,1); 3: BOSSGUY1 3 (-1,1); 4: BOSSGUY1 4 (-1,1); 5: BOSSGUY1 5 (-5,1); 6: BOSSGUY1 6 (-10,2); 7: BOSSGUY2 0 (-10,2); 8: BOSSGUY2 1 (-3,1); 9: BOSSGUY1 0 (0,0) + FX 1 (-14,0); 10: BOSSGUY1 0 (0,0) + FX 0 (16,1); 11: BOSSGUY1 0 (0,0) + FX 0 (-13,1); 12: BOSSGUY1 0 (0,0) + FX 1 (15,1); 13: BOSSGUY1 1 (0,1) + FX 2 (11,0); 14: BOSSGUY1 1 (0,1) + FX 3 (39,1); 15: BOSSGUY1 1 (0,1) + FX 3 (12,1); 16: BOSSGUY1 1 (0,1) + FX 2 (38,0); 17: BOSSGUY1 2 (-1,1) + FX 4 (38,-3); 18: BOSSGUY1 2 (-1,1) + FX 5 (58,-2); 19: BOSSGUY1 2 (-1,1) + FX 5 (42,-1); 20: BOSSGUY1 2 (-1,1) + FX 4 (55,-3); 21: BOSSGUY1 4 (-2,1) + FX 1 (-44,-2); 22: BOSSGUY1 4 (-2,1) + FX 0 (-43,-1); 23: BOSSGUY1 5 (-5,1) + FX 1 (-37,-2); 24: BOSSGUY1 5 (-5,1) + FX 0 (-36,-1); 25: BOSSGUY1 6 (-10,2) + FX 0 (-27,-1); 26: BOSSGUY1 6 (-10,2) + FX 1 (-28,-2); 27: BOSSGUY2 0 (-10,2) + FX 1 (-17,-2); 28: BOSSGUY2 0 (-10,2) + FX 0 (-16,-1); 29: BOSSGUY2 1 (-3,1) + FX 1 (-3,-2); 30: BOSSGUY2 1 (-3,1) + FX 0 (-2,-2) |
| 2 (0x843ec) | 0: CYCTSPR 0 (0,0); 1: CYCTSPR 1 (2,1); 2: CYCTSPR 2 (3,1); 3: CYCTSPR 3 (2,0); 4: CYCTSPR 4 (0,-1); 5: CYCTSPR 5 (-1,0); 6: CYCTSPR 6 (-1,0); 7: CYCTSPR 7 (-1,0); 8: CYCTSPR 8 (1,1); 9: CYCTSPR 0 (0,0) + FX 1 (-3,0); 10: CYCTSPR 0 (0,0) + FX 0 (5,2); 11: CYCTSPR 0 (0,0) + FX 0 (-2,2); 12: CYCTSPR 0 (0,0) + FX 1 (4,1); 13: CYCTSPR 1 (2,1) + FX 2 (13,0); 14: CYCTSPR 1 (2,1) + FX 3 (19,1); 15: CYCTSPR 1 (2,1) + FX 3 (15,1); 16: CYCTSPR 1 (2,1) + FX 2 (18,0); 17: CYCTSPR 2 (3,1) + FX 4 (26,-1); 18: CYCTSPR 2 (3,1) + FX 5 (27,0); 19: CYCTSPR 2 (3,1) + FX 5 (32,0); 20: CYCTSPR 2 (3,1) + FX 4 (29,0) |
| 3 (0x848cc) | 0: 4X4SPR1 0 (0,0); 1: 4X4SPR1 1 (3,0); 2: 4X4SPR1 2 (3,0); 3: 4X4SPR1 3 (0,0); 4: 4X4SPR1 4 (1,-1); 5: 4X4SPR1 5 (2,0); 6: 4X4SPR1 6 (-2,0); 7: 4X4SPR1 7 (-5,0); 8: 4X4SPR1 8 (-2,0); 9: 4X4SPR1 0 (0,0) + FX 1 (-11,-1); 10: 4X4SPR1 0 (0,0) + FX 0 (9,0); 11: 4X4SPR1 0 (0,0) + FX 0 (-10,0); 12: 4X4SPR1 0 (0,0) + FX 1 (8,-1); 13: 4X4SPR1 1 (3,0) + FX 2 (14,-1); 14: 4X4SPR1 1 (3,0) + FX 3 (28,0); 15: 4X4SPR1 1 (3,0) + FX 3 (15,0); 16: 4X4SPR1 1 (3,0) + FX 2 (26,-1) |
| 4 (0x844e8) | 0: CYCTWIN 0 (0,0); 1: CYCTWIN 1 (0,0); 2: CYCTWIN 2 (-2,0); 3: CYCTWIN 3 (-2,-1); 4: CYCTWIN 4 (-1,-1); 5: CYCTWIN 5 (-4,0); 6: CYCTWIN 6 (-5,1); 7: CYCTWIN 7 (-1,1); 8: CYCTWIN 8 (-1,1); 9: CYCTWIN 0 (0,0) + FX 1 (-2,-9); 10: CYCTWIN 0 (0,0) + FX 0 (-1,-9); 11: CYCTWIN 1 (0,0) + FX 2 (4,-9); 12: CYCTWIN 1 (0,0) + FX 3 (5,-8); 13: CYCTWIN 2 (-2,0) + FX 4 (7,-9); 14: CYCTWIN 2 (-2,0) + FX 5 (10,-8) |
| 5 (0x84cc4) | 0: MAKOCAM 0 (0,0); 1: MAKOCAM 1 (2,0); 2: MAKOCAM 2 (0,1); 3: MAKOCAM 3 (-1,0); 4: MAKOCAM 4 (0,0); 5: MAKOCAM 5 (-1,1); 6: MAKOCAM 6 (-5,1); 7: MAKOCAM 7 (-6,1); 8: MAKOCAM 8 (0,0); 9: MAKOCAM 0 (0,0) + FX 1 (-2,-15); 10: MAKOCAM 0 (0,0) + FX 0 (0,-14); 11: MAKOCAM 1 (2,0) + FX 2 (6,-13); 12: MAKOCAM 1 (2,0) + FX 3 (8,-12) |
| 6 (0x849d4) | 0: BTANKER1 0 (0,0); 1: BTANKER1 1 (-1,1); 2: BTANKER1 2 (-1,1); 3: BTANKER1 3 (-1,1); 4: BTANKER1 4 (-1,1); 5: BTANKER1 5 (-1,2); 6: BTANKER1 6 (-7,2); 7: BTANKER2 0 (-5,2); 8: BTANKER2 1 (2,1) |
| 7 (0x84db4) | 0: CUBVSPR1 0 (0,0); 1: CUBVSPR1 1 (7,0); 2: CUBVSPR1 2 (5,0); 3: CUBVSPR1 3 (3,-1); 4: CUBVSPR1 4 (3,-1); 5: CUBVSPR1 5 (2,-2); 6: CUBVSPR1 6 (0,-2); 7: CUBVSPR2 0 (0,-2); 8: CUBVSPR2 1 (3,-2) |
| 8 (0x84d48) | 0: CAB1SPR 0 (0,0); 1: CAB1SPR 1 (7,1); 2: CAB1SPR 2 (5,0); 3: CAB1SPR 3 (2,0); 4: CAB1SPR 4 (0,0); 5: CAB1SPR 5 (0,0); 6: CAB1SPR 6 (-5,0); 7: CAB1SPR 7 (-6,0); 8: CAB1SPR 8 (-1,0) |
| 9 (0x84e20) | 0: COMPSPR 0 (0,0); 1: COMPSPR 1 (3,0); 2: COMPSPR 2 (2,0); 3: COMPSPR 3 (0,-1); 4: COMPSPR 4 (0,-1); 5: COMPSPR 5 (0,-1); 6: COMPSPR 6 (-3,-1); 7: COMPSPR 7 (-4,-1); 8: COMPSPR 8 (0,-1) |
| 10 (0x84968) | 0: OFF2 0 (0,0); 1: OFF2 1 (2,0); 2: OFF2 2 (2,1); 3: OFF2 3 (1,0); 4: OFF2 4 (0,-1); 5: OFF2 5 (1,-1); 6: OFF2 6 (-1,0); 7: OFF2 7 (-4,0); 8: OFF2 8 (-1,-1) |
| 11 (0x84e8c) | 0: SPINSPR1 0 (0,0); 1: SPINSPR1 1 (-7,0); 2: SPINSPR1 2 (-7,-1); 3: SPINSPR1 3 (-7,-2); 4: SPINSPR1 4 (-5,-4); 5: SPINSPR1 5 (-5,-5); 6: SPINSPR1 6 (-8,-6); 7: SPINSPR1 7 (-9,-6); 8: SPINSPR2 0 (0,-6) |
| 12 (0x84f64) | 0: BLIMSPR1 0 (0,0); 1: BLIMSPR1 1 (3,1); 2: BLIMSPR1 2 (3,2); 3: BLIMSPR1 3 (-2,3); 4: BLIMSPR1 4 (-3,3); 5: BLIMSPR2 0 (-3,3); 6: BLIMSPR2 1 (-7,2); 7: BLIMSPR2 2 (-6,1); 8: BLIMSPR2 3 (1,0) |
| 13 (0x84fd0) | 0: FALCSPR 0 (0,0); 1: FALCSPR 1 (-5,0); 2: FALCSPR 2 (-6,-1); 3: FALCSPR 3 (-1,-1); 4: FALCSPR 4 (-1,-1); 5: FALCSPR 5 (-7,-1); 6: FALCSPR 6 (-13,-2); 7: FALCSPR 7 (-13,-2); 8: FALCSPR 8 (0,-2) |
| 14 (0x8456c) | 0: CHOPSPR1 0 (0,0); 1: CHOPSPR1 1 (0,0); 2: CHOPSPR1 2 (0,0); 3: CHOPSPR1 3 (1,-1); 4: CHOPSPR1 4 (0,-1); 5: CHOPSPR1 5 (-1,-1); 6: CHOPSPR1 6 (-3,-1); 7: CHOPSPR1 7 (-4,-1); 8: CHOPSPR1 8 (0,-1) |
| 15 (0x845d8) | 0: RMBKSPR 0 (0,0); 1: RMBKSPR 1 (-1,-1); 2: RMBKSPR 2 (-1,-1); 3: RMBKSPR 3 (1,-1); 4: RMBKSPR 4 (0,-2); 5: RMBKSPR 5 (-1,-1); 6: RMBKSPR 6 (-4,-1); 7: RMBKSPR 7 (-5,0); 8: RMBKSPR 8 (0,0) |
| 16 (0x84ef8) | 0: NOMTSPR 0 (0,0); 1: NOMTSPR 1 (6,1); 2: NOMTSPR 2 (4,1); 3: NOMTSPR 3 (0,0); 4: NOMTSPR 4 (0,0); 5: NOMTSPR 5 (0,0); 6: NOMTSPR 6 (-2,0); 7: NOMTSPR 7 (-3,0); 8: NOMTSPR 8 (0,-1) |
| 17 (0x850a8) | 0: TARGSPR1 0 (0,30); 1: TARGSPR1 1 (3,31); 2: TARGSPR1 2 (2,31); 3: TARGSPR1 3 (-2,31); 4: TARGSPR1 4 (1,30); 5: TARGSPR1 5 (3,31); 6: TARGSPR1 6 (-2,31); 7: TARGSPR1 7 (-5,31); 8: TARGSPR1 8 (1,31) |
| 18 (0x84644) | 0: YZBKSPR 0 (0,0); 1: YZBKSPR 1 (-6,0); 2: YZBKSPR 2 (-5,0); 3: YZBKSPR 3 (-2,-1); 4: YZBKSPR 4 (-1,-1); 5: YZBKSPR 5 (-4,0); 6: YZBKSPR 6 (-9,0); 7: YZBKSPR 7 (-11,1); 8: YZBKSPR 8 (0,1) |
| 19 (0x85114) | 0: MONSTSPR 0 (0,0); 1: MONSTSPR 1 (2,1); 2: MONSTSPR 2 (0,0); 3: MONSTSPR 3 (-3,0); 4: MONSTSPR 4 (-1,0); 5: MONSTSPR 5 (1,0); 6: MONSTSPR 6 (-2,0); 7: MONSTSPR 7 (-4,0); 8: MONSTSPR 8 (0,0) |
| 20 (0x85180) | 0: JITNSPR 0 (0,0); 1: JITNSPR 1 (6,0); 2: JITNSPR 2 (6,0); 3: JITNSPR 3 (2,0); 4: JITNSPR 4 (-1,0); 5: JITNSPR 5 (-1,0); 6: JITNSPR 6 (-1,1); 7: JITNSPR 7 (-1,2); 8: JITNSPR 8 (0,2) |
| 17 turret (0x85084) | 0..8: TARGSPR2 frame k (0,0) |

### 3.11 Object-record fields used by vehicles (offsets from the slot base 0x8fc20 + 0x7c*slot)

| off | size | meaning | written by |
|---|---|---|---|
| +0x00 | u32 | think = `enemy_vehicle_think` 0x17aa0 (tag spawners first run as their own think) | spawn_init, map_tag_spawn_actor |
| +0x04 | s16 | z (down-positive; ground floor 20). Spawn: floor + hover - 25; flyers -120/-140..-203/-220 | spawn_init, tag38/48, periodic, AI |
| +0x08, +0x0c | s32 | x, y world units | spawners, AI |
| +0x10, +0x12 | s16 | vx, vy | cleared by 0x174ec; AI |
| +0x14 | s16 | lane offset inside the cell (one-way: 0x100/0x170/0x90; two-way: 0) | 0x171f8 |
| +0x16 | s16 | draw size (vehicle_rec f3: 512/640; tag38 0x400) | spawn_init, tag38 |
| +0x20 | u8 | explosion frame counter 0..12 (state 3); tag 33 = 12 | tag33, 0x3df08 |
| +0x21 | u8 | explosion style 0..3 (state 3 dispatch) | AI/destroy code (§4) |
| +0x22 | u8 | flag tested ==1 at 0x17cca (§4) | cleared by 0x174ec |
| +0x24 | s16 | class = 3 (vehicle) | spawn_init |
| +0x26 | s16 | group record index = group*4 + variant (0..27) into 0x8ee40 | spawn_init |
| +0x28 | s16 | vehicle type 0..20 | spawn_init |
| +0x2a | s16 | draw heading used instead of +0x52 when state == 16 | AI (§4) |
| +0x2c, +0x2e | s16 | AI scratch | cleared by 0x174ec |
| +0x30 | s16 | muzzle-flash anim counter (&3 / &1 selects flash frame) | cleared by 0x174ec; AI |
| +0x34 | s16 | map-tag variant (from 0x85d64 table); type 17: turret heading (deg) | map_tag_spawn_actor; AI |
| +0x36, +0x38 | s16 | AI scratch | cleared by 0x174ec |
| +0x3a | s16 | fall speed in state 23; periodic flyer rand%2; tag48-v1 home cell x | 0x174ec, periodic, 0x1ac80 |
| +0x3c | s16 | periodic flyer = 200; explosion-sound marker 0x291; tag48-v1 home cell y | 0x174ec, periodic, 0x3df08 |
| +0x3e | s16 | collision half-size r (vehicle_rec f0); zeroed every frame in state 3 | spawn_init, 0x3dbdc |
| +0x42 | s16 | collision half-height (vehicle_rec f4) | spawn_init |
| +0x44 | u8 | AI scratch | cleared by 0x174ec |
| +0x46 | s16 | hp (group f0); <= 7 shows flames | spawn_init, weapons |
| +0x48 | s16 | state (2 road, 3 destroyed, 11, 14, 22 flyer, 23 falling, ...; §4) | spawners, AI |
| +0x4a | s16 | lane_dir: road direction being followed (deg, 0/90/180/270) | spawners, AI |
| +0x4c | s16 | current speed (periodic flyer starts at 64) | 0x174ec, AI |
| +0x4e | s16 | cruise / max speed = group speed + rand%8 (flyers 0 or 40+rand%32) | spawn_init, spawners |
| +0x50 | s16 | AI value copied to 0x93852 | cleared by 0x174ec |
| +0x52 | s16 | heading (deg), also the drawn heading | spawners, AI |
| +0x54 | s16 | target heading (deg) | spawners, AI |
| +0x56, +0x58 | s16 | AI (`player_hit_vehicle` writes +0x58 speed / +0x5a dir) | cleared by 0x174ec |
| +0x5c, +0x5e | s16 | group f4, f5 (weapon kind / fire parameter; §4/weapons) | spawn_init |
| +0x60, +0x62 | s16 | AI scratch | cleared by 0x174ec |
| +0x64 | s16 | attack mode: 3 burning (type 11), 4 firing forward, 5 firing backward (draw effects only here; §4) | 0x174ec, AI, periodic (5) |
| +0x66 | s8 | tint table index 0..7 (variant 3 -> 0, else 1..7; tag38 5, tag48 2, periodic 2/0) | spawn_init, spawners |
| +0x68 | s16 | mass (vehicle_rec f2) used by `player_hit_vehicle` | spawn_init |
| +0x6c | u32 | map cell pointer of the spawning tag (0 for ambient) | map_tag_spawn_actor, obj_despawn_release_cell |
| +0x70 | s16 | persist flag: skips the distance despawn; cleared when mission state 0x9390a == 0 | spawn_init (0), missions |
| +0x74, +0x78 | s32 | home x/y (tag48 variant 1 only) | 0x48cd4 |

Think-time copies (enemy_vehicle_think 0x17aa0 loads them, writes back at 0x18060..): state 0x9386c,
speed 0x93860, lane_dir (+0x4a) 0x93876, +0x50 -> 0x93852, +0x52 -> 0x93854, +0x54 -> 0x93872, +0x56 -> 0x93874,
x/y -> 0x93434/0x93438, x%512 -> 0x93858, y%512 -> 0x93856, cell x/y -> 0x93866/0x93862,
+0x64 -> 0x93868, type -> 0x9386a, +0x26 -> 0x93864; floor below -> dword 0x8e790 (and 0x8e794),
target z = floor + hover - 25 -> word 0x8e79a.

---------------------------------------------------------------------------------------------------
## 4. Vehicle AI: traffic and enemies (`enemy_vehicle_think` 0x17aa0)

Spawning, the ENEMY.ENC tables and drawing (0x18154 / 0x18cac) are in §3. Pedestrian behaviour is in §5.

**There is no separate traffic AI.** Every road vehicle runs `enemy_vehicle_think` (class `+0x24 = 3`),
whether it is ambient traffic, a tag-placed vehicle or a mission enemy. What sets them apart is:
- the start state;
- the vehicle type `+0x28` (0..20; sprite lists 0x86848, §3.7);
- the ENEMY.ENC group record index `+0x26`;
- the weapon types `+0x5c` / `+0x5e`;
- the per-frame attack sub-mode `+0x64`.

"Traffic" is a vehicle in state 2 whose weapons are 0, or that never meets an attack condition.

Conventions are the same as `driving_spec.md`:
- `s16`;
- `>>` is arithmetic;
- `/` truncates;
- world units are 512 per cell, z points down (ground floor z = 20);
- `fps_div[i]` = word table 0x8f9a0 = i·12/fps;
- `fps_mul[i]` = word table 0x8f790 = i·fps/12;
- `rand8()` = 0x41460 (table-driven byte 0..255).

**Vehicle headings are whole degrees 0..359** (not 1/16 degree). They use the same compass as the cab:
- 0 is +y and 90 is +x;
- a larger value turns left;
- motion is (sin h, cos h).

Code multiplies by 16 when it calls `sincos16`.

Vehicle types 0..20, their sprite files and ENEMY.ENC records are listed in §3.6 and §3.7.

The code special-cases these types:
- **11 (spinner) and 12 (blimp) are the flying types.** They skip road following, ground height, falling
  and sinking, and they use the flying AI in state 22.
- **17 (TARG)** has an independent turret (0x49c40).
- **1 (boss)** does not turn at 4-way junctions.
- **8 (cab)** and some others get special attack modes (see 0x467e0).
- The chopper (14) is **not** special-cased in the AI. It drives like a car at its type's hover height.

---------------------------------------------------------------------------------------------------
### 4.1 Working copies (globals) and per-frame order

The think works on globals. It copies them in at the start and back at the end.

| object field | global | meaning |
|---|---|---|
| +0x48 | word 0x9386c | `st` state (copied back) |
| +0x4c | word 0x93860 | `spd` current speed: integer, per-frame distance = `fps_div[spd]` (copied back) |
| +0x4a | word 0x93876 | `lane_dir`: the road direction being followed, 0/90/180/270 (copied back) |
| +0x50 | word 0x93852 | `tsign`: turn sign / rate code ±1, ±2, ±4, ±8, ±12, ±16, ±20 (copied back) |
| +0x52 | word 0x93854 | `hdg`: actual heading in degrees (copied back) |
| +0x54 | word 0x93872 | `thdg`: target heading in degrees (copied back) |
| +0x56 | word 0x93874 | `jphase`: junction phase 0 = undecided, 1 = turn chosen, 2 = done (copied back) |
| +8, +0xc | dword 0x93434 / 0x93438 | x, y (copied back) |
| – | word 0x93858 / 0x93856 | x % 512, y % 512 (C remainder) |
| – | word 0x93866 / 0x93862 | x / 512, y / 512 (cell) |
| +0x64 | word 0x93868 | `amode`: attack sub-mode (read-only copy; the code writes the object field directly) |
| +0x28 | word 0x9386a | `type`: vehicle type 0..20 (read-only) |
| +0x26 | word 0x93864 | `grp`: index into the group records 0x8ee40 (16 bytes each: hp, speed, accel, decel, wpn_front, wpn_rear, w6, w7) (read-only) |

Ghidra calls 0x9386a "behaviour" and reads `dword 0x93868 >> 16` as it. That value is the type.

```
enemy_vehicle_think(slot):                                         // 0x17aa0
  load globals (table above)
  map_lookup_actor_cell()        // 0x266e0: cur_block_id 0x937b0 = cell&0x7f, cur_road_type 0x937be = COLLDAT[block]
  special_lane_blocks()          // 0x1a374, below: sets kc_lanes 0x93842 and c0_lanes 0x8e798
  actor_rel_to_cab()              // 0x214c4, §4.2
  floor = floor_height_below(x, y, +4)             // 0x41484; stored in dword 0x8e790 and 0x8e794
  tz = s16(floor) + vtype[type].hover - 25         // word 0x8e79a; hover = word 0x936a8 + 10*type (ENEMY.ENC f1)
  if st∉{3,13} && type∉{11,12}: attack_mode_update()   // 0x4690c, §4.6
  if mission 0x9390a == 0 && +0x70: +0x70 = 0      // drop the mission-target flag
  if type∉{11,12} && st!=3 && byte+0x22 != 1 && st!=13 && tz - (+4) > 20:
       +0x4e = 0; st = 13; +0x34 = 0               // ground fell away by more than 20: fall
  if cur_road_type == 16 && st != 23 && type∉{11,12}: st = 23; +0x3a = 0     // sink
  if type == 17 && st != 3: targ_turret()          // 0x49c40, §4.10
  switch st:                                       // §4.3
    0: obj_despawn_release_cell()   2: drive_road() 0x18dfc     3: vehicle_state_destroyed() 0x3dbdc
    5: turning() 0x16450            6: junction_wait            8: knocked() 0x19a48
    9: dying() 0x4879c              11,14: +0x4e = 0 (parked)   13: falling() 0x1abc4
    16: rear_spin_attack() 0x22440  17: recover() 0x19ac8       19: backoff() 0x1a1c0
    22: flying() 0x48e8c            23: sinking() 0x1ac80       99: if +0x58 < 0xa00: vehicle_destroy()
    (1, 4, 7, 10, 12, 15, 18, 20, 21: nothing)
  if st != 3: collide_street_objects()          // 0x15658, §4.7
  if type∉{11,12} && st∉{13,23}:                 // vertical mode byte +0x22
       0: z_follow() 0x1a078   1: z_ballistic() 0x1a0d8   2: z_table() 0x1a014
  knock_spin_decay()                            // 0x15564
  velocity_and_walls()                          // 0x15130
  hit_reaction()                                // 0x482c8, §4.8
  x += s16 +0x10;  y += s16 +0x12               // per-frame velocity
  speed_controller()                            // 0x19010
  store globals back
  if --(+0x32) < 0: +0x32 = 0                   // weapon cooldown, frames
  vehicle_despawn_check()                       // 0x197a4
  if st != 3:
      vehicle_draw()                            // 0x18154 (§3.8)
      if +0x46 <= 7 || (type == 11 && +0x64 == 3): vehicle_draw_fire(2) // 0x18cac
```

The think runs once per frame from `obj_run_all`, in street-pool slot order (slots 10..29), after the
player (slot 0).

**Special lane blocks (0x1a374).**
- `kc_lanes` (0x93842) is 1 in KCITY (city 1) on blocks 57..65, 0x55, 0x56, 0x57, 0x72 and 0x73.
- `c0_lanes` (word 0x8e798) is 1 in CITY (city 0) on blocks 39..44.

These are one-way multi-lane E-W roads (§4.4.4).

---------------------------------------------------------------------------------------------------
### 4.2 Player relation (`actor_rel_to_cab` 0x214c4), computed every frame

```
v = xform_points_to_view(vehicle pos) about cam_pos, rotated by the PLAYER'S view angle (0x8ed28/2c)
lat = v.x / 32 ; dep = v.z / 32          // C division; words 0x93448 / 0x9344a
rel_fb 0x93826 = -1
if |lat| < 10:                           // within 320 units of the view axis
   if 0 <= dep < 64:      rel_fb = 0     // vehicle is AHEAD of the player, within 2048
   elif -64 < dep < 0:    rel_fb = 1     // vehicle is BEHIND the player
rel_lat 0x93878 = |lat| ; rel_dep word 0x9387a = |dep|      // 32-unit steps
qp = heading_quantize4(player heading word 0x8ec90); qe = heading_quantize4(hdg*16)
rel_dir 0x93834 = (qp == qe) ? 0 /*same way*/ : (qe == qp±180°) ? 1 /*head-on*/ : 2 /*crossing*/
0x9382e = quantize4(direction vehicle→player) != qe         // written, never read
```

0x9387a is the **low** word of the view-heading dword. The real view heading is the word 0x9387c,
which is not disturbed.

The vehicle-vs-vehicle tests in 0x15908 and 0x15b2c also go through `xform_points_to_view`. They are
centred on the vehicle itself but **rotated by the player's view angle**, not the vehicle's heading.
This is an original bug. Reproduce it: "ahead" really means "farther along the player's view
direction".

---------------------------------------------------------------------------------------------------
### 4.3 State machine

| st | name | handler | meaning / exit |
|---|---|---|---|
| 0 | free | `obj_despawn_release_cell` | release the slot |
| 1 | init | – | tag-spawn placeholder (the init function replaces the think) |
| 2 | drive | 0x18dfc | road following (§4.4). The ambient on-road spawner starts vehicles here. |
| 3 | destroyed | 0x3dbdc | explosion / wreck (§4.9). The tag-33 spawner (0x1788c) starts vehicles here: a pre-burnt wreck. |
| 5 | turning | 0x16450 | turn `hdg` toward `thdg`; then `lane_dir = hdg`, st = 2 |
| 6 | junction wait | inline | parked at a 4-way junction |
| 8 | knocked | 0x19a48 | waits until `+0x58 == 0 && (s8)+0x21 < 5`; then st = 17 (types 11/12: st = 22, `+0x64 = 4`) |
| 9 | dying | 0x4879c | out of control after a fatal gun hit (§4.8) |
| 11 | parked | – | target speed 0. The tag-35 spawner (0x17920) starts vehicles here. |
| 13 | falling | 0x1abc4 | dropped off a ledge |
| 14 | parked, armed | – | target speed 0, but still shoots (0x467e0 / 0x2259c / 0x22c20 accept st 14). The tag-34 spawner (0x177ac) starts vehicles here. |
| 16 | rear spin attack | 0x22440 | rear weapon type 2 |
| 17 | recover | 0x19ac8 | steer back toward the cell centre, then st = 2 |
| 19 | back off | 0x1a1c0 | after the player rams it |
| 22 | flying | 0x48e8c | types 11/12. The periodic spawner 0x48a40 and the tag-48 spawner 0x48cd4 start vehicles here. |
| 23 | sinking | 0x1ac80 | road type 16 (water) |
| 99 | stunned | inline | special weapon (§4.8): spins, explodes when `+0x58 < 0xa00` |

**State 6 (junction wait)**, at 0x17e94:

```
if spd <= 0 && (clock_seconds 0x937cc & 1):
    jphase = 1; pick4way(); st = 2; set_target_speed(group.speed)
```

`pick4way` is 0x16844: `r = rand8() % 3`; if r < 2, `thdg = J[3][lane_dir/90][r]`; with r = 2 it goes
straight.

**Target speed and controller.**

`set_target_speed(v)` is 0x19ea8:

```
if v < group.speed + 16:  +0x4e = v
else:                      +0x4e = (+0x70 ? word 0xa91d2 : group.speed)
```

`group.speed` is the word at `0x8ee42 + 16*grp`. `set_target_speed(1000)` therefore means "cruise".
0xa91d2 is a mission speed (GUESS).

`cruise_reset()` is 0x19f24: `+0x4e = group.speed; +0x64 = 0`.

`speed_controller` 0x19010 runs once per frame and is **not** fps-scaled:

```
t = +0x4e; a = word 0x8ee44+16*grp (accel); d = word 0x8ee46+16*grp (decel)
if t < 0:  if spd < t: spd = min(spd + a, t)   elif spd > t: spd = max(spd - 1, t)
else:      if spd < t: spd = min(spd + a, t)   elif spd > t: spd = max(spd - d, t)
```

---------------------------------------------------------------------------------------------------
### 4.4 Road following (`drive_road` 0x18dfc, state 2)

```
drive_road():
  if byte+0x22 == 1 (airborne) || +0x70 == 2 (mission roamer): return
  if jphase && cur_block_id != +0x2e: jphase = 0        // a new block id resets the junction phase
  +0x2e = cur_block_id                                   // (adjacent cells with the SAME block id do not reset)
  switch cur_road_type (jump table 0x18db8, index type-1; type 0 and >17 go to default):
   1,2 (straight):  jphase = 0; +0x2c = 0
        if kc_lanes: +0x4e = 40; lane_change_kc() 0x19834
                     if rel_fb==1 && rel_dir==0 && rel_lat<3: lane_dodge() 0x1a488
        if c0_lanes: lane_change_c0() 0x1998c
        look_ahead_vehicles()   0x15908  (§4.5)
        lane_keep(tol = fps_div[8], step = fps_div[6])   0x190cc
        straight_road_checks()  0x1a228
        horn()                  0x1a750
   3 (4-way):     if type == 1: break
                  if jphase == 0: junction4_decide() 0x16770
                  elif jphase == 1: junction_execute() 0x162b0
   4..7 (corner): if jphase == 0: corner_turn() 0x16678 (traffic_junction_turn2)
   8..11 (T):     if jphase == 0: tjunction_decide() 0x168a4
                  elif jphase == 1: junction_execute() 0x162b0
   12,14,17 (open area): open_area_drive() 0x1ab08
   13,15 (no road): thdg = dir_to_player(); tsign = turn_dir()*4     // no turning happens in state 2
   16, 0, >17:    vehicle_destroy() 0x48694
```

`dir_to_player()` is `atan2_deg(cam.x - x, y - cam.y) + 90`, the compass bearing from the vehicle to the
cab. It wraps to 0..359 in most callers; 0x18fbd does not wrap, so it can return up to 449.

`turn_dir()` is 0x16e90: `d = |hdg - thdg|`; it returns +1 when (thdg > hdg and d < 180) or
(thdg < hdg and d >= 180), and −1 otherwise.

`set_turn(t)` is 0x16ed8: `tsign = ((t - hdg) in [0,180) or < -179) ? +1 : -1`.

`begin_turn(t)` is 0x16260: `thdg = t; st = 5; set_turn(t)`.

#### 4.4.1 Lane keeping (`lane_keep(tol, step)` 0x190cc)

At fps 28: tol = 3 and step = 2 units per frame. `lx = x % 512` and `ly = y % 512` (C remainder).

```
if kc_lanes:   if +0x14 == 0: +0x14 = {256, 368, 144}[rand8()%3]      // table 0x88c50
elif c0_lanes: if +0x14 == 0: +0x14 = {368, 144}[rand8()&1]            // table 0x88c52
elif overtake_latch (word 0x84288) == 1: centre_line(tol, step)        // 0x19658
else: +0x14 = 0
// single-lane streets: centre line only, then return
if city==0 && block in 48..50 or 79..81: centre_line(); return
if city in {0,3} && block in {0x42,0x43,0x62}: centre_line(); return
if city==4 && block in 46..48: centre_line(); return
if +0x14 && road==1: x += (lx < +0x14-tol) ? step : (lx > +0x14+tol ? -step : 0); return
if +0x14 && road==2: same on y with ly; return
// normal right-hand lanes (lane line per direction):
lane_dir 0  : x -> 176 (0xb0)    lane_dir 90 : y -> 336 (0x150)
lane_dir 180: x -> 336           lane_dir 270: y -> 176
   (pos += step if below line-tol; pos -= step if above line+tol; strict compares)
```

`centre_line(tol, step)` (0x19658) applies the same rule toward 256, on x when `lane_dir` is 0 or 180
and on y when it is 90 or 270.

**Overtake latch quirk.** 0x84288 is set to 1 by `look_ahead_vehicles` (§4.5) and is **never cleared**,
not even on level start (it is initialised data). After the first time any vehicle catches up with a
slower one, every vehicle on a normal straight road runs `centre_line` and then the lane rule in the
same frame. The two pull against each other, so vehicles settle about tol from their lane line, on the
centre side.

#### 4.4.2 Junctions

The junction table J is at 0x88cd6: s16 `J[type-3][lane_dir/90][2]`, where −1 means no exit. Going
straight is implicit.

| road type | dir 0 | dir 90 | dir 180 | dir 270 |
|---|---|---|---|---|
| 3 4-way | 90, 270 | 0, 180 | 270, 90 | 180, 0 |
| 4 corner | −,− | −,− | 90,− | 0,− |
| 5 corner | −,− | 0,− | 270,− | −,− |
| 6 corner | 90,− | −,− | −,− | 180,− |
| 7 corner | 270,− | 180,− | −,− | −,− |
| 8 T | 270,− | 180, 0 | 270,− | −,− |
| 9 T | 270, 90 | 180,− | −,− | 180,− |
| 10 T | 90,− | −,− | 90,− | 180, 0 |
| 11 T | −,− | 0,− | 270, 90 | 0,− |

**Turn-position gate.** `in_turn_window(t, w = 164)` is 0x164f0. It is always true when kc_lanes or
c0_lanes is set. Otherwise:

| t | condition |
|---|---|
| 0 | `176-w < lx < 176+w` |
| 90 | `336-w < ly < 336+w` |
| 180 | `336-w < lx < 336+w` |
| 270 | `176-w < ly < 176+w` |
| −1 or other | false |

The vehicle turns once it has crossed into the band of the new lane's line. This makes right turns
early and left turns late (right-hand traffic).

```
junction4_decide 0x16770:   if +0x2c == 0:
     if rand8()%2 == 0: r = rand8()%3; if r<2: thdg = J[3][lane_dir/90][r];  jphase = 1
     else: +0x4e = 0; st = 6; +0x2c = 60                // stop and wait (at most once per visit)
tjunction_decide 0x168a4:   a,b = J[t][lane_dir/90]
     if a==-1 || b==-1: c = J[t][lane_dir/90][rand8()%2]; if c != -1: thdg = c   // else straight
     else:              thdg = J[t][lane_dir/90][rand8()%2]
     jphase = 1
junction_execute 0x162b0:   if thdg == lane_dir: jphase = 2                       // straight on
     elif in_turn_window(thdg,164): st = 5; set_turn(thdg); jphase = 2
corner_turn 0x16678:        a = J[t][lane_dir/90][0]
     if in_turn_window(a,164): st = 5; thdg = a; set_turn(a); jphase = 1
     // a == -1 (arriving from a closed side): nothing; the vehicle drives into the wall (§4.7)
```

0x165ec `traffic_junction_turn` is the same as `corner_turn`, but it also stores both options in
0x9385a/0x9385c. No code path reaches it from the AI.

0x16b85 is an unused "route toward target cell (+0x74/+0x78)" variant; nothing calls it.

#### 4.4.3 Turning (state 5, `turning` 0x16450)

```
if spd > 8: spd -= 4                                    // 0x190ac, brake in turns
if tsign == ±1: i = first k with spd < T[k].th; rate = T[k].r     // T at 0x8428c
else:           rate = 20                               // U-turns etc.
step = fps_div[rate] degrees this frame
tsign < 0: h = hdg - step; hdg = (h > thdg || h - thdg < -179) ? wrap(h) : thdg     // 0x16a50
tsign > 0: h = hdg + step; hdg = (h < thdg || h - thdg > 179)  ? wrap(h) : thdg     // 0x16aa8
if hdg == thdg: lane_dir = hdg; st = 2
```

Turn-rate table T (0x8428c), pairs {speed threshold, fps_div index}:

| spd below | 12 | 16 | 20 | 24 | 28 | 32 | 36 | 1000 |
|---|---|---|---|---|---|---|---|---|
| rate | 6 | 8 | 10 | 11 | 12 | 13 | 14 | 15 |

At fps 28, 6 → 2°/frame and 15 → 6°/frame. Rate 20 → 8°/frame.

`actor_turn_toward(sign)` (0x469b8) is used by recover, open areas and the flying, TARG and dying code:

```
for i in 0 .. fps_div[|sign|]-1:
    hdg = wrap(hdg ± 1)
    if hdg == thdg: lane_dir = heading_quantize4(hdg*16)/16; break
```

#### 4.4.4 Straight-road decisions (`straight_road_checks` 0x1a228)

```
if +0x70 == 2: return
if kc_lanes: d = (block in {0x39,0x3b,0x3d,0x3f,0x41,0x55,0x57,0x73}) ? 90 : 270   // 0x1a3f8, one-way
             if d != lane_dir: begin_turn(d); return
elif c0_lanes: d = (block in {0x27,0x29,0x2b,0x32}) ? 270 : 90                     // 0x1a44c
             if d != lane_dir: begin_turn(d); return
elif road==1 (N-S):
     if lane_dir == 270 || hdg == 90: begin_turn(rand8()&1 ? 180 : 0)              // wrong axis
     elif !road_ahead_ok(): u_turn()
elif road==2 (E-W):
     if lane_dir == 180 || hdg == 0: begin_turn(rand8()&1 ? 270 : 90)
     elif !road_ahead_ok(): u_turn()
```

`road_ahead_ok()` is 0x26854(1, 0xe0). It sets the vehicle velocity to `lane_dir`·fps_div[224]: about
96 units at fps 28. 0x15130 recomputes it later anyway. It then returns
`road_type_is_drivable(COLLDAT[block at (x+vx, y+vy)])`.

`u_turn()` is 0x16314. It sets st = 5 and `thdg = lane_dir + 180`. The turn sign is ±2, which turns at
rate 20:

| lane_dir | new thdg | tsign = +2 when |
|---|---|---|
| 180 | 0 | lx > 256 |
| 0 | 180 | lx ≤ 256 |
| 270 | 90 | ly ≤ 256 |
| 90 | 270 | ly > 256 |

Otherwise tsign = −2.

**Lane changes on the special multi-lane blocks.** Lanes are y = +0x14 ∈ {144, 256, 368}, all
E-W. They are only allowed when `lane_clear()` (0x15b2c) is true: no class-3 vehicle in street slots
0..9 (other than self, st ≠ 3) with |lat| < 128 and −96 < dep < 96. The test is in the player-rotated
frame (§4.2 quirk).

- `lane_change_kc` 0x19834: when within ±16 of the current lane y:
  - from 256: with chance 1/10, go to 368 or 144 (50/50);
  - otherwise: with chance 1/24, go to 256 (50%) or swap 144↔368.
- `lane_change_c0` 0x1998c: within ±16, chance 1/24, swap 144↔368.
- `lane_dodge` 0x1a488 (also from `hit_reaction` and `attack_dodge` 0x1a59c): within ±16, change
  lane at once (from 256 to 368 or 144, otherwise 50% to 256, otherwise swap).

#### 4.4.5 Open areas (road 12/14/17: `open_area_drive` 0x1ab08)

```
if hdg != thdg: actor_turn_toward(tsign)
if !road_ahead_ok(): thdg = hdg + 179 (wrap)
else:
   r = (byte +0x66 != 0) ? rand8() & 31 : 0      // +0x66 = tint (§3.3): untinted variant-3 vehicles always head for the player
   if r == 0: actor_set_goal(2); return                 // head for the player (0x46ae0)
   if r < 16: return
   thdg = rand8()                                 // random heading 0..255
tsign = turn_dir()*4
```

`actor_set_goal(m)` (0x46ae0) stores m in +0x72 and a goal point in +0x74 / +0x78:
- 0: a random cell inside the mission rectangle 0x93900..0x938f4 × 0x93902..0x938fa, +128;
- 1: the point (0x93490, 0x9348c);
- 2: cam_pos;
- 3: a point 768 units from the vehicle, at a random angle relative to the cab's heading.

It then sets `thdg = bearing to the goal` and `tsign = turn_dir()*8`, or ×20 when the object's class
is 4.

---------------------------------------------------------------------------------------------------
### 4.5 Car following (`look_ahead_vehicles` 0x15908)

```
for each street slot s (0..19), first match only, then return:
  o = slot; if o.+0x24 != 3 || o == self || o.st == 3: continue
  (lat, dep) = rotate(o.pos - self.pos) by PLAYER view angle; lat = |lat|
  if lat < 32 && 48 < dep < 512:
     if o.st in {8, 14, 17}:                              // blocked by a stopped/crashed vehicle
        if !kc_lanes && !c0_lanes && rand8()%4 == 0: u_turn()
        return
     if o.st != 2: return
     if self.+0x32 == 0: fire_front()                     // 0x227d8: shoots the car in front!
     if self.spd > o.spd: overtake_latch 0x84288 = 1      // see the lane-keeping quirk
     return
```

Vehicles never brake for each other. They only U-turn, fire, or set the latch. Physical contact is
handled by the collision in §4.7.

---------------------------------------------------------------------------------------------------
### 4.6 Reaction to the player: attack sub-modes (`attack_mode_update` 0x4690c on `+0x64`)

| +0x64 | handler | behaviour |
|---|---|---|
| 0 | 0x467e0 | **Assign.** Only in st 2 or 14. If +0x70 == 2 → 6. Otherwise, on road types 1, 2, 12, 14, 17, by type: 1 → `boss_check` 0x22c20; 2, 4, 14, 15, 18 → 2; 8 (cab) → 7; all others (0, 3, 5..7, 9..13, 16, 17, 19, 20) → 3. |
| 1 | 0x1a7dc | **Tail** (set by mission/spawn code). If behind the player going the same way: `x` is nudged ±8/frame toward cam.x + 100·sin(player hdg + 180)>>11 (only x, 0x1aa84). Target speed is `(word 0x9381c >> 3) − 6` if rel_dep < 15, `+12` if rel_dep > 40; otherwise, if rel_lat < 8, fire_front. If ahead in the same direction and rel_dep > 32, or behind head-on and rel_dep > 2 (and not on special blocks): U-turn when in lane (0x194ec, lane line ±16). |
| 2 | 0x1a8ec | **Ram / overtake.** If behind the player, same direction: cruise. If behind, head-on, rel_dep > 12: U-turn (when in lane). If ahead, head-on, 10 < rel_dep < 50: U-turn (in lane). If ahead, same direction: cruise; then if rel_dep < 65 it calls fire_rear when rel_lat < 3, and if rel_dep >= 65 it U-turns (in lane, not on special blocks). |
| 3 | 0x2259c | **Gunner.** Only if cooldown +0x32 == 0 and st ∈ {2, 14}. (Ahead & head-on) or (behind & same direction) with 6 ≤ rel_dep ≤ 24 and rel_lat ≤ 2: fire_front. Ahead & same direction with 3 ≤ rel_dep ≤ 18 and rel_lat < 4: fire_rear. |
| 4 | 0x22894 | **Front burst.** Each frame: `a = P[+0x30]` (table 0x85b60). 999 → `+0x64 = 0`, cooldown `+0x32 = fps_mul[120]`. 99 → skip. Otherwise fire 0x22b2c from the muzzle `M[type*2 + (+0x30 & 1)]` (16-byte records at 0x85b74: angle, dist, dz) at heading `a + hdg`. Then `+0x30++`. |
| 5 | 0x229cc | **Rear drop pattern.** Table 0x85c34 (stride 4): 999 → `+0x30 = 0`, `+0x64 = 0`, `+0x32 = fps_mul[{0x8f7a8 table}[rand%24]]`. 99 → skip. Otherwise 0x22b2c, 40 units behind at z−1, angle = player view heading + 180; `+0x34 = 1`. |
| 6 | 0x46e48 | **Mission roamer** (+0x70 == 2): turn toward `thdg`. Outside the mission rectangle → `actor_set_goal(1)`. Otherwise, with chance 1/32, `actor_set_goal(rand%3)`. If the goal is the player (+0x72 == 2), it is facing exactly at it, and the cooldown is 0: fire_front. |
| 7 | 0x46f28 | **Cab (type 8).** Behind & head-on with rel_dep > 2, or ahead & same direction with rel_dep > 32 (and not kc_lanes): U-turn when in lane (0x19a34). Behind & same direction: cruise. |

`boss_check` (0x22c20, type 1) sets `+0x30 = 0; +0x64 = 5` (rear drop) when +0x32 == 0 and one of these
holds:
- st 14 with rel_lat < 8 and rel_dep < 24;
- road 3 with rel_lat < 4 and rel_dep < 32;
- a straight road with rel_lat < 2, 3 < rel_dep < 32, ahead and same direction.

**Fire functions.** The weapons section specs them. The weapon type comes from `+0x5c` (front) /
`+0x5e` (rear) = group words 4/5.

| call | when | effect | cooldown +0x32 |
|---|---|---|---|
| `fire_front` 0x227d8 | wpn_front = 1 | `+0x64 = 4`, `+0x30 = 0` (burst 0x22894) | – |
| | wpn_front = 2 | 0x21968(0, 0x30): spawns `enemy_mine_think` 0x2161c, ahead, speed 0x30, z = 18, size 0x100; shooter +0x38 = 120 | fps_mul[80] |
| | wpn_front = 3 | 0x22258(0, 0): spawns 0x21ff0 (missile, speed 0x60, size 0x200, life +0x3a = 100), straight | fps_mul[80] |
| | wpn_front = 6 | 0x22258(0, 1): same, homing (speed 0x20, steers to the player) | fps_mul[80] |
| `fire_rear` 0x2265c (+0x32 must be 0) | wpn_rear = 1 | `+0x30 = 0`, `+0x64 = 5`, cruise_reset | – |
| | wpn_rear = 2 | only in st 2 on road 1/2: st = 16, `+0x2a = hdg`, `+0x2c = 0` | fps_mul[80] |
| | wpn_rear = 3 | 0x21968(180, 0x30) backwards, cruise_reset | fps_mul[80] |
| | wpn_rear = 4 | 0x22258(180, 0), cruise_reset | fps_mul[5] |
| | wpn_rear = 5 | 0x22fbc(1): street-pool object 0x22d3c (class 99, walking mine) behind, cruise_reset | fps_mul[80] |
| 0x22b2c | burst / drop | spawns think 0x4e370 in group 2, speed 0x40, size 0x80, +0x3a = fps_mul[18], sound 0 | – |

**State 16** (`rear_spin_attack` 0x22440):
- `+0x2a += 22` (the drawn body angle, wrapped);
- `+0x2c++`;
- at 8: 0x21d8c(180), which spawns `enemy_mine2_think` 0x21e90 at hdg+180±4, speed 48..55, z = 15;
- at 15: `+0x64 = 0`, `+0x4e = group.speed`, st = 2, `+0x32 = fps_mul[120]`.

Damage values for these projectiles come from the per-level table 0xa9160 (text_audio.md). The
projectile thinks read them.

**Horn** (0x1a750). The trigger:
- horn timer word 0x937da == 0;
- 0 < rel_dep < 5 and rel_lat < 2;
- (player speed word 0x9381c > 191 or spd > 15);
- (ahead & head-on) or (behind & same direction).

Effect: `sound_play(15)` (horn), then horn timer = fps_mul[8]. `player_think` counts the timer down.

---------------------------------------------------------------------------------------------------
### 4.7 Motion, knockback, walls and collisions

**Knockback and spin decay** (0x15564). The fields:
- `+0x58` = knock magnitude;
- `+0x5a` = knock direction in degrees;
- `+0x21` = s8 spin (degrees per frame).

```
if +0x58: +0x58 -= fps_div[128]; if < 0: +0x58 = 0; +0x21 = 0
if st != 3 && +0x21: hdg = wrap(hdg + (s8)+0x21); +0x21 -= 2; if < 0: +0x21 = 0
```

**Velocity and walls** (0x15130):

```
obj_set_velocity_polar(hdg*16, spd):  vx = (sin*fps_div[spd])>>11, vy = (cos*fps_div[spd])>>11   // spd<0: -fps_div[-spd]
if st == 3: return
(s,c) = sincos16(+0x5a*16); vx += (s*+0x58)>>18; vy += (c*+0x58)>>18     // knock: 0x1000 -> 32 units/frame
if vx||vy:
  m = atan2_deg(vy, vx)                         // motion direction
  probe = (x + (sin(m)*50>>11), y + (cos(m)*50>>11))
  sweep_ref_z = +4
  if collide_sweep_block_walls(probe, -vx, -vy):     // driving_spec §4.2
     vx = vy = 0
     x += wall_push_dx8 >> (type==11 ? 3 : 2);  y += wall_push_dy8 >> (same)   // /4: twice the real push
     if st∈{99,9,13} || type∈{11,12} || byte+0x22 == 1: vehicle_destroy(); return
     d = |m - wall_hit_angle| folded to 0..180
     if d < 45:                                  // head-on into the wall
        if spd > 32 || +0x58 > 0x1800: +0x46 -= 10
        +0x58 = spd<<5; +0x5a = hdg+180; +0x4e = +0x64 = +0x2a = 0; spd = 0; st = 8
     else:                                       // glancing: bounce off along the wall
        +0x5a = (m - wall_hit_angle < 0) ? wall_hit_angle - 90 - (90-d) : wall_hit_angle + 90 + (90-d)
        +0x58 = spd<<5; spd = 0; +0x64 = +0x4e = 0; st = 8; +0x46 -= 1
```

Then the think does `x += vx; y += vy`. The knock is (re)applied each frame, so the vehicle slides
while +0x58 decays by 1536/fps per frame. In state 8 the vehicle waits for it to reach 0.

**Recover** (state 8 → 17). `recover_setup` (0x19b6c) sets `+0x21 = 0` and then:

```
if road 13/15: thdg = +0x5a + 90; tsign = turn_dir()*16; +0x4e = 0
else:          thdg = bearing(x,y → cell centre) + 90 ; tsign = turn_dir()*16; +0x4e = 8; reverse_check()
```

The cell centre is computed as `((cell*2+1) & 0xff)*256`. The `&0xff` is an original quirk, wrong for
cells ≥ 128 on the wide maps.

`reverse_check` (0x19dac) calls `set_target_speed(-8)` (reverse) when the vehicle faces an edge it is
within 128 of:
- ly < 128 with 90 < hdg < 270;
- ly > 384 with hdg ≤ 90 or ≥ 270;
- lx < 128 with 0 < hdg < 180;
- lx > 384 with hdg ≤ 0 or ≥ 180.

`recover` (0x19ac8) runs in state 17:

```
if hdg == thdg:
    lane_dir = q4(hdg); +0x4e = 16
    if 76 < lx < 436 && 76 < ly < 436: st = 2; resume_route(); set_target_speed(1000)
else: actor_turn_toward(tsign)
```

`resume_route` (0x19ccc) depends on the road type:
- road 1: `begin_turn(90 < hdg < 270 ? 180 : 0)`;
- road 2: `begin_turn(0 < hdg < 180 ? 90 : 270)`;
- road 3/12/14/17: `junction4_decide`;
- 4..7: `corner_turn`;
- 8..11: `begin_turn(lane_dir)`;
- 13/15: aim at the player.

**Back off** (state 19, 0x1a1c0). When `+0x58 == 0 && +0x21 < 5 && spd == +0x4e`: with 50% chance
U-turn, then `set_target_speed(1000)`.

**Vertical** (`byte +0x22`; `tz` from §4.1):
- **Mode 0 (0x1a078):** unless st is 3 or 9, z moves 1 unit per frame toward tz.
- **Mode 1 (0x1a0d8), ballistic:** `z += +0x3c`. If z > tz: z = tz, mode 0. Otherwise, if not paused
  and +0x3c < 14: +0x3c += 2. When +0x3a == 1 it instead plays the table 0x8529a {2,1,0,−1,−1,−1,99}
  indexed by +0x3c.
- **Mode 2 (0x1a014):** table 0x8528a indexed by +0x3a. Its first entry is 99, so this mode is a
  no-op.

`set_vmode(slot, mode, v)` (0x19f64) only works if type ∉ {11,12} and the current mode is 0. It sets
the mode, then for mode 1 `+0x3c = v; +0x3a = 0`, and for mode 2 `+0x3a = 0`.

**Falling** (state 13, 0x1abc4):
- `+0x4e = 0`;
- if not paused, `+0x34 += 3` up to fps_div[32];
- `z += +0x34`;
- when `z >= floor-10`: vehicle_destroy, `z = floor-10`, `+0x21 = 3`.

**Sinking** (state 23, 0x1ac80):
- `+0x3a++` up to fps_mul[16];
- `z += +0x3a`;
- when `z > floor+20`: `obj_despawn_release_cell`.

**Street-object collisions** (`collide_street_objects` 0x15658). It walks the 20 street slots and uses
the first other object with `+0x48 ≠ 0` and `+0x3e ≠ 0` that passes `obj_overlap` (0x43d70):
closed-interval AABBs with half-sizes `+0x3e` in x and y and `+0x42` in z, centred on (+8, +0xc, +4).

| other class | effect |
|---|---|
| 0 pushable | If it is still: sound 0x10, `o.+0x4a = hdg*16`, `o.+0x46 -= 2`, `o.+0x4c = spd+8`, `spd -= 12`. If it is moving: `o.+0x46 = 0`, `self.+0x46 -= 5`. |
| 3 vehicle | `vehicle_vs_vehicle(self, o)` 0x15c34 |
| 4 pedestrian | Ped type (o.+0x28) 11 or 12 (riders): vehicle_destroy(self). Otherwise: scream 0x4aafd(o); `o.+0x28 = 2`, `o.+0x36 = 0`, `o.+0x48 = 3`, `o.+0x52 = hdg`, `o.+4 += 5`, `o.+0x4c = spd+24`; `spd = 0`. |
| 5 | `o.+0x20 = 0`, `o.+0x16 <<= 2`, `o.+0x48 = 3`, think = `explosion_think_release` 0x3db4c; `self.+0x46 -= 5`; `set_vmode(self, 1, -8)` (the car is thrown up) |
| 6, 10 | `o.+0x20 = 0`, `o.+0x48 = 3`, think = 0x3db4c; `self.+0x46 -= 5` |

**`vehicle_vs_vehicle(a = self, b)`** (0x15c34):

```
if b.type == 12 (blimp) || b.st == 13: vehicle_destroy(); b.st = 3; b.+0x20 = b.+0x44 = 0; b.+0x4e = b.+0x3e = 0; a.+0x21 = 3
if a.type == 12 || a.st == 13: vehicle_destroy(); a.+0x21 = 3
if a.type == 11 && b.type == 11:                       // two spinners
    vehicle_destroy(); a.+0x21 = 3
    if b.+0x64 == 3: b.st = 3; b.+0x20 = b.+0x44 = 0; b.+0x4e = b.+0x3e = 0; b.+0x21 = 3
    else b.+0x64 = 3
    return
if cool[a] < 3: return;  cool[a] = 0;  if cool[b] < 3: return;  cool[b] = 0
      // cool = word 0x93494[slot]; obj_hitflash_decay 0x14a30 counts every slot up to 4 each frame
if a.spd < 8 && b.spd < 8 && a.+0x58 < 0x400 && b.+0x58 < 0x400: return
ma = a.+0x68, mb = b.+0x68 (mass); (avx,avy) = a.+0x10/+0x12, (bvx,bvy) = b.+0x10/+0x12
cx = (ma*avx + (2*bvx - avx)*mb) / (ma+mb);  cy likewise          // new velocity of a
ox = avx + cx - bvx;  oy = avy + cy - bvy                         // new velocity of b
a.+0x5a = atan2_deg(cy, cx); a.+0x58 = min(0x1000, (int)(sqrt(cx²+cy²)*128))
b.+0x5a = atan2_deg(oy, ox); b.+0x58 = min(0x1000, (int)(sqrt(ox²+oy²)*128))     // x87, constant 0x8194c = 128.0
a.spd = 0; a.+0x4e = 0
if a.st == 9: vehicle_destroy()
elif a.st == 99: a.+0x46 = 0; a.+0x44 = 1
else: a.st = 8; if !a.+0x70: a.+0x46--; a.+0x64 = 0; a.+0x21 = (a.+0x58>>8) + rand8()%8
b.+0x4e = 0; b.spd = 0
if b.st == 9: mission_target_destroyed(b) 0x20f44; b.st = 3; b.+0x4e = b.+0x3e = 0; b.+0x21 = b.+0x20 = b.+0x44 = 0
elif b.st == 99: b.+0x46 = 0; b.+0x44 = 1
else: if !b.+0x70: b.+0x46--; b.st = 8; a.+0x64 = 0 (sic: writes a's field); b.+0x21 = (b.+0x58>>8) + rand8()%8
if a.+0x58 == 0: a.+0x58 = ((rand8()&7)+4)*128;   same for b
```

Two dead sincos16 calls compute the knock direction or heading (+0x5a, else +0x52) and are ignored.

**Player contact** is decided in `player_hit_vehicle` 0x14a6c (driving_spec §4.5). The vehicle side:

| case | vehicle effect |
|---|---|
| any momentum exchange | `+0x58 >>= 1` after the exchange |
| ahead, vehicle parked (spd 0) | `+0x64 = +0x4e = +0x2a = 0`; `+0x46 -= dmg`; st = 8; `+0x21 = player_speed>>3`; `+0x44 = 8` |
| ahead, same heading | `spd += 2` |
| ahead, head-on | `spd = +0x4e = 0`; `+0x44 = 8`; `+0x46 -= dmg`; st = 19 |
| ahead, other | `+0x44 = 8`; `+0x64 = +0x2a = +0x4e = 0`; `+0x46 -= dmg`; `+0x21 = player_speed>>3`; st = 8 |
| behind | `+0x4e = -12`; st = 19; `spd = 0` |
| side | `+0x4e = -12`; st = 19; `spd = 0` |

In all cases, dmg = min(player_speed>>6, 5) and `player_speed` is the word 0x9381c. State 19 reverses
at −12 until the controller reaches it, then 50% U-turns and cruises (see Back off above).

---------------------------------------------------------------------------------------------------
### 4.8 Weapon hits (`hit_reaction` 0x482c8) and death

`enemy_take_weapon_damage(slot, cat)` (0x2e1f8) does two things:
- `+0x44 = cat`;
- `+0x46 -= damage[cat-1][level]`, where damage is the word at `0x925b2 + 4*((cat-1)*5 + weapon_table[(cat-1)*4] - 1)`.

`cat` is the weapon category 1..6 (text_audio.md: roof gun, hood weapon, missile rack, mine rack,
rear/bumper, front MG; GUESS for the numbering). Other writers use 7 and 8. Collisions use 8, which
means "no special reaction".

`hit_reaction` runs every frame unless st is 0, 3 or 9:

```
special_weapon_area()                     // 0x1a5e8 (weapons section)
    if 0x93890 == 1 && pos in ±400 box of (0x93470,0x9346c): st = 99; spd = 0; +0x44 = 0;
         +0x21 = 48 + rand%32; +0x5a = dword 0x93884>>20 (GUESS: the shooter heading in degrees); +0x58 = 0x3000 + (rand%32)<<7; +0x4e = 0
    if 0x93894 == 1 && pos in ±512 box of (0x9344c,0x93450): vehicle_destroy()
if +0x46 > 0:  switch +0x44 (then +0x44 = 0):
    1,6 (guns):  if kc/c0 lanes: lane_dodge(); set_vmode(self,2) (no-op); if +0x46 ∈ {2,6}: attack_dodge2() 0x22500
    2,8: -
    3,5,other:   +0x4e = +0x2a = 0; +0x21 = 15; st = 8; +0x5a = hdg; +0x58 = spd; spd = 0      // spun by a missile
    4 (mine):    set_vmode(self, 1, -5); thdg = hdg; tsign = 0                                 // bounced up
    7:           vehicle_destroy()
else (killed): +0x46 = 0; k = +0x44; +0x44 = 0
    k == 4: vehicle_destroy(); +0x21 = 1; +0x3a = -4          // blown up into the air (falling wreck)
    k ∈ {1,6} && spd > 15: st = 9; +0x2e = rand%5
         0: +0x21 = 40; +0x4e = 0; +0x58 = spd; +0x5a = hdg; spd = 0; debris×5 (0x3e074)
         1: +0x3c = 30
         2: thdg = hdg+45; tsign = turn_dir()*8; +0x3c = 30
         3: as 0, plus thdg = hdg+45, tsign = turn_dir()*8, +0x3c = 30
         4: debris×5; 0x1edb8 (GUESS: burning driver ped)
    otherwise: vehicle_destroy()
```

`attack_dodge2` (0x22500) runs when the cooldown is 0, st ≠ 11, the player is directly behind
(1 < rel_dep < 21, rel_lat < 4, ahead & same direction) and the vehicle has a rear weapon. With
chance 5/6 it calls fire_rear; otherwise (or with no rear weapon) it U-turns when in lane (0x19a34).

**Dying** (state 9, 0x4879c, on `+0x2e`):

| +0x2e | behaviour |
|---|---|
| 0, 3 | destroy when `+0x58 < 21` |
| 1 | spin the heading and the target by ±3 per frame (sign by slot parity, 0x489dc); destroy when `+0x3c--` < 1 |
| 2 | actor_turn_toward(tsign); destroy when the +0x3c countdown ends |
| 4 | `z++`; destroy when z was > 3 (at once for ground vehicles) |

**`vehicle_destroy()`** (0x48694, self):

```
mission_target_destroyed(self)  // 0x20f44: if +0x70: mission kills 0x9390c-- (min 0); +0x70 = 0
vehicle_draw(); debris×5 (0x3e074 -> 5 × particle 0x3e094 at the vehicle, random dir, up-speed 4..23)
st = 3; sound_play_at_distance(self) (0x4aa8b, explo1/explo2 by distance)
+0x4e = 0; +0x20 = 0; +0x44 = 0
if type∉{11,12} && z >= floor + hover - 25 - 10:     // on the ground
     driver_bails() 0x1eb64; +0x21 = 0               // wreck variant 0
else +0x21 = 3                                        // in the air: plain explosion
```

`driver_bails` (0x1eb64) runs with chance 1/4 if type ≠ 2. It allocates a street slot as a ped:
- think `ped_think`, class 4, hp 1, size 0x180, ped type 2, st 5, `+0x3e = 0`;
- z = vehicle z − 10, position = the vehicle's;
- `+0x34 = -fps_div[8]`;
- speed 16..19;
- heading = player heading + 180.

§5.11 covers it from there.

**No money or score is awarded for vehicle kills.** The only bookkeeping is the mission kill counter
0x9390c.

---------------------------------------------------------------------------------------------------
### 4.9 Destroyed (state 3, `vehicle_state_destroyed` 0x3dbdc), with `+0x3e = 0` (no more collisions)

Variant `+0x21`, frame counter byte `+0x20`, starting at 0. "Sound once" means: when the frame is 0
and `+0x3c ≠ 0x291`, set `+0x3c = 0x291` and call `sound_play_at_distance`.

| +0x21 | handler | behaviour |
|---|---|---|
| 0 (on ground) | 0x3df08 | Sound once. Frames 0..1 draw the vehicle (0x18154); from frame 2 the burnt wreck (0x3dfe4) is drawn. The EXPLO.SPR (word 0x933d0) frame `+0x20` is drawn at size `+0x16 + 0x100`, and the frame advances. At frame 12 only the wreck is drawn from then on. It persists until despawn. `spd = +0x58 = 0`. |
| 1 (airborne) | 0x3dd54 | `z += +0x3a`; the vehicle is drawn; `hdg += fps_div[8]`; `+0x3a++` (not when paused). When `+0x3a ≥ 0`: debris×5, `+0x20 = 0`, `+0x16 *= 2`, think = `explosion_think_release` 0x3db4c. |
| 2 | 0x3de3c | Sound once. Draw explo frame `+0x20` at size `+0x16`; frame++; despawn at 11. `spd` is set to an undefined register value (sic). |
| 3 (air burst) | 0x3dca4 | Sound once. Draw sprite word 0x9335c frame `+0x20 + 12` at size 0x400; frame++. After frame 11: `obj_despawn_release_cell`. `spd = +0x58 = 0`. |

**Despawn** (`vehicle_despawn_check` 0x197a4) applies only when `+0x70 == 0`. Mission vehicles are never
culled.

```
dcx = cam.x>>9 - x>>9 ; dcy = cam.y>>9 - y>>9
if st == 3: keep while |dcx| <= 3 && |dcy| <= 3        // wrecks: 4 cells
else:       keep while |dcx| <= 5 && |dcy| <= 5
otherwise obj_despawn_release_cell()   // 0x19e58: clear flag80 of +0x6c cell, think = street_slot_idle
```

`obj_far_from_player` 0x2569c (> 5 cells) is not used by vehicles.

---------------------------------------------------------------------------------------------------
### 4.10 Special vehicles

**TARG (type 17) turret** (0x49c40, every frame unless st 3). The turret heading is in +0x34 and the
turret target in +0x36. The body heading `hdg` and `thdg` are saved and restored around it.
1. If rel_lat < 20 and rel_dep < 20: the turret target = bearing to the player; turn ±8 (turn_toward).
   When aligned and +0x32 == 0: `targ_fire` 0x49e58, then `+0x32 = fps_mul[50]`.
   - `targ_fire` spawns 0x21ff0 (shell, speed 0x60, size 0x200, life 100, z−2), heading = the turret.
   - It also spawns an `explosion_think` muzzle flash with `+0x21 = 99`, size 0x200.
2. With chance 1/32 per frame: the turret target = rand8(), turn sign ±8.

**Flying (types 11 spinner, 12 blimp; state 22, 0x48e8c).**

In cities 2 and 3 it dispatches on `+0x64` (`amode`):

| amode | handler | behaviour |
|---|---|---|
| 0 | 0x48ef4 | **Patrol.** `+0x34` phase. **0:** if rel_lat < 40 and rel_dep < 40 → 1. Otherwise (unpaused) `+0x38 = (+0x38+1) % 16`, `hdg = thdg = D[+0x38]` (table 0x8b4f6 = {0, 25, 45, 75, 90, 115, 135, 165, 180, 205, 225, 255, 270, 295, 325, 345}). **1:** leave → 0 if both rel > 56. Otherwise aim at the player, tsign = turn_dir·12; when within 15° → 2. **2:** when the cooldown is 0: `fly_fire` 0x4969c (spawns `enemy_plasma_think` 0x49778, size 0x180, at the vehicle's heading), `+0x32 = fps_mul[8]`, `+0x34 = 0`, `+0x38 = hdg/16`. |
| 1 | 0x4947c | **Climb and approach.** Uses `fly_height(t)` 0x49100 (z moves 2 per frame toward t). It switches again on the amode copy 0x93868, which is always 1 here, so only the middle branch runs: height −10; when rel < 32 → amode 0. Dead branches: `amode` 0: height −80; when the vehicle's cell equals `(+0x3a, +0x3c)` (jphase 0) or the goal +0x74/+0x78 cell → amode 2, `+0x4e = 0`. `amode` 2: height −10; when stopped: `+0x4e = 12`, amode 0, and a road heading (road 1: 180/0; otherwise 270/90, by jphase, which it toggles). |
| 2 | 0x49158 | **Circle.** The first time rel < 48: sound 10. `+0x3c--`; while ≥ 0, `hdg = thdg = hdg+1`; at −1, amode = 3 + (`+0x3a ≠ 0`). |
| 3 | 0x493d4 | **Crash dive.** `+0x4e` decays; z += 12 per frame; at `floor(0x8e794) − 20`: destroy, `+0x21 = 3`, `+0x16 *= 2`. |
| 4 | 0x49228 | **Fly away.** `+0x4e` decays; z −= 8 per frame; free the slot when z < −400. |
| 5 | 0x49290 | **Attack.** Goal = the player (actor_set_goal(2) 0x46ae0); turn ±4; sound 10 once. When z > −100, cooldown is 0 and rel < 32: `fly_fire`, `+0x32 = fps_mul[8]`. `+0x3c--` → amode 4 at < 0. |

0x24be4(−70) at the start of attack mode 5 moves z one unit toward −70 on animation ticks (word 0x93934 == 0).

Nothing sets amode 1 or 2 in the shipped game (the writers of +0x64 are listed in §8.1), so the climb and the
circle only run from a loaded save; the circle's crash (amode 3) is otherwise reached only from the spinner
collision below, and in practice not at all.

In other cities it runs `fly_bob` (0x49968):
- `z += B[+0x34]`, where B is the table 0x8b516 = {1,0,1,1,0,−1,1,0,−1,−1,−1,0,1,0,1,1,−1,−1,0,−1, 99}; `+0x34++` (unpaused); at 99 it restarts.
- When city ≠ 4 and unpaused: `if hdg != 0: hdg -= 360`. This is an original quirk: the heading goes
  negative and eventually overflows. A port can treat it as a no-op modulo 360.
- City 4 (wharf): when rel < 32 it aims at the player (±4). When the cooldown is 0 it fires 0x49af4
  (`enemy_plasma_shot_think` 0x21a38 toward the player + 75..106°, speed 4..35, z+32) and sets
  `+0x32 = fps_mul[5]`.

Flying vehicles ignore road following, the falling/sinking checks and the attack sub-mode assignment
(type 11/12 tests above). Walls destroy them on contact (0x15130).

**Blimp vs anything.** In `vehicle_vs_vehicle`, touching a blimp (type 12) or a vehicle in state 13
destroys **both** vehicles. Two spinners destroy each other over two hits: the one whose think runs first is
destroyed and sets the other's amode 3; the other's think then still overlaps the wreck (whose +0x3e is cleared
only by its next state-3 frame) and is destroyed too, in the same frame.

---------------------------------------------------------------------------------------------------
### 4.11 Object-record fields used by vehicles

| off | size | meaning | written by |
|---|---|---|---|
| +0 | 4 | think = 0x17aa0 | spawn; despawn → `street_slot_idle` |
| +4 | 2 | z (down-positive; centre of the sprite) | vertical modes, falling, sinking, flying |
| +8 / +0xc | 4 | x / y world | think (pos += v), lane keeping |
| +0x10 / +0x12 | 2 | per-frame velocity vx / vy (heading·speed + knock) | 0x15130, 0x26854 |
| +0x16 | 2 | sprite size (0x200 / 0x280 from the type record f3) | spawn; ×2 on some explosions |
| +0x20 | 1 | explosion frame counter | wreck_update |
| +0x21 | s8 | spin: degrees per frame added to the heading, −2 per frame; in st 3 the explosion variant | collisions, hits, destroy |
| +0x22 | 1 | vertical mode 0 ground / 1 ballistic / 2 table | set_vmode, z functions |
| +0x24 | 2 | class = 3 | spawn |
| +0x26 | 2 | group record index (`0x8ee40 + 16*grp`) | spawn |
| +0x28 | 2 | vehicle type 0..20 | spawn |
| +0x2a | 2 | body draw angle in st 16 (spin attack), else 0 | 0x22440, hits |
| +0x2c | 2 | junction-stop latch (60) / spin-attack counter | 0x16770, 0x22440 |
| +0x2e | 2 | last block id (junction phase reset); dying sub-mode in st 9 | drive_road, hit_reaction |
| +0x30 | 2 | fire-pattern step | 0x22894 / 0x229cc |
| +0x32 | 2 | weapon cooldown (frames, −1 per frame) | fire functions |
| +0x14 | 2 | lane line on the one-way multi-lane blocks (144/256/368; set at spawn by 0x171f8 or lazily by lane_keep); 0 = normal right-hand lanes | 0x171f8, lane_keep, lane changes |
| +0x34 | 2 | tag variant; fall speed (st 13); turret heading (type 17); patrol phase (flying); 1 after a rear drop | various |
| +0x36 | 2 | turret target (type 17); patrol index (flying) | |
| +0x38 | 2 | +0x38 = 120 when firing type 2 (GUESS: muzzle flash); patrol step (flying) | |
| +0x3a | 2 | vertical table index / fall speed (st 23 and airborne wreck) | |
| +0x3c | 2 | ballistic z velocity; death countdown (st 9); flying timer; 0x291 = "explosion sound played" in st 3 | |
| +0x3e | 2 | collision half-size xy (0 = no collisions) | spawn (type f0); 0 when destroyed |
| +0x42 | 2 | collision half-height z | spawn (type f4) |
| +0x44 | 1 | last hit category (weapon cat 1..6, 7, 8) | weapons, player_hit_vehicle |
| +0x46 | 2 | hp | spawn (group hp), damage |
| +0x48 | 2 | state (§4.3) | |
| +0x4a | 2 | lane_dir (degrees) | |
| +0x4c | 2 | speed | |
| +0x4e | 2 | target speed (signed) | |
| +0x50 | 2 | turn sign / rate | |
| +0x52 | 2 | heading (degrees) | |
| +0x54 | 2 | target heading (degrees) | |
| +0x56 | 2 | junction phase | |
| +0x58 | 2 | knock magnitude (≤ 0x1000 from collisions; 0x3000+ from the stun weapon) | |
| +0x5a | 2 | knock direction (degrees) | |
| +0x5c | 2 | front weapon type (group w4) | spawn |
| +0x5e | 2 | rear weapon type (group w5) | |
| +0x64 | 2 | attack sub-mode (§4.6) | |
| +0x66 | 1 | tint table index (§3.3); also tested by open_area_drive (0 = always head for the player) | spawn |
| +0x68 | 2 | mass (type f2) | spawn |
| +0x6c | 4 | spawning map-cell pointer (cleared on despawn) | spawner |
| +0x70 | 2 | mission flag: 0 normal, 1 mission target (counted, never despawned), 2 mission roamer | mission code |
| +0x72 | 2 | goal mode of set_goal | 0x46ae0 |
| +0x74 / +0x78 | 4 | goal point x / y | 0x46ae0 |

---------------------------------------------------------------------------------------------------
## 5. Pedestrians (object class 4)

Scope: every object whose think is `ped_think` 0x1b3ec, the spawners that create them, the
death/run-over chain, and the two "special ped" sprite sets. All addresses are absolute.
Field offsets are object-record offsets (record = 0x8fc20 + 0x7c*slot). Angles are in **whole
degrees** inside ped code (0..359, 0 = +y, 90 = +x, the game's compass convention) unless marked
1/16 deg. "Units" are world units (512 per cell). "fps" is `fps_measure` (word 0x937d0; 28 in the
port). `T[i]` = `fps_mul_table[i]` 0x8f790 = i*fps/12 (>=1), `D[i]` = `fps_div_table[i]` 0x8f9a0 =
i*12/fps (>=1 for i>0). At fps 28: T[1]=2, T[3]=7, T[7]=16, T[8]=18, T[14]=32, T[20]=46, T[30]=70,
T[48]=112, T[100]=233; D[1]..D[4]=1 (D[1] and D[2] are 0 by the formula but forced to 1), D[6]=2, D[8]=3,
D[15]=6, D[32]=13.

Divider flag: word 0x93934 is 0 on roughly one frame in T[1] (it is reloaded from 0x8f792 = T[1]
by player_think, driving_spec §0). "per divider tick" below means "on frames where word 0x93934 == 0".

`rand8()` 0x41460: see §0 and Appendix A. `x % n` on rand8 results is C `%` of a non-negative value.

### 5.1 Ped record fields

`ped_init(slot, type)` 0x1eea8 (the 0x1eec6 in the task list is an instruction inside it):

```
think       = ped_think (0x1b3ec)
+0x24 class = 4                      (pedestrian; player_collide_objects dispatches to player_hit_ped)
+0x28 type  = type                   (ped behaviour 1..15, see 5.3)
+0x48 state = 1
+0x3e radius= 10    +0x42 height = 10    (collision half-sizes, driving_spec §4.5)
+0x46 hp    = 1
+0x4c speed = 0     +0x4e cruise speed = 0
+0x04 z     = 0                      (feet on a z=20 floor: sprite is centred on z)
+0x16 size  = 0x180 (384)            (actor_draw scale: 1 texel = size/512 = 0.75 units)
+0x2a walk phase = 0   byte +0x21 walk-phase timer = 0
+0x32 = 0   +0x58 turn timer = 0   +0x5a pending turn = 0   +0x5c special = 0   +0x70 mission ped = 0
NOT initialised (keep previous occupant's value; quirk): +0x34, +0x36, +0x38, +0x50, +0x52,
  +0x54, +0x56, byte +0x20, byte +0x44, byte +0x66 (tint), +0x6c (spawn cell ptr).
```
Port recommendation: zero these in ped_init except where a spawner sets them, and use tint -1
(the original shows whatever tint/heading the slot's previous vehicle left, GUESS-level effect).

Position +8/+0xc (s32 units), z word +4 (down-positive, 20 = ground floor, ped standing = 0).
Velocity words +0x10/+0x12 are written by `obj_move_polar` every frame.

### 5.2 `ped_think(slot)` 0x1b3ec — per-frame driver

Ped code works on globals copied from the record and writes them back at the end:

| global (word) | from/to field | meaning |
|---|---|---|
| 0x93434 / 0x93438 (s32) | +8 / +0xc | x, y |
| 0x9386c | +0x48 | state |
| 0x9386a | +0x28 | type |
| 0x93852 | +0x50 | turn rate for steering (5.6) |
| 0x93854 | +0x52 | heading (deg) — the working heading |
| 0x93876 | +0x52 in, **written to +0x4a** | heading at the start of this frame |
| 0x93872 | +0x54 | desired heading for steering |
| 0x93874 | +0x56 | type-7 "same block" lock |
| 0x93860 | +0x4c | speed |
| 0x93858 / 0x93856 | — | x mod 512 / y mod 512 (C `%`, signed) |
| 0x93866 / 0x93862 | — | x / 512, y / 512 (cell) |

```
ped_think(slot):
  if ped_should_despawn():  obj_despawn_release_cell(); return          // 0x1c9dc, 5.9
  if word 0x9390a (mission state) == 0 && +0x70: +0x70 = 0
  load globals (table above)
  map_lookup_actor_cell()       // 0x266e0: cur_block_id 0x937b0 = map[ped cell]&0x7f,
                                //  cur_road_type 0x937be = COLLDAT[block]  (overwrites the player's copies!)
  ped_pavement_bounds()         // 0x201e8, 5.4
  actor_rel_to_cab()              // 0x214c4, 5.5
  ped_check_death()             // 0x1f670, 5.10 (types other than 1, 2, 11)
  if +0x58: if --(+0x58) <= 0: ped_undo_turn()      // 0x200c4
  ped_kerb_check()              // 0x1ffa4, 5.4
  ped_area_blast_check()        // 0x20164: if type not 1/2 and word 0x93894 == 1 and
                                //   point_in_rect(x,y, word 0x9344c-512, 1024, word 0x93450-512, 1024):
                                //   hp = 0, cause(byte +0x44) = 2   (blast object 0x29cc8 sets these; GUESS which weapon)
  ground = get_ground_height(x, y, z)   -> s32 0x8e794
  if type not in {14, 11, 6} && ground - z > 30:     // walked off a ledge
      type = 14; +0x34 = 0; ped_scream(slot)          // 0x4aafd
  if cur_road_type == 16 && state != 15: state = 23; +0x3a = 0
      // quirk: sets STATE 23 (probably meant type 15 "sink"); for type 8 state 23 = keep walking
      // straight, no AI; type 15 is never assigned anywhere.
  switch type (table 0x1b390, 15 entries): see 5.3
  write globals back (x, y, state, type, +0x50, +0x4a<-0x93876, +0x52, +0x54, +0x56, speed)
  obj_move_polar(heading*16, speed)     // 0x2d67c
```

`obj_move_polar(a16, s)`: `sincos16(a16,&sn,&cs); t = (s>=0) ? D[s] : -D[-s];
vx(+0x10) = (sn*t)>>11; vy(+0x12) = (cs*t)>>11; x += vx; y += vy`. So ped speed s = 12*s
units per game-second, quantised by the integer D[] table (speed 4 -> 1 unit/frame, 6 -> 2 at fps 28).

### 5.3 Ped types (`+0x28`) and handlers (jump table 0x1b390)

| type | handler | who creates it | what it is |
|---|---|---|---|
| 1 | 0x1f548 `ped_corpse` | tags 31/32; every death chain ends here | corpse lying on the road; state 2 still (PEDx3:28), state 3 twitching (PEDx3:26/27) |
| 2 | by state, table 0x1b3cc (5.10) | death / run over / ejected passenger / thrown-out driver | dying body |
| 3 | 0x1caec `ped_manhole_thrower` | tag 41 | pops up near cell centre, throws shots, laughs (GUESS: manhole) |
| 4 | 0x1c910 `ped_stander` | tag 43; ambient (1/3) | standing bystander, one of 10 poses, tinted |
| 5 | 0x1d588 `ped_gunman` | tag 36 | stands, periodically fires two-shot bursts at the cab |
| 6 | 0x1cf9c `ped_faller` | generators tags 37/40, missions | jumps/falls from a height, lands, becomes a walker (type 8) |
| 7 | 0x1c25c `ped_pavement_walker` | ambient (1/3; never in city 2), missions | walks along the pavement, occasionally crosses the street |
| 8 | 0x1b7ec `ped_walker` | tags 42/45; ambient (1/3, 2/3 in city 2); type 6/13 after landing | the main street walker: wanders, dodges, throws, shoots |
| 9 | 0x1ef70 `ped_lurker_thrower` | tag 44 | stands until the cab is close, throws one object |
| 10 | state 2 0x1f918 / state 3 0x1fa7c | tags 60-63 (fare spots) | fare waiting/hailing for the taxi |
| 11 | 0x13614 `ped_hover_boss` | mission set-up 0x13460 | HOVRSET (zones 2,4) / SLUMLORD (zone 3) mission boss (5.12) |
| 12 | 0x203b8 | missions | bomber pose, explodes after +0x2c frames |
| 13 | 0x206b8 | missions | "getting up" sequence, then walker |
| 14 | 0x20830 | ped_think (fell off a ledge) | falls, dies on landing |
| 15 | 0x2096c | never set (see 5.2 quirk) | sinks through the floor and despawns |

### 5.4 Pavement geometry (`ped_pavement_bounds` 0x201e8, `ped_kerb_check` 0x1ffa4)

Recomputed every frame from the ped's own block id (cur_block_id):

| global (word) | normal blocks | "wide" blocks 67-68, 73-77, 82-85 | meaning |
|---|---|---|---|
| P_lo 0x9383e | 96 | 144 | low-side pavement line (x for N-S roads, y for E-W) |
| P_hi 0x93828 | 416 | 368 | high-side pavement line |
| K_lo 0x93832 | 112 | 160 | low kerb |
| K_hi 0x9384e | 400 | 352 | high kerb |
| 0x93836 | 0 | 1 | wide flag (not used by ped code) |

Coordinates are cell-local (x mod 512, y mod 512). A straight N-S road (COLLDAT 1) runs along y;
its pavements are the x lines P_lo/P_hi. E-W (2): same with y.

Pending diagonal turn (`+0x5a`) and its undo:
```
ped_undo_turn() 0x200c4:  heading = wrap360(heading - +0x5a); +0x5a = 0; +0x58 = rand8()%20 + 60
ped_kerb_check() 0x1ffa4:   (only if +0x5a != 0)
  ys = (h==90||h==270) ? 0 : (90<h && h<270) ? -1 : +1      // sign of y motion
  xs = (h==0||h==180)  ? 0 : (h<180) ? +1 : -1               // sign of x motion
  road==0:  ped_undo_turn()
  road==1:  if (xmod >= K_hi-4 && xs==1) || (xmod <= K_lo+4 && xs==-1): ped_undo_turn()
  road==2:  same with ymod, ys
  road>=3:  ped_undo_turn()
```

### 5.5 Relation to the cab (`actor_rel_to_cab` 0x214c4, `ped_in_view` 0x2034c)

```
(vx, vz) = xform_points_to_view(ped x,y)       // camera space, same transform as actor_draw; vz = depth
ax = trunc(vx/32); az = trunc(vz/32)           // signed divide toward 0
side 0x93826 = -1
if |ax| < 10:  if 0 <= az < 64: side = 0 (ahead)   elif -64 < az < 0: side = 1 (behind)
rel_x 0x93878 = |ax|;  rel_z 0x9387a = |az|    // NOTE: 0x9387a is labelled view_heading in names_core;
                                                // here it is a ped temp (the real view heading is word 0x9387c)
hc = heading_quantize4(word 0x8ec90 /*cab heading 1/16*/); hp = heading_quantize4(heading*16)
dir_rel 0x93834 = (hc == hp) ? 0 : (wrap(hc+0xb40) == hp) ? 1 : 2     // 0 same dir, 1 opposite, 2 crossing
B = bearing ped->cab (deg) = atan2_deg(cam.x-x, y-cam.y) + 90 (wrapped)
toward 0x9382e = (heading_quantize4(B*16) != hp)     // 0 = walking toward the cab (quantised)
ped_in_view(): vx,vz as above (unscaled): visible = (-139 <= vx <= 139 && 9 <= vz <= 599)
```
heading_quantize4 (0x25cd0, 1/16 deg in and out): 0x2d0..0x870 -> 0x5a0, 0x870..0xd70 -> 0xb40,
0xd70..0x13b0 -> 0x10e0, else 0 (boundaries inclusive as tested in order: 0x870..0xd70 first).

### 5.6 Steering helpers (used by city 2 walkers, mission peds, the boss)

```
actor_turn_toward(rate) 0x469b8:          // rate = +0x50 (0x93852)
  dir = sign(rate); n = D[|rate|]
  repeat up to n times: heading = wrap360(heading + dir); if heading == desired(0x93872): break-and:
      0x93876 = heading_quantize4(heading*16) >> 4 ; return
actor_set_goal(mode) 0x46ae0: word +0x72 = mode
  0: random point inside the mission rectangle (cells 0x93900..0x938f6 in y, 0x93902..0x938fc in x),
     cell*512 + 128 + rand (GUESS exact distribution)
  1: mission target (s32 0x93490, 0x9348c)
  2: the cab (cam_pos)
  3: flee: point 0x300 units from the ped in direction
     q4(cab heading) + (slot odd ? 0x500 : 0x1040) + (rand8()%20)*16   (1/16 deg)
  desired 0x93872 = bearing(ped -> target) ;  turn rate 0x93852 = sub_16e90() * 20 (class 4)
  +0x74/+0x78 = target x/y
ped_outside_area() 0x46dac: 1 unless 0x93902 < cellx < word 0x938fc && 0x93900 < celly < word 0x938f6
```
0x16e90 is the vehicle code's turn-direction helper (§4.4).

### 5.7 Drawing (all ped types)

Every handler queues itself with `drawlist_add_ex(flags, partlist, x, y, z=+4, size=+0x16,
tint=byte +0x66)` (0x4138c). flags = 0x80 | nparts (1, or 2 where noted) | 0x40 if mirrored.
`partlist` points at 8-byte part records `{u32 &set_ptr, u8 frame, s8 dx, s8 dy, u8 0}` (renderer
spec §7.3: each part is drawn centred at the projected point + (dx,dy)*scale/256).

Sprite sets (per-zone list 0x86924 -> `level_load_actors`):

| set ptr | zones 0,1,5 | zones 2,4 | zone 3 | frames |
|---|---|---|---|---|
| P1 0x933ac | PEDH1 | PEDK1 | PEDL1 | 34 |
| P2 0x933b0 | PEDH2 | PEDK2 | PEDL2 | 31 |
| P3 0x933b4 | PEDH3 | PEDK3 | PEDL3 | 32 |
| H4 0x933b8 | PEDH4 | PEDH4 | PEDH4 | 10 |
| SP 0x933bc | — | HOVRSET | SLUMLORD | 3 |

Part-pointer tables (each entry -> one part record; notation set:frame(dx,dy)):

| table | used by | entries |
|---|---|---|
| 0x85778 | type 8 walk (16) | P1:0(0,0) P1:1(2,-1) P1:2(2,-2) P1:3(2,-1) P1:4(3,-1) P1:5(0,-1) P1:6(1,-2) P1:7(1,-2) P1:8(-3,-3) P1:9(-1,-4) P1:10(1,-3) P1:11(2,-3) P1:12(5,-3) P1:13(2,-3) P1:14(2,-3) P1:15(1,-3) |
| 0x857b8 | type 7 walk (16) | P2:16(1,-1) P2:17(1,-2) P2:18(1,-3) P2:19(1,-3) P2:20(-1,-2) P2:21(0,-2) P2:22(0,-3) P2:23(-1,-4) P2:24(-2,-4) P2:25(-2,-4) P2:26(-1,-4) P2:27(0,-4) P2:28(3,-3) P2:29(3,-3) P2:30(4,-4) P3:0(2,-4) |
| 0x85678 | type 4 poses [0..9]; type 8 st5 [0] | P1:31(1,-3) P1:32(3,-3) P2:0(0,-4) P2:3(1,-6) P2:8(1,-4) P2:9(1,-3) P2:12(1,-5) P2:13(1,-5) P3:5(2,-3) P3:8(-3,-2) |
| 0x85728 | type 8 st4, type 12 | P1:30(1,1) |
| 0x85638 | type 10 fare [pose+wave] | P1:25(-2,-9) P1:26(1,-8) P2:1(0,-7) P2:2(1,-6) P2:4(0,-9) P2:5(-1,-8) P2:10(1,-5) P2:11(3,-6) P2:14(2,-9) P2:15(3,-6) P3:1(3,-5) P3:2(3,-9) P3:3(0,-6) P3:4(1,-9) P3:10(-3,-6) P3:11(-1,-6) |
| 0x856b8 | type 3 [0..7] | P3:17(-1,24) P3:18(-1,17) P3:19(0,10) P3:20(1,9) P3:21(-2,10) P3:22(-3,5) P3:23(-4,4) P3:20(1,9) |
| 0x856e4 | type 5 / type 8 st2 [0..2] | P1:16(1,-3) P1:16(1,-3) P1:17(0,-3) |
| 0x8573c | type 9 / thrower [0..2] | P1:31(1,-3) P1:27(3,0) P1:28(5,-9) |
| 0x85768 | type 6 [0..3] | P1:22(0,-7) P1:23(1,-3) P1:24(1,13) P1:29(2,1) |
| 0x856a4 | flying body [0..1] | P3:6(0,-7) P3:7(-1,-4) |
| 0x856ac | corpse still | P3:28(0,25) |
| 0x856b0 | corpse twitch [0..1] | P3:26(0,21) P3:27(0,22) |
| 0x8572c | thrown/spinning [0..3] | P1:18(2,-3) P1:19(1,5) P1:20(0,9) P1:21(2,11) |
| 0x85748 | knocked down [0..5] | P1:18(2,-3) P1:19(1,5) P1:20(0,9) P1:21(2,11) P2:1(0,-7) P2:25(-2,-4) |
| 0x85760 | death twitch [0..1] | P3:24(-2,-1) P3:25(-3,-1) |
| 0x85714 | run under [0..4] | P3:12(-1,-11) P3:13(1,-17) P3:14(0,-8) P3:15(-3,8) P3:16(-3,20) |
| 0x856f0 | collapse [0..8] | H4:0(-7,-5) H4:1(-8,-4) H4:2(-8,-3) H4:3(-8,1) H4:4(-9,4) H4:5(-9,9) H4:6(-10,14) H4:7(-9,19) H4:8(-5,25) |
| 0x856d8 | type 13 [0..2] | P3:18(-1,17) P3:19(0,10) P1:24(1,13) |
| 0x841a8 | type 11 [byte +0x20] | SP:0 SP:1 SP:2 (dx=dy=0) |

When a table entry is drawn with nparts = 2, the second part is the next 8-byte record in memory
(0x856b8[7] -> P3:20 then P3:21; 0x856e4[1] -> P1:16 then P1:17).

**8-direction walk view** (`ped_draw_walk` 0x1c0dc for type 8 with h = working heading; type 7
does the same inline with h = +0x52):
```
a   = atan2_deg(cam.x - x, cam.y - y)          // NB arguments as in the code: (y:=dx, x:=dy)
v   = (a + h + 0x119) mod 360 ; view = v / 45  // = (h - bearing(ped->cab) + 11) mod 360 / 45
if --byte(+0x21) <= 0:                          // walk-phase timer
    byte(+0x21) = T[3]  (type 7: T[7], or T[14] when speed == 1; type 7 does not animate in state 3)
    +0x2a = (+0x2a + 1) & 3                     // phase 0..3
idx  = word 0x857f8[view*4 + phase]
flags = (phase >= 2) ? 0xc1 : 0x81              // phases 2,3 mirrored
drawlist_add_ex(flags, TABLE[idx], ...)         // TABLE = 0x85778 (type 8) / 0x857b8 (type 7)
```
View/phase index table 0x857f8 (rows = view 0..7, cols = phase 0..3):
`[0,8,0,8] [1,9,7,15] [2,10,6,14] [3,11,5,13] [4,12,4,12] [5,13,3,11] [6,14,2,10] [7,15,1,9]`.
View 0 = walking toward the camera, 4 = away. Mirrored phases use the opposite view, which swaps
the legs.

### 5.8 Spawning

**Ambient** (`spawn_ambient_peds` 0x25828; spawn_dispatch phase 3 = once every 5 frames when
spawning is allowed, see §2.1):
```
pos = cam_pos; map_lookup_cell(pos)
if road_walk_cells(h0 = word 0x93846 /*q4(view heading)/16, set by spawn_pick_probe_cell*/,
             steps = rand8()%2 + 4) == -1: return                     // 0x25a3c
for i in 10..19:                                    // second half of street_pool_slots 0x930f8
    s = street_pool_slots[i]
    if s.+0x48 != 0: continue
    map_lookup_cell(spawn pos)
    if TRIGDAT[cur_block_id] (word 0x8e8b0[]) < 2: continue          // TRIGDAT bit 1 = ped spawn (0x258d1)
    s.+0x3e = 0; s.x = spawn.x & ~0x1ff; s.y = spawn.y & ~0x1ff     // cell origin
    s.+0x48 = 1
    c = rand8() % 3; if city(word 0x9391a) == 2 && c == 1: c = 2
    think(s) = c==0 ? 0x1e430 (type 4) : c==1 ? 0x1e1a8 (type 7) : 0x1e020 (type 8)
    return                                         // at most one ped per call
```
(The cell test is repeated for every free slot but never changes, so it is one attempt per call.)
NOTE for maps.md: TRIGDAT bit 1 (values 2, 3) gates **pedestrians** (0x258d1 is this test), not traffic.

`road_walk_cells(h, n)` 0x25a3c — walks n cells from the cab along the road graph, starting at the
quantised view heading; junction table J = 0x88cd6 (`J[type-3][h/90] = {opt0, opt1}`, -1 = none):
```
p = cam_pos
for i in 0..n-1:
  map_lookup_cell(p); r = cur_road_type; q = h/90
  switch r:
    0:          if i > 3: return -1
    1:          if h==90||h==270: h = (rand8()%2) ? 180 : 0
    2:          if h==180||h==0:  h = (rand8()&1) ? 270 : 90
    3:          k = rand8()%3; if k<2: h = J[0][q][k]
    4..7:       h = J[r-3][q][0]                       // may be -1 -> treated as q=0 below (quirk)
    8..11:      k = rand8()%2; o = J[r-3][q]
                if o[0] != -1 && o[1] != -1: h = o[k]  elif k == 0: h = o[0]
    12..15, 17: if i >= 3: k = rand8()%3; if k<2: h = J[0][q][k]
    16, >17:    return -1
  p += step[h/90]   // 0x86164: q0 (0,+512) q1 (+512,0) q2 (0,-512) q3 (-512,0)   (C division: -1/90 = 0)
spawn pos (0x9330c, 0x93308) = p; return 0
```

Ambient think functions (run next time the slot is processed; position = cell origin):

| fn | type | placement / init |
|---|---|---|
| 0x1e430 (also tag 43) | 4 | x += rand8()+128, y += rand8()+128; pose +0x34 = rand8()%10; tint byte +0x66 = rand8()%6 - 1 (-1..4) |
| 0x1e1a8 | 7 | map_lookup_cell(pos); ped_init(7); +0x50 = 0; byte +0x20 = 0; speed = cruise = 3; `ped_place_on_pavement` 0x1e210 |
| 0x1e020 (tags 42, 45) | 8 | map_lookup_cell(pos); ped_init(8); byte +0x20 = 0; then 0x1e068: heading = q4(cab heading)/16 + 50 + rand8() (wrapped once at 360); +0x50 = 15; +0x4a = +0x54 = heading; x += rand8()+128; y += rand8()+128; speed +0x4c = rand8()%4 + 6; cruise +0x4e = rand8()%4 + 6 |

`ped_place_on_pavement(slot)` 0x1e210 (also fare peds):
```
ped_pavement_bounds(); dirbit = rand8()%2; sidebit = rand8()%2     // in this order
road (cur_road_type of the cell, from map_lookup_cell):
  1: y += rand8()*2;  x += sidebit ? P_lo : P_hi;  heading = dirbit ? 180 : 0
  2: x += rand8()*2;  y += sidebit ? P_hi : P_lo;  heading = dirbit ? 90 : 270
  else: heading +0x52 = rand8() (0..255 deg, quirk); +0x54 = +0x4a = 0; x += 256; y += 256
(for roads 1/2: +0x52 = +0x54 = +0x4a = heading)
```

**Map-tag spawners** (`map_tag_spawn_actor` sets think, +0x6c = cell ptr, +0x24 = -1,
x/y = cell origin, +0x34 = variant, +0x48 = 1; the think below runs on the next pass):

| tag | fn | result |
|---|---|---|
| 31 (v0), 32 (v1) | 0x1df04 | type 1 corpse; state = (v==0) ? 3 (twitching) : 2 (still); x,y += rand8()+128; byte +0x20 = 0; +0x32 = T[100] |
| 36 | 0x1e4c0 | type 5 gunman; x,y += rand8()+128; +0x36 = 0; tint -1; +0x34 = 30 |
| 37 | 0x1d474 -> think 0x1d318 | **jumper generator** (not a ped): map_lookup_actor_cell; 0x4d184(slot) (§6 helper `molotov_thrower_place`, sets +0x4a etc.); +0x34 = 30; +0x3e = 0; z = -60 |
| 40 | 0x1d2b0 -> think 0x1d1bc | **dropper generator**: x,y += 256; +0x34 = 0; z = -100; +0x3e = 0 |
| 41 | 0x1df98 | type 3; x,y += rand8()%64 + 224 (224..287); +0x34 = T[20]; +0x3e = 0 |
| 42 / 45 | 0x1e020 | type 8 (variant ignored) |
| 43 | 0x1e430 | type 4 |
| 44 | 0x1e6a4 | type 9; x,y += rand8()+128; +0x34 = +0x36 = +0x38 = 0 |
| 60..63 | 0x1e62c | fare: **if word 0x938dc != 0**: ped_init(10); state = 2; ped_place_on_pavement; +0x36 = +0x38 = 0; +0x34 = (rand8()%8)*2. If 0x938dc == 0 nothing happens and the slot keeps think 0x1e62c and polls again next frame (no despawn test: the slot is held while fares are off). 0x938dc is set by level_start / load_missil_script and cleared by the fare screen (GUESS: "fares available"). |

Generators (they stay in their street slot, think = generator, despawn when > 5 cells away via 0x1c9dc):
```
dropper 0x1d1bc (tag 40):
  if ped_should_despawn(): release; return
  if +0x34 >= 0: +0x34--; return                 // every 31 frames
  s = street_pool_alloc(0,20); if s == -1: return
  ped_init(s,6); s.state = 1; s.x,y,z = gen.x,y,z (z = -100); s.+0x50 = 15; s.speed = 0
  s.+0x3e = 10; s.+0x4e = (rand8()&3) + 6; gen.+0x34 = 30
  // quirk: s.+0x34 (type-6 state-1 wait) is not set -> stale value of the slot
jumper 0x1d318 (tag 37):
  actor_rel_to_cab(); despawn test as above
  if +0x34 >= 0: +0x34--; return
  if rel_x <= 16 || rel_z <= 16:                 // NB "or": within 512 units on either camera axis
    s = street_pool_alloc(0,20); if -1: return
    ped_init(s,6); s.state = 2 (already falling); s.x,y,z = gen (z = -60)
    s.speed = (rand8()&1) + 6; s.+0x4e = (rand8()&3) + 4; s.+0x3e = 10
    s.+0x36 (vz) = (rand8()&3) - 9                // -9..-6: jumps up first
    s.+0x4a = s.+0x52 = s.+0x54 = gen.+0x4a
    gen.+0x34 = (rand8()&15) + 15
```
Other creators: `passenger_eject` 0x1e720, vehicle destroyed 0x1eb64 / 0x1edb8, city-object
knock-out 0x1eca0 (5.11); mission set-up 0x13460 (type 11), 0x209e8/0x20d14/0x20f98/0x211dc
(mission objects 0x20ac8/0x20dd4/0x2106c/0x212b0 that spawn type 7/6 peds; 0x20640/0x2053c type 13
is unreferenced). Unused: 0x1e540 (spawns a group of 3 type-5 gunmen with 0x25700 offsets).

Caps: peds only ever occupy street-pool slots. Ambient peds use pool indices 10..19 (max 10),
tag spawns and street_pool_alloc(0,20) users take any of the 20.

### 5.9 Despawn

`ped_should_despawn` 0x1c9dc: returns 0 if type == 11 or +0x70 != 0; else 1 when
`|cam.x>>9 - x>>9| > 5 || |cam.y>>9 - y>>9| > 5` (Chebyshev > 5 cells). Then
`obj_despawn_release_cell` (clears map flag 0x80 of +0x6c so the tag can fire again, +0x6c = 0,
think = street_slot_idle which clears +0x48). Types 4/7/8 additionally despawn on cells whose
road type is 0 or 16 (and >17) through their road logic (5.13/5.14).

### 5.10 Death and run-over

**`ped_check_death` 0x1f670** (types other than 1, 2, 11; every frame):
```
if hp(+0x46) > 0: byte +0x44 = 0; return
if +0x70: mission_count(word 0x9390c) = max(0, count-1); +0x70 = 0
speed = 0; ped_scream(slot)
switch cause = byte +0x44:            // cause = weapon id from enemy_take_weapon_damage 0x2e1f8,
                                      // 2 = area blast, 100 = ram 0x2e30a, 7 from 0x23fe1 (weapons spec)
  2:        state = (type==3) ? 6 : 4;  +0x32 = 0
  3, 100:   state = 6; +0x32 = 0
  4:        state = 7; speed = 2; vz(+0x34) = -12
  default:  if type 3 or 4: state = 6, +0x32 = 0   else: state = 8, speed = 24
if +0x5c: state = 6; +0x32 = 0
byte +0x44 = 0; +0x3e = 0 (no more collisions); type = 2; +0x36 = 0
```
`ped_scream(slot)` 0x4aafd: `dx = (cam.x - x)>>5, dy = (cam.y - y)>>5;
sound_play2(rand8()%3 + 1 /*aargh1..3*/, dx*dx + dy*dy)` (distance-attenuated).

**`player_hit_ped(slot)` 0x1dcd4** (from player_collide_objects; the first overlapping street
object only, driving_spec §4.5; speed = word 0x9381c, 8.8 integer part):
```
if type == 11: if hp > 0: player_hit_knockback(slot); return
if type == 1 || type == 2: return
if +0x70: mission_count = max(0, count-1); +0x70 = 0
ped_scream(slot); player_bump_start(0)
+0x36 = 0; heading(+0x52) = cab heading/16 (word 0x8ec90 >> 4); +0x3e = 0
if +0x5c || type in {3, 10, 4}:
    state = 2; speed(+0x4c) = speed_cab >> 3            // dragged under the cab
elif speed_cab > 180:
    state = 2; speed = (speed_cab < 0) ? -1 : 0
else if (rand8() & 1) == 0:
    state = 3; speed = (speed_cab >> 3) + 32; 3 x windscreen_splat_spawn(1, -1, 0)
else:
    state = 7; vz(+0x34) = -T[3 + (rand8()&1)]; speed = (speed_cab >> 3) + 16 + rand8()%8
    3 x windscreen_splat_spawn(1, -1, 0)
word 0x9381c >>= 1     // only the derived word; speed_fx 0x93418 is untouched, so the cab does not slow
type = 2
```
No money, score or penalty is applied anywhere in ped code; the only bookkeeping is the mission
counter 0x9390c for mission peds (+0x70).

**Type 2 states** (dispatch table 0x1b3cc indexed by state-2; frames advance once per frame unless
noted; "corpse(s)" = become type 1 state s with z = 0 (unless noted), speed 0, byte +0x20 = 0,
+0x32 = T[100]):

| state | fn | behaviour |
|---|---|---|
| 2 run under | 0x1d854 | seq 0x858e8 `[0,0,1,2,3,4]` into 0x85714 (drawn at z+4); each frame 2 x windscreen_splat_spawn(1,-1,0) and speed = (speed_cab>>3)+12 (carried along at the cab heading); end -> despawn |
| 3 thrown, spinning | 0x1da4c | frame = step<2 ? step : 2+((step&2)>>1) into 0x8572c; step++; speed -= 2; if speed < 11: z = 12 else z += 0x8593c[step&7] (`[2,3,4,-4,-3,-2,0,0]`); if speed < 5 && z > 0: corpse(2) with +0x3e = 0; wall sweep (below) -> state 6 |
| 4 knocked down | 0x1d934 | seq 0x858f8 (dword stride) `[1,2,-1,-2]x4` : v<0 -> mirrored, frame 0x85760[abs(v)-1]; speed 0; end -> corpse(3) (twitching) |
| 5, 7 ballistic | 0x1e7e0 | per divider tick: if vz < 17: vz++; z += vz each frame; frame 0x856a4[vz >= 0]; if z < ground: wall sweep -> on hit: x,y += wall_push_dx8/dy8 >> 1, speed 0, state 6, +0x36 = 0, +0x32 = 0; else (landed): z = ground (word 0x8e794), corpse(2) **with z = ground**, speed 0 |
| 6 collapse | 0x1d794 | seq 0x858d4 `[0..8]` into 0x856f0 (PEDH4 crumple), step every T[1]+1 frames (+0x32 timer); end -> despawn |
| 8 knocked over | 0x1d6c4 | seq 0x858c4 `[0,0,0,1,1,2,3]` into 0x85748; end -> corpse(2), z = 0 |
| 9 sliding | 0x1e9e8 | frame 0x856a4[0]; wall sweep of the last move -> state 6 (+mission counter as 1f670) |

Wall sweep = `collide_sweep_block_walls(x, y, dx, dy, heading*16, speed)` (0x435c4, driving_spec
§4.2) over the ped's last step (state 5/7: from (x,y) back by (vx,vy); states 3/9: from the stored
record position to the working position); z is stored in word 0x938ee first (probe height, GUESS).

**Type 1 corpse** 0x1f548: `+0x3e = 0; speed = 0; if --(+0x32) < 1: if ++z > 14: despawn` (the body
sinks 1 unit per frame for 15 frames after T[100] frames, ~8.3 game-seconds); state 2 draws
0x856ac, state 3 toggles byte +0x20 every frame and draws 0x856b0[byte +0x20].

### 5.11 Peds created by other systems

| creator | init |
|---|---|
| `passenger_eject` 0x1e720 (E key) | street_pool_alloc(0,20); ped_init(2); state 5; +0x3e = 0; hp 0; z = cam.z - 16; x,y = cam; vz = -7; heading = word 0x9388c >> 4 (fire/look direction); byte +0x44 = 0; speed = (speed_cab>>3) + 56 |
| vehicle destroyed 0x48694 -> 0x1eb64 | only for vehicle types other than 11/12 that are low enough (z test against the ENEMY.ENC hover field, §3.6); then 1 in 4 (rand8()%4 == 0) unless the vehicle behaviour word is 2: think ped_think, class 4, hp 1, size 0x180, type 2, state 5, +0x3e = 0, z = vehicle z - 10, x,y = vehicle, vz = -D[8], byte +0x44 = 0, speed = (rand8()&3) + 16, heading = cab heading + 180 (deg, wrapped) |
| 0x4e430 (city object hit; §6.3) -> 0x1eca0 | same but z = obj z - 8, hp 0, vz = -T[7], speed = (speed_cab>>3) + 40, ped_scream |
| 0x4851e (vehicle code) -> 0x1edb8 | type 8 state 6 at the cab position, hp 1, z 0, +0x2c = 30, speed 4, heading cab+180: walks 30 frames then dies (type 2 state 4) (GUESS: burning driver) |

### 5.12 Special peds HOVRSET / SLUMLORD (type 11)

Spawned only by mission set-up 0x13460 (`mission_setup_dispatch`, mission state -> 5, hud ticker
11, label 10): street_pool_alloc; class 4, type 11, state 1, x,y = mission target (0x93490,
0x9348c), z = -16, hp = word 0x9314c, size 0x200, radius 24 (+0x3e = 0x18), height 32, +0x68 = 50
(mass, used by player_hit_knockback), +0x3a = 1, +0x34 = 60, +0x36 = 0, +0x38 = -6, +0x60 = 1000,
tint 0. Slot stored in word 0x93912. It never despawns by distance and cannot be run over
(player_hit_ped -> `player_hit_knockback` 0x142c8 while hp > 0).

Drawn every frame as `0x841a8[byte +0x20]` (SP frames 0..2: HOVRSET in zones 2/4, SLUMLORD in
zone 3) plus a ground shadow `drawlist_add(8 /*frame*/, SHAD8DK 0x8f5dc, x, y, z=20, size 0x100)`.
Behaviour (summary, GUESS-level detail; it is a mission boss): vertical motion toward target
height +0x60 with rate +0x62 (`0x14274(target, rate)`), bobbing in state 1, steering toward a
target from ped_pick_target, states 1..8 picked by 0x13d6c / random choice in state 3
(rand%4: 0-1 chase the cab, 2 = 0x13f9c swoop, 3 = bob), state 4 = `0x141c0` fires
`0x22b2c(x, y, z, bearing-to-cab)` every 8 frames (+0x2a cooldown), in city 3 state 1 also fires
`0x22258(0,1)` with cooldown T[48]; leaving the mission area (0x46dac) -> state 6. hp <= 0 ->
state 99: after 2 frames becomes `explosion_think_release` with size*4 and clears 0x9390c.
Mission state 0 -> state 8: rises 4 units/frame and despawns above z = -200.

### 5.13 Type 8 `ped_walker` 0x1b7ec (states 1..6; other states only draw)

```
state 1 (walk):
  if +0x70 == 0:
     if city == 2:   if heading != desired: actor_turn_toward(+0x50)
                     if ped_in_view(): actor_set_goal(3); speed = +0x4e = 6       // flee in the park
     else:           ped_road_walk()                                               // 0x1bdb0 below
  else:              // mission ped
     if heading != desired: actor_turn_toward(+0x50)
     if ped_in_view(): actor_set_goal(3); speed = +0x4e = 6
     if ped_outside_area(): actor_set_goal(0)
  if +0x32 > 0: +0x32--
  elif 2 <= rel_z < 16 && rel_x < 6:                 // close in front of/behind the cab
     if side == 0 && dir_rel == 1:                    // ahead, walking toward the cab
         r = rand8() & 7
         if r == 0: state = 3 (throw); speed = 0; +0x34 = 0; +0x32 = T[60 + rand8()%60]; draw; return
         if r == 1: state = 2 (shoot); speed = 0; +0x36 = 0; +0x32 = T[60 + rand8()%60]; draw; return
     elif +0x70 == 0 && side == 0 && dir_rel == 0:    // ahead, same direction as the cab
         ped_dodge(); draw; return                    // 0x1fdb8
     elif side == 1 && dir_rel == 1:                  // behind the cab
         +0x32 = T[120 + rand8()%60]; speed = 0; +0x36 = 0; state = 2 (shoot); draw; return
  draw (5.7)
state 2 (shoot): state = 3; ped_gunman_fire_seq() /*0x1d588 state-3 path*/; if state != 1: state = 2; return
                 (when the sequence ends 0x1d588 sets state 1, speed = +0x4e, +0x34 = T[30]) ; draw walk
state 3 (throw): ped_throw_seq() 0x1f040; return
state 4 / 5 (pause): if ped_in_view(): actor_set_goal(3) (sets desired heading only)
                 draw 0x85728[0] (state 4) / 0x85678[0] (state 5)
                 +0x4e = 0; speed = 0; if --(+0x2c) < 1: state 1; speed = +0x4e = 6; draw walk
                 (state 4 is only reachable from outside; state 5 follows a throw)
state 6 (doomed walker, 0x1edb8): if --(+0x2c) < 1: state 4, type 2 (death twitch), mission counter
                 as in 1f670, +0x36 = 0, byte +0x20 = 0 ; draw walk
```
`ped_road_walk` 0x1bdb0 (type 8 outside the park):
```
if speed == 0: speed = 4
if !road_type_is_drivable(block at (x,y) + D[32]-step along the frame-start heading):  // 0x26854
    heading = wrap360(heading + 150 + (rand8() & 63)); return                    // turn around
hq = heading_quantize4(heading*16)/16
switch cur_road_type:
  1: if hq == 270 || hq == 90: heading = (rand8()&1) ? 180 : 0 ;  ped_wander_turn()
  2: if hq == 180 || hq == 0:  heading = (rand8()&1) ? 90 : 270 ;  ped_wander_turn()
  3, 15, 17: return
  4: if h==180 && ymod<=300: h = 90 ;   if h==270 && xmod<=300: h = 0
  5: if h==180 && ymod<=300: h = 270 ;  if h==90  && xmod>=200: h = 0
  6: if h==0   && ymod>=200: h = 90 ;   if h==270 && xmod<=300: h = 180
  7: if h==0   && ymod>=200: h = 270 ;  if h==90  && xmod>=200: h = 180
  8: if h==90  && xmod>200: h = (ymod<256) ? 180 : 0
  9: if h==0   && ymod>200: h = (xmod<256) ? 270 : 90
 10: if h==270 && xmod<300: h = (ymod<256) ? 180 : 0
 11: if h==180 && ymod<300: h = (xmod<256) ? 270 : 90
 12, 13, 14: if (rand8() & 31) == 0: heading = wrap360(heading + (rand8() & 63)); return
             else ped_wander_turn()
  default (0, 16): obj_despawn_release_cell()
```
(corners 4..11 return without calling ped_wander_turn; h above means the exact working heading)

`ped_wander_turn` 0x1fbc8 (step diagonally off the pavement now and then):
```
if +0x5a != 0: return
if +0x58 != 0: +0x58--; return
a = rand8()%60 + 30
h==0:   t = (xmod >= 256) ? -a : a          h==90:  t = (ymod < 256) ? -a : a
h==180: t = (xmod <= 256) ? -a : a          h==270: t = (ymod > 256) ? -a : a
other headings: t = +0x5a (0, i.e. no turn)
+0x5a = t (only for the four exact headings); heading = wrap360(heading + +0x5a)
+0x58 = T[8 + rand8()%8]
```
The turn points the ped at the road centre; ped_kerb_check / the +0x58 timer undo it (5.4), so the
ped crosses the street diagonally and straightens on the far pavement.

`ped_dodge` 0x1fdb8 (only while the ped is on the carriageway, K_lo < mod < K_hi on a straight road):
```
if +0x5a != 0: return
if road == 1 && (xmod <= K_lo || xmod >= K_hi): return
if road == 2 && (ymod <= K_lo || ymod >= K_hi): return
a = rand8()%45 + 45
h==0: t = (xmod <= 256) ? -a : a   h==90: t = (ymod > 256) ? -a : a
h==180: t = (xmod >= 256) ? -a : a h==270: t = (ymod < 256) ? -a : a   other: t = +0x5a
heading = wrap360(heading + t); +0x58 = rand8()%16 + 16
```
(steps toward the nearer kerb.)

`ped_throw_seq` 0x1f040 (type 8 state 3 and type 9): sequence word 0x8594c[4*step] (step = +0x34)
`[0,1,1,1,2,2,2,2,2,2,1,0]`, end 99, frames 0x8573c. Each frame: draw, step++; when step becomes 4:
`s = obj_spawn(0x4d2a0, 2)` (thrown molotov, CITYOBJ sprite, §6.3): x,y = ped; z = ped z - 15;
heading +0x4a = bearing(ped -> cab); 50%: vz +0x34 = -4 - rand8()%2, speed +0x4c = rand8()%16 + 48;
else vz = -12 - rand8()%4, speed = rand8()%12 + 32; +0x3e = +0x42 = 16; size 0x11c. At the end
marker: speed = 0, +0x4e = 0, +0x2c = T[8], state 5, draw 0x8573c[0].

### 5.14 Type 7 `ped_pavement_walker` 0x1c25c

```
state 2 (crossing): if ped_arrived() /*0x1f45c: road 1: |xmod - +0x30| < 4 ; road 2: |ymod - +0x30| < 4*/:
                       speed = +0x4e; heading = +0x2c; state = 1
state 3 (rising):   if --z == 0: state = 1; +0x3e = 10; speed = +0x4e = 2
if +0x70: steering as type 8 mission peds (ped_turn_toward; ped_outside_area -> actor_set_goal(0))
if +0x56 != 0: if cur_block_id != +0x2e: +0x56 = 0 ; +0x2e = cur_block_id
if +0x56 == 0:
  switch cur_road_type:
    1, 2, 3: ped_maybe_cross()        // 0x1f2bc
    4..11:   corner/T rules below
    12..15, 17: nothing
    default: despawn
draw: walk view as 5.7 with table 0x857b8, heading +0x52; timer T[7] (T[14] when speed == 1);
      no phase advance in state 3
```
`ped_maybe_cross` 0x1f2bc: if state != 2 and road is 1 or 2 and `rand8() % 128 == 0`:
`+0x2c = heading; ped_cross_target(); state = 2; speed = 4` where 0x1f33c sets
road 1: if P_hi-32 < xmod < P_hi+32: heading 270, target +0x30 = P_lo else heading 90, target P_hi;
road 2: if P_lo-32 < ymod < P_lo+32: heading 0, target P_hi else heading 180, target P_lo.

Corner / T rules (P = pavement lines of 5.4, `lo(c)` = "c < 256", `hi(c)` = "c > 256"):
```
4: h==180 && ((lo(x)&&y<=P_lo)||(hi(x)&&y<=P_hi)) -> 90 ;  h==270 && ((lo(y)&&x<=P_lo)||(hi(y)&&x<=P_hi)) -> 0
5: h==180 && ((lo(x)&&y<=P_hi)||(hi(x)&&y<=P_lo)) -> 270;  h==90  && ((lo(y)&&x>=P_hi)||(hi(y)&&x>=P_lo)) -> 0
6: h==0   && ((lo(x)&&y>=P_hi)||(hi(x)&&y>=P_lo)) -> 90 ;  h==270 && ((lo(y)&&x<=P_hi)||(hi(y)&&x<=P_lo)) -> 180
7: h==0   && ((lo(x)&&y>=P_hi)||(hi(x)&&y>=P_lo)) -> 270;  h==90  && ((lo(y)&&x>=P_hi)||(hi(y)&&x>=P_lo)) -> 180
8: h==90  && x > P_lo -> (lo(y) ? 180 : 0)     9: h==0   && y > P_lo -> (lo(x) ? 270 : 90)
10: h==270 && x < P_hi -> (lo(y) ? 180 : 0)    11: h==180 && y < P_hi -> (lo(x) ? 270 : 90)
(x = xmod, y = ymod)
```
Quirk: +0x56 is never initialised for peds (vehicles use it); a stale non-zero value suppresses
the road rules until the ped changes block.

### 5.15 Other types in detail

**Type 4 stander** 0x1c910: draw 0x85678[+0x34] with tint +0x66. No other logic (speed 0).

**Type 3** 0x1caec (sequences index 0x856b8, step = +0x36, advance when the +0x40 timer drops
below 0, reload T[1]):
```
1 hidden:  +0x3e = 0; if +0x34: +0x34-- elif rel_x < 14 && rel_z < 14: +0x36 = 0, state 2 ; draw [0]
2 rise:    +0x3e = 0; seq 0x85838 [0,1,2,2]               -> end: state 3, +0x3e = 10, +0x36 = 0
3 fire:    +0x3e = 10; seq 0x85842 [7,3,3,3,3,3,7,3,3,3]  (frame 7 drawn with 2 parts)
           every frame frame 7 is shown: 0x22b2c(x, y, z, cab heading/16 + 180)   // enemy shot (weapons spec)
           -> end: state 4, sound_play(11 /*hahaha*/)
4 laugh:   +0x3e = 10; seq 0x85858 [4,5,5,6,6,5,5,6,6,5,5,6,6,5,5,4] -> end: state 5
5 sink:    +0x3e = 0; seq 0x8587a [2,1,0] -> end: state 1, +0x34 = T[30 + rand8()%30]
```
**Type 5 gunman** 0x1d588: state 1: draw 0x856e4[0]; if --(+0x34) < 0: state 3, +0x36 = 0.
State 3: f = dword 0x85890[+0x36] (`[0,1,2,2,0,0,0,1,2,2,0,0]`, end 99), draw 0x856e4[f]
(2 parts when f == 1); when f == 1: `0x22b2c(x, y, z-8, cab heading/16 + 180)`; +0x36++ every
frame; at the end: state 1, speed = +0x4e, +0x34 = T[30], draw [1].

**Type 6 faller** 0x1cf9c (frames 0x85768):
```
1 wait:   if --(+0x34) < 0: state 2, +0x36 = 0 ; draw [0]
2 fall:   per divider tick: vz(+0x36) = min(vz+1, 12); z += vz
          if z >= ground - 20: z = ground - 20; state 3; speed 0; +0x36 = 0
          draw [1]
3 land:   f = word 0x85882[+0x36] ([2,2,2,3,3], end 99); draw [f]; step every T[1] frames (+0x40)
          at end: type = 8, state = 1, heading = q4(cab heading)/16 + 180 (wrapped),
                  desired = frame-start heading = that, speed = +0x4e ; draw [3]
```
**Type 9** 0x1ef70: state 1: draw 0x8573c[0]; +0x4e = 0; if +0x38: +0x38-- elif rel_x < 8 &&
rel_z < 32: +0x34 = 0, state 2. Other states: ped_throw_seq (throws once, then stands forever).

**Type 10 fare** (waiting at a fare spot; never moves):
```
both states: if --(+0x38) < 1: +0x38 = 10; byte +0x36 ^= 1          // wave animation
             draw 0x85638[+0x34 + +0x36]                               // +0x34 = look (0,2,..,14)
state 2: if passenger aboard (word 0x88c4c): despawn
         if cab cell ptr (s32 0x93310) == +0x6c:                       // cab drove into the fare's cell
             taxi_hail_sound() 0x4ab7a (rand8()%4: 0-2 -> sound 0x18+n taxi1-3, 3 -> 0x2a taxi8)
             hud_ticker_set_if_idle(8); fare_elapsed 0x934fe = 0; fare_limit 0x93500 = rand8()%10 + 30
             word 0x934fc = 1; m = progression_next_mission(); word 0x938ec = m
             word 0x93508 = m ? -m : rand()%80 + 1                       // fare text id
             state = 3
state 3: word 0x937ae = 1 (HUD target ping); if no passenger: target 0x93490/0x9348c = ped x/y
         if cab cell == +0x6c && |speed_cab| < 10: word 0x938ca = slot+1; word 0x938da = 1  else 0x938da = 0
```
`game_key_commands` 0x2cb6c: if 0x938da && no passenger -> screen_request = 2 and
`overview_map_screen(1)` (the fare dialogue). That screen despawns the ped (slot 0x938ca-1) when
the passenger gets in. Fare logic itself belongs to the fare/mission spec.

**Type 12** 0x203b8: draw 0x85728[0]; if --(+0x2c) < 1: if cab within 200 units (0x269c8: box
±200 around the cab and z >= -25): player_take_damage(12), player_bump_start(0); think =
explosion_think_release, +0x3e = 0, byte +0x20 = 0, size *= 4.
**Type 13** 0x206b8: seq word 0x85980[+0x36] (`[0,0,1,1,1,2,2,2]`, end 99) into 0x856d8, step every
frame; end: type 8 state 1, heading = q4(cab)/16 + 180, +0x36 = 0, +0x3e = 10, speed = +0x4e = 4,
+0x32 = T[8 + rand8()%32].
**Type 14** 0x20830 (fell off a ledge): if vz(+0x34) < 24: vz++ (every frame); z += vz; if vz > 8
&& speed > 0: speed--; if z >= ground - 10: corpse(2) with z = ground - 10; draw 0x856a4[0].
**Type 15** 0x2096c: per divider tick +0x3a = min(+0x3a+1, 16); z += +0x3a; despawn when
z > ground + 20. (Never assigned.)

### 5.16 Field map (ped records)

| off | size | meaning | written by |
|---|---|---|---|
| +0x00 | u32 | think (ped_think, or spawner/generator fn) | obj_set_think, spawners |
| +0x04 | s16 | z (down-positive; 0 = standing on a z=20 floor) | ped_init, spawners, fall/sink states |
| +0x08/+0x0c | s32 | x, y | spawners; ped_think writeback; obj_move_polar |
| +0x10/+0x12 | s16 | per-frame velocity | obj_move_polar / obj_set_velocity_polar, probe 0x26854 |
| +0x16 | s16 | sprite size (0x180; type 11 0x200) | ped_init |
| +0x20 | u8 | corpse twitch toggle / type 11 frame | type 1, type 11 |
| +0x21 | u8 | walk-phase timer | ped_draw_walk |
| +0x24 | s16 | class = 4 | ped_init (map_tag_spawn_actor writes -1 first) |
| +0x28 | s16 | type 1..15 | ped_init, death/landing transitions |
| +0x2a | s16 | walk phase 0..3 (type 11: fire cooldown) | ped_draw_walk |
| +0x2c | s16 | pause timer (type 8 st 4/5/6, type 12 fuse); saved heading while crossing (type 7) | |
| +0x2e | s16 | last block id (type 7 lock) | type 7 |
| +0x30 | s16 | crossing target line (type 7) | 0x1f33c |
| +0x32 | s16 | reaction cooldown (type 8); corpse lifetime; collapse step timer | |
| +0x34 | s16 | map variant (tag spawns) / pose / wait timer / vz (ballistic) / throw step | spawners, handlers |
| +0x36 | s16 | animation step (sequences); vz for type 6; byte = wave toggle (type 10) | handlers |
| +0x38 | s16 | wave timer (type 10); trigger delay (type 9) | |
| +0x3a | s16 | sink velocity (type 15) | ped_think |
| +0x3e | s16 | collision radius (10, 0 = not collidable, 24 type 11) | ped_init, handlers |
| +0x40 | s16 | sequence step timer (types 3, 6) | |
| +0x42 | s16 | collision half-height (10) | ped_init |
| +0x44 | u8 | kill cause (weapon id, 2 area blast, 100 ram) | weapons, 0x20164 |
| +0x46 | s16 | hp (1) | ped_init, weapons |
| +0x48 | s16 | state (non-zero = slot in use) | ped_init, handlers |
| +0x4a | s16 | heading at the start of the last frame | ped_think writeback |
| +0x4c | s16 | speed (12*speed units/game-second) | handlers, player_hit_ped |
| +0x4e | s16 | cruise speed to resume | spawners |
| +0x50 | s16 | steering turn rate (D[] index, signed) | 0x1e068, 0x46ae0 |
| +0x52 | s16 | heading (deg) | handlers |
| +0x54 | s16 | desired heading (steering) | 0x46ae0, spawners |
| +0x56 | s16 | type-7 block lock (uninitialised) | — |
| +0x58 | s16 | turn-undo timer | 0x1fbc8, 0x1fdb8, 0x200c4 |
| +0x5a | s16 | pending diagonal turn (deg) | 0x1fbc8, 0x1fdb8 |
| +0x5c | s16 | special/mission flag: dies by collapse, always dragged under | missions 0x20ac8, 0x45ce1 |
| +0x60/+0x62 | s16 | type 11 target height / vertical rate | 0x14274 |
| +0x66 | s8 | tint (-1 none, else tint_tables index) | 0x1e430, 0x1e4c0, 0x13460 (else stale) |
| +0x68 | s16 | mass (type 11 only: 50) | 0x13460 |
| +0x6c | u32 | spawning map cell ptr (fare test, flag release) | map_tag_spawn_actor |
| +0x70 | s16 | mission ped (counted in 0x9390c; never despawns) | mission code |
| +0x72 | s16 | target mode of ped_pick_target | 0x46ae0 |
| +0x74/+0x78 | s32 | steering target x/y | 0x46ae0 |

---------------------------------------------------------------------------------------------------
## 6. Static and street objects spawned from the map (classes 0, 1, 2, 5, 6, 7, 8, 9, 10)

Scope: the hazards and city objects created by map tags 1-30, 39, 50-55, the block-id
trigger zones (`spawn_trigger_zones` 0x25350), the PCITY toilet mission, and the short-lived
projectiles and explosions they create. Tags 38 and 48 are vehicles; see §3.4
(they call `enemy_spawn_init`). Every rule below was read from the disassembly unless it is
marked **GUESS**.

Notation (the same as the rest of the spec):
- `o` is the object record `0x8fc20 + 0x7c*slot`. `cur` is the slot that is running now (byte 0x9394e).
- `fps_mul[i]` = word `0x8f790 + 2i` = i·fps/12. `fps_div[i]` = word `0x8f9a0 + 2i` = i·12/fps. Both are forced to at least 1 (engine.md §3).
- `anim_tick` is true when word 0x93934 == 0. That counter reloads from fps_mul[1], so the tick fires once every fps_mul[1]+1 frames, which is about 12 times per game-second (driving_spec §2).
- `rand8()` 0x41460 returns `byte 0x8aa7e[++word 0xa1664 & 0xff]`, a value in 0..255.
- Angles: "deg" means whole degrees (0 = +y, 90 = +x). "a16" means 1/16 degree.

### 6.1 Shared helpers

```
obj_set_velocity_polar(a16, spd)  0x2d50c   // writes the CURRENT object (cur), not an argument slot
    sincos16(a16, &s, &c)
    d = spd >= 0 ? fps_div[spd] : -fps_div[-spd]
    cur.vx(+0x10) = (s*d) >> 11 ;  cur.vy(+0x12) = (c*d) >> 11
obj_move_polar(a16, spd)          0x2d67c   // the same, then cur.x += vx, cur.y += vy
```

A speed index `spd` therefore means spd·12/fps world units per frame, i.e. spd·12 units per game-second. At fps 28 it is 0.43·spd per frame.

**Important quirk.** `cityobj_knocked`, `balloon_hit` and `turret_fire_bolt` call `obj_set_velocity_polar` while another object is running: the cab (slot 0) during `player_collide_objects`, or the turret. They then add **that** object's +0x10/+0x12 to the new object's position. The result is a one-off displacement of one polar step. Slot 0's +0x10/+0x12 are scratch; the cab's real velocity is in the globals 0x93816/0x93818.

```
obj_place_in_lane(slot, v)  0x25700        // used by nearly every tag init; x,y start at the cell origin
    rt = COLLDAT road type of the object's cell (map_lookup_cell)
    if rt != 1 && rt != 2: rt = (rand8() & 1) + 1      // junctions, plazas: random orientation
    if v == 0: x += 256, y += 256                      // centre of the cell
    else: (dx,dy) = lane_off[v - 1 + 2*rt]; x += dx; y += dy
lane_off @0x8614c (s16 dx, s16 dy, 4-byte stride):
    [0](256,256) [1](256,256) [2](156,256) [3](356,256) [4](256,156) [5](256,356)
    => N-S road (rt 1): v1 -> x 156, v2 -> x 356 (two lanes 100 units either side of the centre line)
       E-W road (rt 2): v1 -> y 156, v2 -> y 356
obj_place_offset3(v)  0x257cc              // cur object: (x,y) += lane_off[v+3]
    v0 -> (356,256), v1 -> (256,156), v2 -> (256,356)
```

`obj_far_from_player` 0x2569c returns 1 when |cell dx| > 5 or |cell dy| > 5 between the object and the cab. Every map object calls it first thing in its think. If far, it calls `obj_despawn_release_cell` 0x19e58: that clears flag 0x80 of the spawning cell (+0x6c, if set), zeroes +0x6c, and sets think = `street_slot_idle` 0x4c640, which zeroes +0x48 (the slot becomes free).

Because the cell flag is cleared, **the object respawns the next time the probe hits its cell**. This is true for objects that were destroyed (`explosion_think_release`) as well as those that went out of range.

`obj_touches_player` 0x2694c returns 1 if `o.z >= -25` and `cam.x-48 < o.x < cam.x+48` and `cam.y-48 < o.y < cam.y+48` (strict). Projectiles use it. The cab-vs-street-object test is `obj_overlaps_player` (driving_spec §4.5).

**Weapons.** `projectile_move_and_hit` 0x2dd18 uses `obj_find_colliding` 0x26adc: the first street-pool slot with +0x48 != 0, +0x3e (radius) != 0, not itself, and a box overlap (0x43d70). It then calls `enemy_take_weapon_damage(slot, weapon)` 0x2e1f8, which sets byte +0x44 = weapon id and `+0x46 -= damage(weapon)`. Each object's think tests `hp <= 0` itself. **Objects with radius 0 cannot be shot**: turrets, guns and launchers.

**Explosions** (all set radius +0x3e = 0, so they are not collidable). The frame is byte +0x20.

| think | addr | frames (composite part tables, BLAMMOG.SPR = ptr 0x9335c) | advance | end |
|---|---|---|---|---|
| `explosion_think` | 0x3da4c | 0x89ee4[f] = BLAMMOG 12+f | on anim_tick | f ≥ 12: `obj_kill_self` |
| `explosion_think_b` | 0x3dacc | 0x89f74[f] = BLAMMOG 0+f | on anim_tick | f ≥ 12: kill |
| `explosion_think_release` | 0x3db4c | 0x89ee4[f] | on anim_tick | f ≥ 12: `obj_despawn_release_cell` (the map object respawns later) |
| `explosion_think_c` | 0x3d9b0 | 0x89ee4[f] | every frame, z −= +0x36 | f ≥ 12: kill |

All four are drawn with `drawlist_add(0x81, part, x, y, z, size)` (composite, 1 part).

Part offsets (frame, dx, dy) for 0x89ee4 and for 0x89f74 (frames 0..11 instead of 12..23):
(12,0,0) (13,2,1) (14,2,3) (15,3,1) (16,3,1) (17,3,1) (18,4,1) (19,2,1) (20,1,1) (21,2,1) (22,2,1) (23,2,0).

Sound: at frame 0, if +0x3c != 0x291, set +0x3c = 0x291 and call `sound_play_at_distance(slot)` 0x4aa8b. That plays sample 0x24 or 0x25 (explo1/explo2, random) with distance² = ((cam−o)/32)². `explosion_think`, `explosion_think_b` and `explosion_think_c` also skip the sound when byte +0x21 == 0x63 (used for silent muzzle flashes).

**Sprite pointers** (load_effect_sprites 0x2c328):
- 0x933d8 CITYOBJ (14 frames)
- 0x933dc CITYGUN (1 frame, 25×44)
- 0x9335c BLAMMOG
- 0x9337c ETRACERS
- 0x93378 EMISSILE
- 0x8f5e4 SPIKE (5 frames)
- 0x93374 EPLASMA
- 0x93380 EMINES
- 0x93384 MINEWALK

The PCITY toilet uses the wall-set slot 0x8f5d0 = 0x8f598[14] = POBJECT9.SPR.

EMINES and MINEWALK are not used by any map-spawned static object; they belong to the enemy/vehicle weapons (`enemy_mine_think` 0x2161c and others).

**CITYOBJ.SPR frames:**

| frames | content |
|---|---|
| 0-5 | flaming bottle (molotov) at 3 tilts × 2 flicker |
| 6-10 | burning oil drum |
| 11 | bomb hanging on a long chain (20×133) |
| 12 | spiked disc lying flat (68×19) |
| 13 | grinning balloon carrying a chained spiked bomb (32×134) |

**Single-sprite drawing.** For a single sprite (flags without 0x80) the byte passed as "flags" to `drawlist_add` **is** the frame number (actor_draw reads byte +0x14 as the frame). See §1.5 for the draw-list record.

### 6.2 Map-tag table (tags handled here)

`map_tag_spawn_actor` 0x253e8 has already done the following before the init runs:
- think = init;
- x, y = cell origin (multiple of 512);
- +0x6c = &cell;
- +0x24 = −1;
- +0x34 = variant (the u16 at 0x85d64+12·tag+4);
- +0x48 = 1;
- cell flag 0x80 set.

The init then runs as that slot's think **in the same frame**, because `spawn_dispatch` runs before `obj_run_all`, and replaces think with the steady-state function.

Counts are the number of map cells carrying the tag in CITY / KCITY / PCITY / JCITY / WCITY. SCITY has no tags.

| tag | init | var | what spawns (lane: c = centre, 1/2 = lanes, see 6.1) | counts C/K/P/J/W |
|---|---|---|---|---|
| 1-3 | 0x4c758 `cityobj_spawn_a` | 0,1,2 | spiked disc (class 5) at c / 1 / 2 | 21/211/285/25/1, 13/65/6/1/0, 12/42/4/0/0 |
| 4-6 | 0x4ceec | 0,1,2 | burning drum, pushable (class 0) at c / 1 / 2 | 24/40/0/43/15, 20/9/0/9/1, 18/5/0/8/1 |
| 7-9 | 0x4c9f4 | 0,1,2 | hanging chain bomb (class 6), always centre (+256,+256) | 0/10/0/1/1, 4/0/0/0/0, 3/0/0/0/2 |
| 10-12 | 0x4cb54 | 0,1,2 | balloon bomb (class 10) at offset3: (356,256) / (256,156) / (256,356) | 32/34/130/15/16, 14/10/5/10/31, 15/7/4/10/31 |
| 13-15 | 0x4e780 | 0,1,2 | spike strip (class 8), phase A (0x930c0), at c / 1 / 2 | 22/9/58/5/37, 13/6/4/2/4, 7/4/2/1/4 |
| 16-18 | 0x4e780 | −1,−2,−3 | spike strip, phase B (0x930c2), at c / 1 / 2 | 25/3/3/41/63, 0/4/0/1/6, 0/6/0/2/4 |
| 19 | 0x4e944 | 0 | 2 spiked discs: extra at lane 2, self at lane 1 | 2/107/182/3/7 |
| 20 | 0x4e918 | 0 | 2 drums: extra at lane 2, self at lane 1 | 32/26/0/42/0 |
| 21-22 | 0x4e870 | 0,1 | 2 spike strips (phase A / B): extra at lane 2, self at lane 1 | 6/8/4/3/8, 16/3/1/6/78 |
| 23 | 0x4e970 | 0 | 2 balloon bombs: extra at lane 2, self at lane 1 | 14/11/79/1/72 |
| 24 | 0x4e99c | 0 | 2 hanging bombs: extra at lane 2, self at lane 1 | 4/2/0/0/0 |
| 25-26 | 0x4ea2c | 0,1 | disc at lane 1 (extra) + spike strip at c (extra, phase A/B) + disc at lane 2 (self) | 2/2/0/10/3, 3/0/0/5/6 |
| 27-28 | 0x4e8bc | 0,1 | full-width spike strip: lanes 1 and 2 (extras) + c (self), phase A / B | 3/0/0/29/21, 3/0/0/16/16 |
| 29-30 | 0x4e9c8 | 0,1 | spikes at lane 1 (phase 0x8c66c[v]) and lane 2 (phase 0x8c670[v]), disc at c (self). v0: lane1 A, lane2 B. v1: lane1 B, lane2 A | 3/13/10/41/26, 1/9/0/29/16 |
| 38 | 0x49894 | 0 | airborne vehicle of type 0x8b4ec[city] = {6,6,5,4,0,0} (z −220, size 1024, +0x66 = 5). **§3.4** | 29/40/44/0/41 |
| 39 | 0x4d0e8 | 0 | invisible molotov thrower (class 2) at the roadside | 7/5/0/3/3 |
| 48 | 0x48cd4 | 0 | vehicle type 5 (z −120, +0x66 = 2). **§3.4** | 0/4/58/59/0 |
| 50 | 0x4edf0 | 0 | flying drone (EMISSILE sprite), drops enemy mines (0x22d3c) | 15/65/0/63/20 |
| 51 | 0x4df6c | 0 | invisible missile launcher at z −80 | 0/2/0/0/0 |
| 53 | 0x4edf0 | 1 | flying drone, drops falling bombs (0x4f07c) | 0 everywhere |
| 54 | 0x4e574 | 0 | portable toilet (class 7), **PCITY only**; elsewhere it frees itself immediately | 0/8/0/1/0 |
| 55 | 0x4df6c | 0 | invisible missile launcher | 3/4/0/0/0 |

"Extras" are created with `street_pool_alloc(5, 20)`, i.e. street-pool indices 5..19. That function clears +0x70 and sets +0x24 = 99. An extra copies the parent's x and y **before** the parent applies its own lane offset (so it starts at the cell origin), runs its setup, then `obj_place_in_lane(extra, lane)`. Extras have **no** +0x6c cell link, and they are created before the parent places itself. Each `obj_place_in_lane` call rolls its own random orientation on non-straight cells.

Extra spawners:

| spawner | addr | creates | setup used |
|---|---|---|---|
| `extra_spikes_spawn(lane, phase)` | 0x4eaa4 | spikes | +0x36 = phase, then `spikes_setup` |
| `extra_barrel_spawn(lane)` | 0x4eb1c | drum | `barrel_setup` 0x4cf18 |
| `extra_disc_spawn(lane)` | 0x4eb8c | disc | `cityobj_setup_a` 0x4c784 |
| `extra_balloon_spawn(lane)` | 0x4ebfc | balloon | `balloon_setup` 0x4cb7c |
| `extra_hangbomb_spawn(lane)` | 0x4ec6c | hanging bomb | `hangbomb_setup` 0x4ca38 |

**Unused code.**
- 0x4ea70 is an unreferenced combo init (spikes at lane 1, phase A; drum at lane 2; disc at c).
- 0x4e2e0 / 0x4e0c8 is an unreferenced "wall gun". It has a 16-view CITYGUN composite (0x8c4c0/0x8c400 → CITYGUN frames 0..15, but CITYGUN.SPR has only 1 frame), fires tracers via 0x22b2c every frame while +0x34 < 0, then waits 30 frames after 5 shots. Do not port it.

### 6.3 Per-object specs

**Initial field values** (fields not listed are left unchanged, i.e. stale from the previous occupant):

| object | setup | think | class +0x24 | z +4 | size +0x16 | radius +0x3e | height +0x42 | hp +0x46 | state +0x48 | other |
|---|---|---|---|---|---|---|---|---|---|---|
| spiked disc | 0x4c784 `cityobj_setup_a` | 0x4c6c8 | 5 | 14 | 256 | 10 | 10 | 1 | 1 | frame +0x20 = 0 |
| hanging bomb | 0x4ca38 | 0x4c8e0 | 6 | −24 | 256 | 10 | 20 | 1 | 1 | +0x20 = 0 |
| balloon bomb | 0x4cb7c | 0x4cabc | 10 | −12 | 256 | 10 | 20 | 1 | 1 | |
| burning drum | 0x4cf18 | 0x4ccd4 | 0 | 10 | 256 | 10 | 10 | 2 | **2** | +0x20 = 0, +0x4c = 0 |
| spike strip | 0x4e7f4 | 0x4e6d4 | 8 | 16 | 256 | 10 | 10 | 1000 | 1 | +0x36 = phase (0 = A, 1 = B), +0x34 = hit cooldown |
| toilet | 0x4e574 | 0x4e430 | 7 | −16 | (drawn at 512) | 10 | 10 | 1 | 1 | x,y += 256 |
| molotov thrower | 0x4d0e8 | 0x4cf98 | 2 | −60 | – | (stale) | – | (stale) | 1 | +0x36 = 30 |
| turret | 0x4d8b0 | 0x4d4a0 | 1 | −8 | 384 | 0 | 0 | (stale) | 1 | see below |
| trigger gun | 0x4f3b4 | 0x4f1fc | 9 | 0 | – | 0 | 0 | – | 1 | +0x34 = 4 |
| launcher | 0x4df6c | 0x4dd90 | −1 (from tag) | −80 | – | 0 | – | – | 1 | x,y += 256, +0x34 = 5, +0x3a = 0 |
| drone | 0x4edf0 | 0x4ecdc | −1 (from tag) | −80 − rand8()%20 | 1024 | 16 | – | – | 1 | see below |

Notes on the table:
- The toilet's hp check uses `<= 0`.
- The drone's radius 16 means weapons collide with it, but its think never reads hp, so it cannot be destroyed (**GUESS** on the intended behaviour).
- Class −1 or 99 is never handled by `player_collide_objects`, and neither are classes 1, 2 and 9 (the dispatch table 0x26c1c continues the loop for them). Only classes 0 and 3..8 and 10 react to the cab.

#### Spiked disc (class 5): `cityobj_think_a` 0x4c6c8, hit `cityobj_hit` 0x4c65c

```
think: if far: release; return
       if hp <= 0: state = 3; think = explosion_think_release
       drawlist_add(12 /*CITYOBJ frame 12*/, [0x933d8], x, y, z, size)
cab hit (class 5): if state != 3:
       state = 3; size <<= 2; think = explosion_think_release
       player_take_damage(enemy_dmg[3])        // word 0xa9166 (ENEMY.ENC table 0xa9160, index 3; level 0 = 40)
       player_bump_start(0); player_jump_start(30)   // 0x31f44 (named player_shake_start): if grounded: vz = 30*16, airborne
```

#### Hanging chain bomb (class 6): think 0x4c8e0, hit `cityobj_knocked` 0x4c800

```
think: if far: release; return
       if hp <= 0: state = 3                       // shot: plays the explosion in place (see below)
       if state == 3:
           radius = 0
           obj_move_polar(+0x4a, +0x4c)            // a16, speed index
           drawlist_add(frame +0x20 /*BLAMMOG 0..11, single*/, [0x9335c], x,y,z,size)
           if ++frame >= 12: release               // every frame, not anim_tick
       else drawlist_add(11, [0x933d8], ...)        // CITYOBJ 11
cab hit (class 6): if state != 3:
       obj_set_velocity_polar(heading 0x8ec90, (speed>>3)+24) on the cab slot (scratch)
       +0x4c = speed >> 3      (speed = word 0x9381c)
       +0x4a = word 0x9388c    (cab fire heading, a16)
       z += 28; size *= 2
       x += slot0.vx; y += slot0.vy                  // one-off shove
       state = 3; player_bump_start(0); player_take_damage(enemy_dmg[3])
```

When the bomb is shot rather than rammed, +0x4a and +0x4c are stale (**GUESS**: treat them as 0, so it explodes in place).

#### Balloon bomb (class 10): think 0x4cabc, hit `balloon_hit` 0x4cbf0

```
think: if far: release; return
       if hp <= 0: state = 3; frame = 0; think = explosion_think_release
       drawlist_add(13, [0x933d8], ...)             // CITYOBJ 13
cab hit (class 10): if state != 3:
       same shove as the hanging bomb (scratch velocity on the cab slot, x/y += step), +0x4a = word 0x9388c,
       size *= 2; z += 4; state = 3; frame = 0; think = explosion_think_release
       player_bump_start(0); player_take_damage(enemy_dmg[3])
```

#### Burning drum, pushable (class 0): think 0x4ccd4, hit `player_hit_pushable` 0x4dcc4

```
think: if far: release; return
  if word 0x93890 == 1 &&                        // shock-wave special weapon active (0x296ac sets it;
     point_in_rect(x, y, dword 0x93470-400, 800, dword 0x9346c-400, 800)) //  wave x = 0x93470, y = 0x9346c
        +0x4c = 180; +0x4a = word 0x93886        // pushed along the wave heading (a16)
  if anim_tick: if ++frame > 4: frame = 0
  drawlist_add(frame + 6, [0x933d8], x, y, z, size) // CITYOBJ 6..10 flames
  if +0x4c != 0:
      obj_set_velocity_polar(+0x4a, +0x4c)
      sweep_ref_z(word 0x938ee) = z
      if collide_sweep_block_walls(x, y, -vx, -vy, /*stack*/ +0x4a, +0x4c):   // note the negated velocity
          x += dword 0x93444; y += dword 0x93440    // wall_push_dx8/dy8, added as-is
          hp = 0
      else obj_move_polar(+0x4a, +0x4c)
      +0x4c--                                        // speed index decays by 1 per frame
  if hp <= 0: state = 3; think = explosion_think_release; frame = 0
cab hit (class 0):
  if +0x4c != 0:  hp = 0; player_take_damage(12); player_bump_update(1) /*0x31eac*/   // hit while it is rolling
  else:
      if enemy_side_of_player(slot) == 1: sound_play(0x10)       // only when it is ahead
      +0x4a = word 0x8ec90 (cab heading a16); +0x4c = (speed >> 2) + 16
      analog_throttle = 0; speed = speed - (speed >> 1); vx8 = vy8 = 0
      dword 0x9381a = speed << 8                // the halved speed, re-read from the word (§8.1)
```

#### Spike strip (class 8): think 0x4e6d4, hit 0x4e67c

Two global phases are updated in `player_think` at 0x312e3, every frame and not fps-scaled:

```
if clock_seconds(0x937cc) & 2:  if A(0x930c0) < 4: A++ ;  if B(0x930c2) > 0: B--
else:                           if B < 4: B++ ;            if A > 0: A--
```

So each phase rises 0→4 in 4 frames, holds for about 2 clock-seconds, then retracts. A and B alternate.

```
think: if far: release; return
       if +0x34: +0x34--
       p = phase[+0x36]           // +0x36: 0 = A, 1 = B
       drawlist_add(0x81, spike_parts[p] /*0x8c56c*/, x, y, z, size)
spike_parts (0x8c544 + 8p): {&[0x8f5e4] SPIKE, frame p, dx 0, dy {0,-1,-6,-8,-10}[p]}
cab hit (class 8): if phase[+0x36] == 4 && +0x34 == 0:
       +0x34 = 10; player_take_damage(4); player_bump_start(0); player_jump_start(20)
```

hp is 1000 and never checked, so spike strips are indestructible.

#### Portable toilet, PCITY (class 7): think 0x4e430, hit 0x4e618

```
init 0x4e574: if city(word 0x9391a) != 2: release; return
       think = 0x4e430; state 1; radius 10; height 10; hp 1; x,y += 256; class 7; z = -16
think: if (+0x70 == 0 || mission 0x9390a == 0) && far: release; return
       if hp > 0: drawlist_add(0, [0x8f5d0] POBJECT9, x, y, z, 512); return
       if +0x70 && frame == 0 && word 0x9390c == 1: toilet_eject_ped 0x1eca0()  // last mission toilet:
                                                    //   spawns a ped (§5.11) flung behind the cab
       obj_move_polar(word 0x8ec90 /*the cab's CURRENT heading*/, +0x4c)
       drawlist_add(frame, POBJECT9, x, y, z, 512)   // frames 0..7 = toilet bursting apart
       if anim_tick: frame++
       if frame > 7: mission_target_destroyed(slot) 0x20f44; release
cab hit (class 7): if hp > 0: frame = 0; +0x4a = word 0x8ec90; radius = 0; hp = 0;
                               +0x4c = (speed >> 3) + 4; sound_play(0x10)
```

`mission_target_destroyed(slot)` 0x20f44: if +0x70 != 0, then word 0x9390c = max(0, 0x9390c − 1) and +0x70 = 0.

If shot, +0x4c is stale (**GUESS**: 0).

**Toilet mission.** `toilet_mission_start` 0x4f46c is called from `mission_setup_dispatch` 0x45ff6. It does:
- spawns think 0x4f524 in group 2 at (dword 0x93490, dword 0x9348c);
- sets word 0x9390c = 15 (toilets left), mission 0x9390a = 9, target_kind = 2, word 0x938f4 = 0, target_label_id = 13, word 0x938d0 = game_seconds, word 0x938fa = 5;
- calls `hud_ticker_set(13)`.

It tests the `obj_spawn` result against −1, but `obj_spawn` returns 0 on failure.

`toilet_mission_spawner_think` 0x4f524 runs once per frame:
- If n (+0x36) ≥ 15 or 0x9390a == 0: `obj_kill_self`.
- Otherwise it takes a street slot (0..19). think = 0x4e574 (the init above, which runs next and adds +256,+256 and sets radius and height to 10). class 7, state 1, +0x70 = 1, height 20, size 0x1c0, radius 16, hp 1, frame 0, z −16.
- Position: x = 0x4700 + gx[n], y = 0x2b00 + gy[n], with (gx,gy) at 0x8c6c4 (4-byte stride) = 5×3 grid: (0,0) (512,0) (1024,0) (1536,0) (2048,0) / (0,512) ... (2048,512) / (0,1024) ... (2048,1024). After the init's +256 the toilets sit on the cell corners of cells x 36..40, y 22..24.
- n++.

#### Molotov thrower (tag 39, class 2, invisible): init 0x4d0e8, think 0x4cf98; molotov 0x4d2a0

```
init: rt = road type of the cell
      if rt != 1 && (rt & 2): release; return       // only on N-S roads or types with bit 1 clear
      z = -60; +0x34 = -8 - rand8()%6 (initial vz, -8..-13); +0x4c = (rand8()%4)*4 + 28 (28..40); +0x32 = fps_mul[1]
      r = rand8() & 1
      if rt == 1: y += 128; if r: x += 64,  +0x4a = 90  else x += 448, +0x4a = 270   // deg; throws across the road
      else:       x += 128; if r: y += 64,  +0x4a = 0   else y += 448, +0x4a = 180
      think = 0x4cf98; state = 1; class = 2; +0x36 = 30
think: if far: release           // falls through and keeps running this frame
       if +0x36: +0x36--; return
       g = (player_speed(word 0x9381c) < 100) ? 0x600 : 0x800
       if x/g == cam.x/g && y/g == cam.y/g:          // C division; same 3- or 4-cell grid square as the cab
           s = obj_spawn(0x4d2a0, 2)                 // group 2 (slots 30..49)
           if s: copy x, y, +0x4c, +0x4a, z, +0x34 (vz); s.size = 300
       +0x36 = fps_mul[20]                           // next attempt in 20/12 game-seconds
molotov 0x4d2a0 (also thrown by peds, 0x1f040):
       if ++frame > 1: frame = 0
       base = (vz < -4 || vz > 4) ? 4 : (vz < -2 || vz > 2) ? 2 : 0
       drawlist_add(base + frame, [0x933d8], x, y, z, size)          // CITYOBJ 0..5
       if +0x4c: obj_move_polar(+0x4a*16, +0x4c >> 1); +0x4c--
       if --(+0x32) <= 0: +0x32 = fps_mul[1]; if vz < fps_mul[10]: vz++   // gravity, about 12 steps per game-second
       g = get_ground_height(x, y, z); z += vz
       if z >= g: z = g; frame = 0; size *= 2; think = explosion_think  // no damage on landing
       else if obj_touches_player(): think = explosion_think; frame = 0
                player_bump_start(0); player_take_damage(enemy_dmg[7])  // word 0xa916e (level 0 = 40)
```

The molotov's +0x32 and +0x20 are not initialised (stale); **GUESS**: start them at 0.

#### Turrets (trigger zones, kinds 0..4): `turret_spawn` 0x4d8b0, think `city_gun_turret_think` 0x4d4a0

`spawn_trigger_zones` 0x25350 runs in spawn phase 0 right after `spawn_pick_probe_cell`. If `cur_block_id` (word 0x937b0 = probed cell & 0x7f; **flag 0x80 is not checked, so a block can spawn again every time it is probed while slots are free**) equals entry k of `trig_blocks[city]` (0x860e8 + 20·city, 10 s16, 999 = none):
- k < 5: `turret_spawn(street_pool_alloc(0,20), k)`;
- k ≥ 5: `wallgun_spawn(slot, k−5)`.

| city | turret k0..k4 | gun k5..k9 |
|---|---|---|
| 0 CITY | 29 30 31 32 – | 20 21 22 23 – |
| 1 KCITY | 102 103 104 105 – | 20 21 22 23 123 |
| 2 PCITY | 20 21 22 23 – | – – – – – |
| 3 JCITY | 29 30 31 32 – | 20 21 22 23 – |
| 4 WCITY | 29 30 31 32 – | 20 21 22 23 – |
| 5 SCITY | (reads 256,256,…; nothing matches) | |

Number of map cells using those blocks (C/K/P/J/W):
- turret k0..k3: C 22/19/19/18, K 17/20/42/32, P 34/26/37/24, J 41/35/71/57, W 21/20/45/57;
- gun k5..k8: C 12/11/10/11, K 7/5/3/4 (+ k9 7), J 21/13/14/11, W 4/3/1/1.

```
turret_spawn(slot, k): cell flag set (+0x6c = cell); x,y = probe cell origin (0x9330c/0x93308);
   radius = height = 0; +0x70 = 0
   turret_place(k) 0x4d9ac (jump table 0x4d998):
     k0: +0x4a=90,  x+=32,  y+=256      k1: +0x4a=270, x+=480, y+=256
     k2: +0x4a=0,   x+=256, y+=32       k3: +0x4a=180, x+=256, y+=480
     k4: +0x70=1 (tracking), +0x4a=0, x+=256, y+=256
   think = 0x4d4a0; z = -8; class 1; state 1; +0x34 = +0x36 = +0x38 = +0x3c = 0; frame 0;
   size 384; +0x4c = 0; +0x3a = (k == 0) ? 2 : 1
think: if far: release (falls through)
   actor_rel_to_cab 0x214c4()   // view-space offset of this object from the cab, /32, absolute:
                                       //   word 0x93448 = |lateral|, word 0x9344a = |depth|
   if --cooldown(+0x3c) <= 0: cooldown = 0
   if +0x70 == 1:                      // k4: never placed by any city table (all 999)
       // BUG: compares (ecx_at_entry = slot*124, minus 360 once)/23 with (+0x52)/23; that never matches for
       // street slots, so +0x52 += 23 (wrap 360) every frame forever and the turret never fires. The intent
       // was to aim at the cab (the angle is computed into word 0x93872 but unused). Faithful port: never fires.
   else:
       q = +0x4a / 90; step = +0x34
       +0x52 = sweep[q][step] * 23           // aim angle, deg; only a timing device (the sprite has 1 view)
       if hold(+0x36) == 0:
           if ++(+0x38) >= fps_mul[1]: +0x38 = 0; step++
           if sweep[q][step] == 99:
               if --(+0x3a) > 0: step = 0
               else: hold = fps_mul[16]; step--
       else:
           if cooldown == 0: turret_fire_bolt(); cooldown = fps_mul[7]
           if --hold == 0: step = 0; +0x3a = 2
   drawlist_add(0, [0x933dc] CITYGUN frame 0, x, y, z, size)
sweep @0x8c580 [4][17] s16 (99 = end):
   q0: 1 2 3 4 3 2 1 0 15 14 13 12 13 14 15 0 99
   q1: 3 2 1 0 1 2 3 4 5 6 7 8 7 6 5 4 99
   q2: 9 10 11 12 11 10 9 8 7 6 5 4 5 6 7 8 99
   q3: 13 14 15 0 15 14 13 12 11 10 9 8 9 10 11 12 99
```

Timing: a sweep is 16 steps of fps_mul[1] frames (about 16/12 game-seconds). After +0x3a sweeps (2 the first time for k0, 1 for k1-3, then always 2) the turret holds for 16/12 game-seconds and fires every 7/12 game-seconds, about 3 bolts.

```
turret_fire_bolt 0x4d778: if word 0x9344a >= 20 || word 0x93448 >= 20: return  // cab within 640 units (view box)
   s = obj_spawn(0x4db28, 2); if !s: return
   s.size = turret.size >> 1 (192); s.x,y = turret x,y; s.+0x4a = s.+0x52 = turret.+0x4a (deg);
   s.z = turret.z - 8; s.frame = 0; s.+0x34 = 3 (wall-test grace); s.+0x38 = 30 (life, frames)
   obj_set_velocity_polar(+0x4a*16, 16) on the TURRET; s.x += turret.vx; s.y += turret.vy
turret_bolt_think 0x4db28:
   if --life(+0x38) < 0: kill
   if obj_touches_player():
       player_bump_start(1); x -= vx; y -= vy
       side = enemy_side_of_player(slot); if side == 2: player_spin_add(8,-1); if side == 3: player_spin_add(8,+1)
       windscreen_splat_spawn(0, 0, 3) /*0x2cff0*/; kill          // NO hull damage
   obj_set_velocity_polar(+0x4a*16, 60)
   if grace: grace--
   else: sweep_ref_z = z; if collide_sweep_block_walls(x, y, vx, vy, +0x4a*16, 60): kill
   x += vx; y += vy; tracer_draw_16dir 0x4dfe4()
```

The bolt flies straight along the turret's facing (deg). The sweep angle is not used.

```
tracer_draw_16dir 0x4dfe4 (used by turret bolts and enemy_tracer_think 0x4e370):
   a = atan2_deg(cam.x - x, cam.y - y) + +0x52 + 101; if a > 359: a -= 360 (applied twice)
   i = ((2a)/45 + 8) & 15; flip = 0; if i > 8: i = 16 - i; flip = 0x40
   drawlist_add(0x81 | flip, tracer_parts[i] /*0x8c520*/, x, y, z, size)
   tracer_parts[0..8] -> ETRACERS frame {0,1,2,3,3,3,2,1,0}, dx = dy = 0
```

#### Trigger-zone guns (kinds 5..9, class 9, invisible): `wallgun_spawn` 0x4f3b4, think 0x4f1fc

```
spawn(slot, g): cell flag set, +0x6c = cell; +0x4a = 2g; state 1; +0x36 = +0x38 = 0; z = 0; radius = height = 0;
   x,y = probe cell origin; +0x34 = 4; class 9; think = 0x4f1fc
think: if far: release; return
   e = muzzle[+0x4a + +0x36]   // @0x8c688, 6-byte {s16 dx, s16 dy, s16 heading deg}
   if timer(+0x34) < 0:
       if (s = obj_spawn(0x21ff0, 2)):           // enemy missile (§4.6 / weapons spec)
           sound_play(7 /*firebelc*/); +0x36 ^= 1    // alternate between the two muzzles
           s.x = x+e.dx; s.y = y+e.dy; s.+0x4a = s.+0x52 = e.heading; s.size = 384; s.z = -16
           s.+0x4c = 64 (speed); s.+0x3a = 100 (life); s.+0x34 = 0 (no acceleration)
       if (f = obj_spawn(explosion_think, 2)): f.x,y = muzzle; f.z = -16; f.size = 512; f.frame = 0; f.+0x21 = 0x63
       timer = (+0x4a == 8) ? fps_mul[90] : fps_mul[45]
   timer--
muzzle (dx,dy,deg), index = 2g + toggle:
   0:(318,10,0)   1:(10,318,90)    2:(190,10,0)    3:(502,318,270)  4:(318,502,180)
   5:(10,190,90)  6:(190,502,180)  7:(502,190,270) 8:(254,10,0)     9:(254,10,0)
```

The gun fires every 45/12 game-seconds (gun 4: every 90/12) whether or not it can see the cab. Note: +0x36 is only toggled when the missile spawn succeeds, and the first shot comes after 6 frames.

#### Missile launcher (tags 51, 55; invisible): init 0x4df6c, think 0x4dd90

```
init: think = 0x4dd90; +0x3a = 0; radius 0; x,y += 256; z = -80; +0x34 = 5
think: if far: release; return
   if +0x34 < 0:
       if (s = obj_spawn(0x21ff0, 2)):
           s.x,y,z = x,y,z; s.size = 512; s.radius = 12; s.height = 4
           h = (x < cam.x) ? 90 : 270;  h += pattern[+0x3a]; wrap into 0..359
           s.+0x4a = s.+0x52 = h; s.+0x4c = 10; s.+0x34 = 1 (accelerates +4/frame to 32); s.+0x3a = 100
       +0x34 = fps_mul[30]; if ++(+0x3a) > 7: +0x3a = 0
   +0x34--
pattern @0x8c608 (s16, 4-byte stride): 0 5 0 -5 0 10 0 -10
```

The launcher fires every 30/12 game-seconds, roughly toward the cab's side of the street.

#### Flying drone (tags 50, 53): init 0x4edf0, think 0x4ecdc

```
init: map_lookup_actor_cell
   rt 1: +0x4a = (cam.y < y) ? 180 : 0;  rt 2: +0x4a = (cam.x < x) ? 270 : 90
   else +0x4a = atan2_deg(cam.x - x, cam.y - y) + 90, wrap 360          // deg, toward the cab
   +0x36 = +0x38 = 0; x,y += 256; +0x52 = +0x4a; size 1024; +0x32 = variant (+0x34); +0x34 = 4
   z = -80 - rand8()%20; radius 16; think = 0x4ecdc
think (no far test):
   if +0x36: +0x36--
   if ++(+0x34) >= fps_mul[100]: z -= 4; if +0x34 >= 65: frame = 0; think = explosion_think_release; return
   if +0x36 == 0:
       if +0x32 == 0: enemy_drop_walker 0x22fbc(0)    // tag 50: mine 0x22d3c in street slot 0..17 (§4.6)
       else: drone_drop_bomb 0x4ef90()              // tag 53
       +0x36 = fps_mul[8]
   draw_emissile_16dir 0x28bf0(1)                   // view-angle composite: EMISSILE frames 0, 15..8 (+mirror)
   obj_move_polar(+0x4a*16, 48)
```

The drone lives fps_mul[100] frames (100/12 game-seconds), drops something every 8/12 game-seconds, then blows up and frees its cell.

```
drone_drop_bomb 0x4ef90: s = obj_spawn(0x4f07c, 2): class 99; state 1; x,y copy; vz(+0x34) = 0; +0x3a = 0;
   radius = height = 10; +0x38 = fps_mul[100]; size 312; z = drone z; +0x4c = 0; +0x52 = (cur_slot & 1)*180
drone_bomb_think 0x4f07c:
   if vz < fps_div[16]: vz++;  z += vz
   +0x52 += fps_mul[4] (wrap 360); draw_emissile_16dir(1)
   if projectile_move_and_hit(2): frame = 0; think = explosion_think       // it can hit street objects
   else if obj_touches_player(): think = explosion_think; frame = 0; player_bump_start(0);
                                player_take_damage(enemy_dmg[8])   // word 0xa9170 (§8.1)
   else if z >= get_ground_height(x,y,z): z = ground; frame = 0; think = explosion_think_b
```

### 6.4 Other functions in the range (out of scope, for naming)

| addr | name | note |
|---|---|---|
| 0x4e370 | `enemy_tracer_think` | Spawned by `enemy_fire_tracer` 0x22b2c(x, y, z, heading deg, vz), used by vehicles and peds. It sets sound 0, speed 64, size 128, life fps_mul[18]. Each frame: z += +0x2a; on cab touch: damage enemy_dmg[0] (word 0xa9160), splat, kill; otherwise obj_move_polar(+0x4a*16, +0x4c), tracer_draw_16dir. |
| 0x4f640 | `bay_dat_load` | Reads `bay%d.dat` (≤16000 bytes) and returns the count of 40-byte records. |
| 0x4f6a8 | `vga_save_rect` | **GUESS**. Copies a planar rectangle from VRAM, 4 planes; used by the map screen. |
| 0x214c4 | `actor_rel_to_cab` | Shared with vehicles. Calls `obj_to_view_coords` 0x21440, which takes the current object's (x,y) through `xform_points_to_view` /32 into words 0x93448 (lateral) and 0x9344a (depth). It then sets 0x93826 (0 = within ±10 lateral and 0..63 ahead, 1 = within 64 behind, else −1) and takes absolute values. It also sets 0x93834/0x9382e from quantized headings using 0x93854 and 0x93434/0x93438, which the turret does not set (stale, unused by it). It copies \|lat\| and \|depth\| to words 0x93878/0x9387a. |

### 6.5 Object-record fields used by these objects

| off | size | meaning | written by |
|---|---|---|---|
| +0x00 | u32 | think pointer (0 = free) | obj_spawn, obj_set_think*, inits |
| +0x04 | s16 | z (down-positive; ground +20) | inits, molotov/bomb gravity, knock (+28/+4) |
| +0x08 | s32 | x (world units) | map_tag_spawn_actor (cell origin), obj_place_in_lane, movement |
| +0x0c | s32 | y | as for x |
| +0x10 | s16 | vx per frame | obj_set_velocity_polar (cur) |
| +0x12 | s16 | vy per frame | same |
| +0x16 | s16 | draw size (actor_draw scale) | inits; ×2 or ×4 on destruction |
| +0x20 | u8 | animation frame / explosion frame / molotov flicker | thinks, explosions |
| +0x21 | u8 | 0x63 = silent explosion | wallgun muzzle flash |
| +0x24 | s16 | class (0 pushable, 1 turret, 2 thrower, 5 disc, 6 hanging bomb, 7 toilet, 8 spikes, 9 gun, 10 balloon, 99 projectile, −1 unset) | map_tag_spawn_actor (−1), street_pool_alloc (99), setups |
| +0x2a | s16 | vz of `enemy_tracer` | 0x22b2c |
| +0x32 | s16 | molotov gravity timer / drone drop type | thrower init (unused copy), drone init |
| +0x34 | s16 | tag variant on spawn; later spike hit cooldown / turret sweep step / molotov vz / drone age / launcher and gun timer / bolt wall grace | map_tag_spawn_actor, thinks |
| +0x36 | s16 | spike phase select / thrower cooldown / turret hold / gun muzzle toggle / drone drop cooldown / toilet-mission count | setups, thinks |
| +0x38 | s16 | turret step sub-timer / bolt life | turret, fire_bolt |
| +0x3a | s16 | turret sweeps left / launcher pattern index / missile life (100) | |
| +0x3c | s16 | turret fire cooldown; 0x291 = explosion sound played | turret, explosions |
| +0x3e | s16 | collision half-size x/y (0 = not collidable, not shootable) | setups; 0 on destruction |
| +0x42 | s16 | collision half-height z | setups |
| +0x44 | u8 | last weapon id that hit | enemy_take_weapon_damage |
| +0x46 | s16 | hp | setups, weapons, cab hits |
| +0x48 | s16 | 0 free street slot, 1 active, 2 idle pushable, 3 destroyed/exploding | map_tag_spawn_actor, setups, hits |
| +0x4a | s16 | heading: deg (thrower, molotov, turret, bolt, gun shots, drone) or a16 (pushable, hanging bomb, balloon, toilet) | inits, cab hits |
| +0x4c | s16 | speed index (fps_div), decays 1/frame for pushables and molotovs | cab hits, thrower, wave |
| +0x52 | s16 | display/aim angle (deg) for 16-view sprites; turret sweep angle | various |
| +0x6c | u32 | ptr to the spawning map cell (flag 0x80 release); 0 for extras and group-2 projectiles | map_tag_spawn_actor, turret/wallgun_spawn, release |
| +0x70 | s16 | mission-target flag (toilets) / tracking turret; cleared by street_pool_alloc | street_pool_alloc, turret_place, mission spawner |

---------------------------------------------------------------------------------------------------
## 7. Consolidated object-record field map

Key: V = vehicle (class 3, §3-4), P = pedestrian (class 4, §5), S = street object, turret, generator or shot (§6). "–" means unused. Words are s16 unless noted.

| off | type | V | P | S |
|---|---|---|---|---|
| +0x00 | u32 | think `enemy_vehicle_think` 0x17aa0 | `ped_think` 0x1b3ec, or a generator think | per-object think |
| +0x04 | s16 | z (target floor + hover − 25) | z (0 = standing on a z = 20 floor) | z |
| +0x08 / +0x0c | s32 | x / y | x / y | x / y |
| +0x10 / +0x12 | s16 | per-frame velocity (heading·speed + knock) | per-frame velocity (`obj_move_polar`) | per-frame velocity |
| +0x14 | s16 | lane line on one-way multi-lane blocks (0x100 / 0x170 / 0x90), 0 = normal | – | (projectiles: rotation a16, `obj_spin` 0x2dc9c) |
| +0x16 | s16 | draw size 512/640 (from type record) | 0x180 (type 11: 0x200) | draw size |
| +0x1c | u32 | – | – | missile data (weapons); cleared by `obj_spawn` |
| +0x20 | u8 | explosion frame (state 3) | corpse toggle; type 11 frame | anim / explosion frame |
| +0x21 | s8 | spin deg/frame (decays 2/frame); state 3: wreck variant 0..3 | walk-phase timer | 0x63 = silent explosion |
| +0x22 | u8 | vertical mode 0 ground / 1 ballistic / 2 table | – | – |
| +0x24 | s16 | class 3 | class 4 | class 0, 1, 2, 5, 6, 7, 8, 9, 10, 99; −1 before init |
| +0x26 | s16 | group record index (group·4 + variant) | – | – |
| +0x28 | s16 | vehicle type 0..20 | ped type 1..15 | – |
| +0x2a | s16 | body draw angle in state 16 | walk phase 0..3 | tracer vz |
| +0x2c | s16 | junction-stop latch / spin-attack counter | pause timer; heading saved while crossing | – |
| +0x2e | s16 | last block id; dying sub-mode | last block id (type 7) | – |
| +0x30 | s16 | fire-pattern step / muzzle-flash counter | crossing target line (type 7) | – |
| +0x32 | s16 | weapon cooldown (frames) | reaction cooldown; corpse lifetime | molotov gravity timer; drone drop kind |
| +0x34 | s16 | tag variant; fall speed (state 13); turret heading (type 17); flyer phase | tag variant; pose / wait / vz / step | tag variant; spike cooldown; timers |
| +0x36 | s16 | turret target; flyer index | anim step; vz (type 6); wave toggle | phase select; cooldowns |
| +0x38 | s16 | flyer step | wave timer; delay | turret sub-timer; shot life |
| +0x3a | s16 | sink/fall speed; flyer flag; tag-48 home cell x | sink speed (type 15) | sweep count; pattern index; life |
| +0x3c | s16 | ballistic vz; death countdown; flyer timer; 0x291 = explosion sound played | – | turret cooldown; 0x291 = explosion sound played |
| +0x3e | s16 | collision half-size (type f0); 0 once destroyed | 10 (0 = not hittable) | 10 or 16 (0 = not hittable) |
| +0x40 | s16 | – | sequence step timer | – |
| +0x42 | s16 | collision half-height (type f4) | 10 | 10 or 20 |
| +0x44 | u8 | last hit category | kill cause | last weapon id |
| +0x46 | s16 | hp (group record) | hp 1 | hp |
| +0x48 | s16 | AI state (§4.3) | state | 1 active, 2 idle pushable, 3 exploding |
| +0x4a | s16 | lane_dir (deg, 0/90/180/270) | heading at the start of the frame | heading (deg or a16, see §6) |
| +0x4c | s16 | speed index | speed index | speed index |
| +0x4e | s16 | target speed (signed) | cruise speed | – |
| +0x50 | s16 | turn sign / rate | steering rate | – |
| +0x52 | s16 | heading (deg) | heading (deg) | display / aim angle (deg) |
| +0x54 | s16 | target heading | desired heading | – |
| +0x56 | s16 | junction phase | type-7 block lock (uninitialised) | – |
| +0x58 | s16 | knock magnitude | turn-undo timer | – |
| +0x5a | s16 | knock direction (deg) | pending diagonal turn | – |
| +0x5c | s16 | front weapon type (group w4) | special (dragged / collapse) flag | – |
| +0x5e | s16 | rear weapon type (group w5) | – | – |
| +0x60 / +0x62 | s16 | AI scratch | type 11 target height / rate | – |
| +0x64 | s16 | attack sub-mode (§4.6); flyer mode | – | – |
| +0x66 | s8 | tint 0..7 (variant 3 → 0) | tint (−1 = none) | – |
| +0x68 | s16 | mass (type f2) | mass 50 (type 11) | – |
| +0x6c | u32 | spawning tag cell | spawning tag cell | spawning tag / trigger cell |
| +0x70 | s16 | mission flag 0/1/2 | mission flag | mission flag (toilets); tracking turret |
| +0x72 | s16 | goal mode (`set_goal` 0x46ae0) | target mode | – |
| +0x74 / +0x78 | s32 | goal point x / y | target x / y | – |

---------------------------------------------------------------------------------------------------
## 8. Corrections and cross-references

### 8.1 Corrections to other notes

- **maps.md (TRIGDAT).** Bit 0 (values 1, 3) allows **vehicle** spawns (`enemy_spawn_on_road` 0x170d8 rejects values 0 and 2). Bit 1 (values 2, 3) allows **pedestrian** spawns (`spawn_ambient_peds` 0x258d1 needs a value ≥ 2). maps.md has these swapped.
- **maps.md (tags).** Tags 60..63 also have a spawner in 0x85d64 (0x1e62c, the waiting fare ped). It runs alongside the fare scan 0x52fec.
- **engine.md §4.**
  - +0x3e is the collision half-size (0 = not collidable), and +0x42 is the collision half-height, not max hp.
  - +0x14 is the vehicle lane line (it is the a16 rotation only for projectiles).
  - +0x28 is the vehicle type or ped type.
  - `obj_spawn` returns 0 on failure.
  - The street pool's free test is +0x48 == 0.
- **engine.md "AI".** `enemy_vehicle_think` is at 0x17aa0, and `enemy_spawn_init` (which installs it) is at 0x1759c. Traffic and enemies are the same think.
- **text_audio.md (ENEMY.ENC).** The group words are `{hp, speed, accel, decel, front weapon, rear weapon, unused, unused}`. Vehicle-type f0 is the collision half-size, f4 the half-height and f3 the draw size.
- **names_core `ped_init` comment ("hp 10").** `ped_init` sets hp (+0x46) = 1. The 10 is the collision half-size +0x3e and half-height +0x42. `player_hit_ped` never touches hp: it switches the ped to type 2 with a death state directly (§5.10).
- **§5 corrections found while porting the peds** (checked in the disassembly / data):
  - §5.7 two-part entries: the second part is the next record in memory, which is a **muzzle flash**: 0x856e4[1] (0x855c0) → P1:16 + P3:29(1,−17); 0x856b8[7] (0x855d8) → P3:20 + P3:31(−2,3). Not P1:17 / P3:21.
  - §5.10 `ped_scream`: `sound_play2` ignores its second argument; there is no distance attenuation (weapons_spec §5).
  - §5.10 states 3 and 9: the wall sweep's vector is the record position minus the record position (the record is read twice), i.e. (0, 0). It only reports a wall the body lies exactly on.
  - §5.13 type 8 state 2: when the gunman sequence ends (state 1) the walker returns without drawing the walk; the gunman frame [1] is the only billboard.
  - §5.13 `ped_dodge` also stores the turn in +0x5a (like `ped_wander_turn`), so the kerb check / undo timer straighten it.
  - §5.15 type 13 sequence 0x85980 is `[0,0,0,0,1,1,1,2,2,2]`, end 99.
  - §5.2 the ledge rule also applies to type 2: a body thrown more than 30 units above the ground (state 7) becomes type 14 and screams again.
  - §5.8 the fare spawner 0x1e62c calls `ped_place_on_pavement` without a map lookup, so it uses the cur_road_type left by the previous lookup (usually another actor's cell).
- **names_core `view_heading` 0x9387a.** That label is the dword whose **high** word 0x9387c is the view heading. The low word 0x9387a is a scratch value (|depth|/32 of the current actor, §4.2).
- **§6 corrections found while porting the street objects** (checked in the disassembly; the port is `port/src/game/street_objects.cpp`):
  - `player_collide_objects` 0x26c48: classes without a handler (1, 2, 9, anything above 10, and −1/99 read as unsigned) jump to 0x26d23, the loop's increment. They are **passed over**, so a slot behind them can still react; only the classes 0, 3..8 and 10 end the loop (driving_spec §4.5 said the first overlapping slot always ends it).
  - `player_hit_pushable` 0x4dcc4: `speed_fx` is rewritten from the **halved** speed. The code stores the new speed word, then re-reads dword 0x9381a >> 16 before the `<< 8` (the GUESS "old_speed << 8" is wrong). `player_bump_update(1)`'s argument is ignored: it is one extra bump step.
  - Drone bomb 0x4f07c: the damage is dword 0xa916e >> 16 = word **0xa9170, index 8** (weapons_spec §3.11 is right; §6.3 said index 7 before this correction).
  - Drone bomb, **BUG**: in its first frame `projectile_move_and_hit` finds the drone that dropped it. The drone is in the street pool with radius 16 and state 1, and has moved only one step (fps_div[48], about 20 units, less than 10 + 16); its +0x42 is stale (never set), so the z ranges overlap too. Every tag-53 bomb therefore bursts at once beside its drone. Tag 53 is in no map, so the shipped game never shows it. The port keeps it.
  - Spike strips: `spikes_setup` 0x4e7f4 does not touch +0x34, so the hit cooldown starts at what the init left there: the lane 0..2 for tags 13..18 (after the phase-B fold), the variant 0/1 for tags 21/22/27/28, 0 for extras (a stale value in the original). Harmless (at most 2 frames).
  - Combination tags: `obj_place_in_lane` takes the lane in EDX, which the Watcom callee preserves across the setup call: 0x4e870 places itself in lane 1 (EDX = 1 from the `spikes_setup` call), 0x4ea2c in lane 2 and 0x4e9c8 in lane 0, as the table in §6.2 says. The balloons of tag 23 use `obj_place_in_lane`, not `obj_place_offset3`.
  - Molotov thrower init: the test is `rt != 1 && (rt & 2) != 0` (0x4d11b `xor ch, dh` clears the high byte). All seven tag-39 cells of CITY are on E-W roads (type 2), so **CITY's throwers never appear**; in the other zones 2 of 5 (KCITY, type 1), 1 of 3 (JCITY, type 9) and 3 of 3 (WCITY, type 13) do.
  - `collide_street_objects` 0x15658, class 0: `hp -= 2` takes a still drum (hp 2) to 0, so a vehicle that touches a still drum makes it burst on the drum's next think rather than roll. A rolling one (+0x4c ≠ 0) bursts and costs the vehicle 5. Classes without a case continue the loop, like the cab's.
  - The "wall gun" 0x4e0c8 / 0x4e2e0 (§6.2 unused code, weapons_spec §3.4) has no creator: the only references are the save think table (0x8b2e8 entries 37/38) and 0x4e2e0's own `mov eax, 0x4e0c8`. Not ported; a save holding it stays opaque.

- **§3.4 / §4.10 corrections found while porting the flyers** (checked in the disassembly; the port is
  `port/src/game/vehicle_ai.cpp`, `flying` and `spawn_periodic_flyer`):
  - Tag 38 (0x49894) clears **+0x34** (fly_bob's phase), not +0x54.
  - `enemy_spawn_periodic` 0x48a40: the heading is `atan2_deg(s16(cam.x − o.x), s16(o.y − cam.y)) + 90`, the
    bearing **to** the cab (the same expression as `actor_set_goal`). The placement offset `rand8() << 4` is
    multiplied by 16 again inside 0x2d99c: the angle is the cab heading + rand8()·16 degrees (45 directions,
    multiples of 8 degrees), not + 0..255 degrees.
  - 0x4947c (amode 1) re-dispatches on the amode copy 0x93868, always 1 there: its amode-0 and amode-2
    branches are dead. The writers of +0x64 are 0x14cfe/0x14e80 (`player_hit_vehicle`, 0), 0x1546c/0x1551a
    (walls, 0), 0x15d6d (spinner collision, 3), 0x19aa9 (`knocked`: 4 for types 11/12), the attack-mode code,
    0x48b3f/0x48bcb (periodic, 5), 0x48d53 (tag 48, 0), 0x491fe (circle → 3/4), 0x493c5 (attack → 4) and
    the dead branches of 0x4947c. So amodes 1 and 2 are never set in the shipped game.
  - Fly away (amode 4) ends with `obj_set_think_self(street_slot_idle)`, which does not clear the spawn
    cell's bit 7: a tag-48 flyer that flew away does not come back while the map is loaded (unless the
    distance despawn released it first).
  - `player_hit_vehicle` 0x14a6c has no type test: a flyer low enough to touch the cab (attack runs sink to
    −70, crash dives) reacts like a car. Ahead and still: state 8, then `knocked` sends it off in amode 4.
    Ahead and crossing: state 8 as well. Ahead and head-on, behind, or beside: state 19, whose back-off
    then U-turns into state 5/2 or cruises on in state 19; the flight code no longer runs for it (a quirk;
    the port keeps it). Ahead going the same way: only the speeds change.
  - State 22 is dispatched to 0x48e8c for any type. JCITY's tag 48 is group 5 = type 5 (MAKOCAM), a ground
    vehicle: it follows the ground (z_follow) but runs the patrol, spinning on the spot and firing plasma
    bolts at a near cab. KCITY's (type 13, FALC) bobs.
  - The bolt's speed (0x4969c) is `trunc(sqrt(dx² + dy²) · (1/7))` (fsqrt, the double 1/7 at 0x83300,
    `__CHP` 0x53ce2, fistp), dx/dy from the bolt to the cab with 32-bit squares. The bolt moves
    `fps_div[speed]` a frame; speeds above 319 (bolts from the patrol more than ~2240 units away) read past
    `fps_div_table` into the object table. The port extends the formula.

### 8.2 Name cross-reference

This spec uses the names in `tools/names_actors.txt`. `tools/names_weapons.txt` and `names_fares.txt` name many of the same addresses differently; the address is always authoritative.

| addr | this spec | names_weapons / names_fares |
|---|---|---|
| 0x13460 / 0x13614 | mission_spawn_hover_boss / ped_hover_boss | mission_setup_flyboss / boss_hover_think |
| 0x15658 | veh_collide_street_objects | enemy_collide_objects |
| 0x15c34 | veh_vs_veh_collision | enemy_vs_enemy |
| 0x18154 | vehicle_draw | enemy_vehicle_draw |
| 0x18cac | vehicle_draw_fire | fire_draw |
| 0x197a4 | vehicle_despawn_check | enemy_despawn_far |
| 0x1eb64 | veh_driver_bails | enemy_wreck_eject_driver |
| 0x1eca0 | toilet_eject_ped | toilet_last_flush |
| 0x1edb8 | ped_spawn_doomed_walker | enemy_ooc_eject_driver |
| 0x20f44 | mission_target_destroyed | kill_count_dec |
| 0x21440 | obj_to_view_coords | enemy_xform_to_view |
| 0x214c4 | actor_rel_to_cab | enemy_rel_to_player |
| 0x21968 / 0x21d8c / 0x22258 / 0x22b2c / 0x22fbc | enemy_fire_shell / enemy_fire_spin_shot / enemy_fire_missile / enemy_fire_tracer / enemy_drop_walker | spawn_fireball / spawn_dropped_mine / spawn_missile / spawn_tracer / spawn_walking_mine |
| 0x227d8 / 0x2265c | veh_fire_front / veh_fire_rear | enemy_front_fire / enemy_rear_fire |
| 0x3dbdc | vehicle_state_destroyed | enemy_wreck_dispatch |
| 0x469b8 | actor_turn_toward | heading_step_to_target |
| 0x46ae0 | actor_set_goal | (none) |
| 0x482c8 / 0x48694 / 0x4879c | veh_hit_reaction / vehicle_destroy / veh_state_dying | enemy_damage_check / enemy_destroy / enemy_out_of_control |
| 0x48e8c | veh_state_flying | enemy_boss_state |
| 0x49c40 / 0x49e58 | targ_turret / targ_fire | enemy_turret_vehicle_aim / enemy_turret_vehicle_fire |
| 0x4c8e0..0x4cbf0 | hangbomb_* / balloon_* | cityobj_pole_* / cityobj_post_* |
| 0x4ccd4 / 0x4cf18 | barrel_think / barrel_setup | cityobj_pushable_think / _setup |
| 0x4cf98 / 0x4d0e8 / 0x4d2a0 | molotov_thrower_think / tag_molotov_thrower_init / molotov_think | rooftop_dropper_think / _setup / thrown_obj_think |
| 0x4d778 / 0x4d8b0 / 0x4db28 | turret_fire_bolt / turret_spawn / turret_bolt_think | citygun_fire / citygun_spawn / citygun_bullet_think |
| 0x4e370 | enemy_tracer_think | tracer_think |
| 0x4ecdc / 0x4edf0 | drone_think / tag_drone_init | bomber_think / bomber_setup |
| 0x4f1fc / 0x4f3b4 | wallgun_think / wallgun_spawn | missile_launcher_think / missile_launcher_setup |

---------------------------------------------------------------------------------------------------
## 9. Port checklist

1. **Object table.** 50 records with the groups of §1.1 and street pool = slots 10..29. Zero a record on spawn, then apply the documented initialisation. Where a stale field is visible, the section says so; the recommendation is 0, with tint −1 for peds.
2. **Frame order.** `spawn_dispatch`, then thinks for slots 0..49 in order (a think set on a higher slot runs this frame), then render. At most 40 billboards per frame, in slot order.
3. **Spawning.**
   - The 5-phase dispatcher.
   - The probe row 5 cells ahead, with the 21-step column sequence.
   - Map tags via the 0x85d64 table, using cell bit 7 as "spawned".
   - Ambient traffic (pool 0..9) and ambient peds (pool 10..19), gated by TRIGDAT bits 0 and 1.
   - Periodic flyers (PCITY, JCITY) and the trigger-zone turrets.
4. **Despawn.** Chebyshev distance of more than 5 cells (more than 3 for wrecks). Release clears the tag cell's bit 7, so tag objects respawn.
5. **Vehicles.**
   - ENEMY.ENC groups pick type, hp and speed (§3.3, §3.6).
   - AI: §4. Road following uses COLLDAT plus the junction table, right-hand lanes at 176/336 within the cell, the turn window ±164, turn rates from 0x8428c, and the speed controller.
   - Collisions use the mass exchange. Attack sub-modes call the fire functions.
   - Drawing: the 16-sector view selection with mirroring, and the composite part tables (§3.8, §3.10).
6. **Peds.**
   - Types and states: §5.3, §5.13-5.15. Pavement lines: §5.4.
   - 8-view, 4-phase walk drawing (§5.7).
   - Run-over outcomes and death chains (§5.10). The corpse sinks and despawns.
7. **Street objects.** §6.3 gives each object's fields, think and cab-hit handler. Spike phases are global. The turret sweep tables are in §6.3.
8. **Use `rand8` (Appendix A)** wherever the original does. Many behaviours depend on its fixed 256-byte cycle; for example, `rand8() % 3` patterns repeat every 256 calls.
9. **Original quirks** (reproduce for faithfulness, or fix deliberately):
   - Vehicle "car ahead" tests use the **player's** view rotation (§4.2).
   - The overtake latch 0x84288 is never cleared (§4.4.1).
   - The cell-centre `&0xff` bug for cells ≥ 128 (§4.7).
   - The flying `hdg -= 360` drift (§4.10).
   - Peds inherit stale fields (§5.1). The road-type-16 rule sets ped state 23 (§5.2).
   - Trigger zones can spawn duplicate turrets (§6.3).
   - The stray 21st probe (§2.2).
   - Map lookups are not bounds-checked: treat off-map cells as 0.

---------------------------------------------------------------------------------------------------
## Appendix A. `rand8` table (0x8aa7e, 256 bytes, hex)

```
b4 88 94 4a 4d c6 03 c2 d0 b5 0b 69 dc ca 5f f6 df 0e f3 5d 86 c4 0d 97 77 4c 9f a5 43 47 d4 d3
96 fc e9 3a b1 fa 3e 1b ff ad 04 93 19 1a cc 48 4b 61 f2 66 29 68 b6 53 a2 35 2f 95 14 75 e7 42
c9 60 eb a1 a0 6d 8f d5 05 8b ea 6e 80 83 76 5a 67 45 0f 63 7d 27 79 41 8a 28 f0 a7 81 c8 c0 98
12 54 20 00 89 a8 31 74 5b 26 ed 87 16 c1 18 2b 71 ac 17 07 52 3c 7b 57 34 dd f5 1d ec 9e 59 7a
38 fe 21 58 8c d8 b8 56 7e 2d 6c 82 ae e2 5e 39 e0 30 af bf 9d ce 33 f4 10 cb 1e 2c 0c 37 be 46
cd b2 6a bc f1 1f 13 f9 65 23 84 f7 8e e8 70 b3 7f 2a a4 d9 e5 c5 72 9c ee de d7 cf bd 4f fb 99
1c e6 3b 32 2e fd 78 01 49 e4 d2 02 ba 25 55 73 90 92 d6 b9 aa e3 9b 44 db 6b c7 0a 9a bb 09 a9
50 c3 a6 11 3f d1 4e 8d 7c 6f da 51 22 b7 f8 08 36 3d 40 91 64 85 15 e1 62 5c ab b0 24 ef 06 a3
```

`rand8()`: `i = (i + 1) & 0xff; return table[i]`. The index is word 0xa1664 and starts at 0 in BSS, so the first value returned is 0x88. It is a permutation of 0..255, so `rand8()` cycles with period 256. The index is not reset on level start.
