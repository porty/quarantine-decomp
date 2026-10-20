# Quarantine fares, missions, overview map and level progression: implementation spec

This covers everything between "a pedestrian waves at the cab" and "the ending plays": fare spots, pickup,
the passenger dialogue on the overview map, destinations, fare money and time, drop-off, missions (all 11
types), the mission state machine, the exit terminal and passwords, the SCITY tunnels, game over, the
ending, money, and the state a save game has to keep.

- Addresses are linear addresses in SKIPIT.EXE (code 0x10000+, data 0x80000+). "word X" is the s16 at X.
  Ghidra often shows word X as `DAT_(X-2)._2_2_` or `dword(X-2) >> 16`; every address below was checked
  against the disassembly (`tools/core_funcs.py dis`).
- New names: `tools/names_fares.txt`. Related specs: `driving_spec.md` (speed units, §6.1 bay doors),
  `cockpit_hud_spec.md` (§3.7 fare meter, §3.11 compass and labels, §3.16 porthole, §5.1 ticker),
  `text_audio.md` (file formats), `maps.md` (tags, KEMOMAP, district offsets), `engine.md` (main loop).
- Dialogue text is not copied here. `out/text/fares_readable.txt` lists every record with its role; FARE.ENC
  record numbers are 1..80, mission records are `[-k]` in that file.
- **GUESS** marks things not proven from code. **BUG** marks original behaviour a port may want to keep for
  faithfulness.

Units:

| unit | meaning |
|---|---|
| game second | `game_seconds` 0x933f4 = timer ticks × 5/91, i.e. real seconds. `per_second_update` and the mission clock act once each time it changes. |
| map frame | one iteration of the overview-map loop. Each iteration waits for one VGA retrace (`wait_vretrace` 0x35e98 inside `map_draw_frame`), so **70 Hz**. |
| cell | 512 world units. `cell = world >> 9` (or C division by 512; positions are positive). |
| speed | word 0x9381c (`driving_spec.md` §3.1); top speed ≈ 544. |
| rand8() | 0x41460: `idx = (idx+1) & 0xff; return table_0x8aa7e[idx]` (0..255, word 0xa1664 = idx). |
| rand() | Watcom LCG 0x537bc (`engine.md`). |

---------------------------------------------------------------------------------------------------
## 1. Fares

### 1.1 Fare spots and fare pedestrians

Map cells with tag (cell >> 10) **60..63** are fare spots (`maps.md`). All four tags use the same spawn
template, `fare_ped_spawn` 0x1e62c (`SPAWN_TABLE[60..63]`, variant 0). The tag value itself does not change
behaviour (the map-scan record type tag−55 = 5..8 is stored but never used; the names "PICKUP ZONE 1..5" at
0x8c7c8.. are never shown, **GUESS**: planned).

Spawning goes through the normal tag spawner (`map_tag_spawn_actor` 0x253e8): when `spawn_dispatch` probes a
cell near the cab whose tag is non-zero and whose bit 7 is clear, it takes a free street-pool slot (10..29),
stores the cell pointer in obj+0x6c, sets bit 7 of the cell, and calls the template:

```
fare_ped_spawn(slot):                                  // 0x1e62c
    if (word 0x938dc == 0) return                      // fares disabled (see 3.2 / 4.1)
    ped_init(slot, behaviour = 10)
    obj[slot].substate(+0x48) = 2
    sub_1e210(slot)                                    // pedestrian look (ped code)
    obj[slot].+0x34 = (rand8() % 8) * 2; +0x36 = 0; +0x38 = 0   // look/frame base, pose, pose timer
```

No spawning at all happens while `player_state` (0x9393a) ≠ 2, in zone 5 (SCITY), in zone 2 while mission
state ∈ {1,5,6,8,9,10,11}, or in zones 3/4 while mission state = 5 (`spawn_dispatch` 0x25240, table 0x25200).
A fare ped that leaves the active area is despawned by the generic ped code (`ped_think` → `sub_1c9dc` ≠ 0 →
`obj_despawn_release_cell` 0x19e58, which clears bit 7 of the spot cell, so the spot can spawn again).
Every despawn of a fare ped (decline, completion, a passenger already aboard) re-arms its spot the same way.

`ped_think` behaviour 10 dispatches on the sub-state:

```
fare_ped_hail(slot):  // sub-state 2, 0x1f918
    animate: if (--obj.+0x38 < 1) { obj.+0x38 = 10; obj.+0x36 ^= 1 }   // wave, 10 frames per pose
    drawlist_add_ex(0x81, sprite_table_0x85638[obj.+0x36 + obj.+0x34], ...)
    if (passenger_aboard) obj_despawn_release_cell()   // only one fare at a time
    if (cab_cell_ptr 0x93310 == obj.spawn_cell(+0x6c)) {         // the cab drives INTO the spot cell
        sound_taxi_hail()                              // 0x4ab7a: r = rand8()%4; sound(r<3 ? 0x18+r : 0x2a)
        hud_ticker_set_if_idle(8)                      // "PASSENGER PICKUP"
        fare_elapsed (word 0x934fe) = 0
        fare_limit   (word 0x93500) = rand8() % 10 + 30            // 30..39 s
        word 0x934fc = 1                               // written, never read
        k = progression_next_mission()                 // 3.1
        fare_mission_k (word 0x938ec) = k
        fare_selector (word 0x93508) = (k == 0) ? rand() % 80 + 1 : -k
        obj.substate = 3
    }

fare_ped_wait_board(slot):  // sub-state 3, 0x1fa7c
    same waving animation and draw
    target_pickup_ping (word 0x937ae) = 1              // HUD: label PICK UP, arrow to the ped (cockpit_hud_spec 3.11)
    if (!passenger_aboard) { target_x 0x93490 = obj.x; target_y 0x9348c = obj.y }
    if (cab_cell_ptr == obj.spawn_cell && abs(speed) < 10) {
        fare_ped_slot1 (word 0x938ca) = slot + 1
        fare_ready_to_board (word 0x938da) = 1
    } else fare_ready_to_board = 0
```

The ped stays on its spot (**GUESS**: its move speed is 0; not traced). Note that the timer starts when the cab first enters the spot cell,
not when the passenger boards.

**Boarding** happens in `game_key_commands` 0x2cb64, first thing every frame (no key needed):

```
if (fare_ready_to_board && !passenger_aboard) { screen_request = 2; overview_map_screen(1) }
fare_ready_to_board = 0
```

The flag is set by the ped (slot ≥ 10) after the player slot ran, so boarding happens the frame after the cab
stops in the cell. There is **no T/accept key**; acceptance is the Y/N question on the map (§1.3).

Dead code: 0x45418 is an older fare-ped think (sets the fare timer, then think = 0x453e4 which sets 0x938da
when the cab is in the spot cell). Nothing references 0x45418.

### 1.2 What kind of fare

`fare_selector` > 0: regular passenger, FARE.ENC record `sel` (1..80, `load_fare_strings(sel)` skips `sel`
0x7a bytes). `fare_selector` < 0: mission, FARE<zone>.ENC record `-sel` = 2m+1 (A text) or 2m+2 (B text).
Progression rules are in §3.1. `mission_type` (word 0x9390e) = 0 for regular fares.

### 1.3 Pickup on the overview map

`overview_map_screen(1)` (§2) runs the pickup dialogue. On entry with `fare_ready_to_board` ≠ 0 and no
passenger:

```
passenger_aboard (word 0x88c4c) = 1;  mode = 1;  map_dialog_state (word 0x938d6) = 2 ("offer")
sound_play(0x1c)                                       // cardoor
load_fare_strings(sel)  -> fare_strings[0..5] (0xa9be0)
if (sel < 0) {
    mission_type = hexdigit(str0[0])                   // c >= 'A' ? c-0x37 : c-0x30
    load_missil_script(hexdigit(str0[1]))              // 3.2
    fare_value (word 0x938e8) = word 0x93148           // MISSIL payment
} else mission_type = 0
choose destination (1.4), fare value and time (1.5)
draw the passenger picture on the map (1.9)
```

The six strings and when they are shown (all on the map panel text window, §2.3, MAPICONS font page 0,
typewriter 1 char per map frame):

| index | ptr | regular fare | mission | shown when |
|---|---|---|---|---|
| 0 | 0xa9be0 | request | offer (first 2 chars = code, skipped) | `map_dialog_state` 2, `map_answer` 0 |
| 1 | 0xa9be4 | declined | declined | answer = 8 (N) |
| 2 | 0xa9be8 | accepted | briefing | answer = 7 (Y) |
| 3 | 0xa9bec | chat while riding ("running late" in the old notes) | info / "CONTENTS:" | M key with a passenger aboard (state 4) |
| 4 | 0xa9bf0 | thanks (on time) | success | state 3; for types 5/11: `drop_result` == 2 |
| 5 | 0xa9bf4 | angry (late) | failure | state 6; for types 5/11: `drop_result` ≠ 2 |

Question and answer (`map_input` 0x51538, only while state = 2 and answer ∉ {7, 8, <0}):

- **Y** (scancode 0x15), **Space** (0x39) or **Esc** (0x01) → `map_answer` (word 0x938cc) = 7, frame counter = 0.
- **N** (0x31) → answer = 8, frame counter = 0.
- The prompt is drawn once at entry: "Y" (page 1) + "ES" (page 0) at (190,9), "N" + "O" at (190,19).
- While the offer is pending, DIST and FARE are shown (§2.3).

After the answer, the response string is typed. When the frame counter exceeds **420** map frames, or the
player presses Space/Esc (skips the wait), the answer is executed (0x511d0):

```
despawn the fare ped (slot fare_ped_slot1-1)
if (answer == 8) {                                     // declined
    mission_state = mission_type = fare_ready_to_board = fare_ped_slot1 = map_dialog_state = 0
    passenger_aboard = 0;  fare_selector = 0;  word 0x8c724--   (unused counter)
    // NO progression call: a declined mission is offered again later (3.1)
} else start_job(mission_type)                         // 3.3; regular fare: mission_state = 0,
                                                       // target_kind = 2, label 9 "DROP OFF"
screen_request = 0;  map_answer = -1                   // leaves the map
```

### 1.4 Destination

Chosen at the offer (only when state = 2), by `mission_type` (jump table 0x501f8). `ox, oy` = district offset
of the zone in map pixels (`word 0x8c710 + 4*zone`, `word 0x8c712 + 4*zone`: CITY (253,85), KCITY (98,205),
PCITY (396,30), JCITY (57,90), WCITY (96,282)). "Global" coordinates are world + offset·256.

| type | destination |
|---|---|
| 0 (regular), 2, 4 | random fare spot, below |
| 1 HIT CAR | centre of spawn entry 0's cell: `gx = sx*512 + 256 + ox*256` (sx = word 0x9314c, sy = word 0x9314e) |
| 7 PACKAGE | rect corner cell (x1, y1): `target = (x1*512, y1*512)`, `gx = x1*512+256+ox*256`; **arrival cell** `fare_dest_cell_ptr = &map[y1*W + x1]` |
| 3,5,6,8,9,10,11,12,13 | rect centre cell: `cx = (x1+x2)>>1, cy = (y1+y2)>>1`, `target = (cx*512+256, cy*512+256)` |

`map_dest_gx/gy` (0x932cc/0x932d0) and `fare_dest_gx/gy` (0x9350c/0x93510) both get the global point;
`target_x/y` (0x93490/0x9348c) get the local point (global − offset·256). For types other than 0/2/4/7,
`fare_dest_cell_ptr` keeps its old value (it is not used for them).

Random fare spot (types 0, 2, 4), 0x50985:

```
do {
    rec = map_scan_fare_tags()                         // 0x52fec, below
    gx = rec.x; gy = rec.y                             // cell*512 + offset*256 (cell corner)
    dest_cell_ptr = &map[(gy/512 - oy/2)*W + (gx/512 - ox/2)]      // = the spot cell
    dx = cab_x/512 - (gx/512 - ox/2);  dy = cab_y/512 - (gy/512 - oy/2)
    d  = trunc(sqrt(dx*dx + dy*dy))                    // x87 fsqrt + __CHP (truncate)
} while (d >= 50 || d <= 7 || dest_cell_ptr == cab_cell_ptr)        // d in 8..49 cells
target_x = gx - ox*256;  target_y = gy - oy*256        // cell corner, local
fare_dest_cell_ptr = dest_cell_ptr

map_scan_fare_tags():                                  // persistent cursor ptr 0x93304, x 0x932fc, y 0x93300
    loop {
        do { ptr++; x++; if (x >= W) { x = 0; y++; if (y >= H) { y = 0; ptr = map } } }
        while ((*ptr >> 10) < 60)
        if (rand8() <= 19) break                       // accept 20/256 of the spot cells passed
    }
    rec (0xa9c28) = { type = tag-55, zone, x = x*512 + ox*256, y = y*512 + oy*256, rnd = rand8()%19+1 }
```

The cursor is reset to (0,0)/map start by `level_start` 0x2b704. If the zone has no fare spot more than 7 and
less than 50 cells away the loop never ends (does not happen in the shipped maps, **GUESS**).

### 1.5 Fare value and time limit (offer only)

```
d = trunc(sqrt(dx*dx + dy*dy)) of cab cell vs destination cell     // stored in fare_distance word 0x938ce
if (mission_type not in {2, 3, 5}) {                   // regular fares AND missions of type 1,6..13
    base = fare_rate_per_cell (word 0x88c4e) * d
    fare_value = base + ((rand8() & 15) - 7) * base / 256          // C division (toward 0): -2.7%..+3.1%
}                                                      // types 3 and 5 keep the MISSIL payment (500/1000)
fare_limit += fare_time_pct (word 0x937a0) * (d*11/10) / 100       // all C integer divisions
if (zone == 4 && word 0x938dc < 20) fare_limit = fare_elapsed + 600 // final mission of the last zone
```

Per-zone values (GAME.ENC words 173..182, copied by `init_animated_blocks` 0x45340 at every level start from
0xa9174/0xa917e):

| zone | 0 OLD KEMO | 1 DOWNTOWN CORE | 2 PARKLANDS | 3 PROJECTS | 4 WHARF |
|---|---|---|---|---|---|
| `fare_rate_per_cell` ($ per cell) | 20 | 15 | 15 | 30 | 40 |
| `fare_time_pct` (% of 1.1 s per cell) | 70 | 140 | 55 | 90 | 100 |

So a regular fare is worth 8..49 cells × rate ($120..$1960), and the limit is (30..39) + pct·1.1·d/100
seconds, counted from the moment the cab entered the spot cell. Cash starts at $10.

Mission jobs add time at acceptance: GANG JOB +30 s per enemy, FLY BOSS +30, MAD MOB/ZOMBIES/FOOTBALL/ZOO +60
(§3.4).

### 1.6 During the ride

- HUD (cockpit_hud_spec §3.7): the money box shows `fare_value` and the timer shows `fare_limit −
  fare_elapsed` (MM:SS countdown, red).
- `per_second_update` 0x53108, every game second, **unconditionally** (with or without a passenger):

```
fare_elapsed++
if (fare_elapsed > fare_limit) { fare_value = max(0, fare_value - 10); fare_elapsed = fare_limit }
```

  So being late costs $10 per second down to 0. There is no other penalty or bonus (no damage or roughness
  penalty; "2 MINUTES FOR ROUGHING" and the tips mentioned in the texts are not implemented).
- Compass: target_kind 2, `mission_state` 0 → arrow to `target_x/y` (the destination cell's corner for
  random spots), label 9 DROP OFF.
- **M** key: map in browse mode with the passenger aboard → state 4, string 3 is typed, destination marker
  shown (§2.4).
- **E** key (`game_key_commands` 0x2cde0), passenger aboard:
  - if `mission_state` ∈ {2, 3, 7} (package/bomb jobs): if `package_tossed` (word 0x8e9c8) == 0:
    sound 0x26, `package_toss` 0x3224c, `cockpit_clear_porthole`, ticker 6 "PACKAGE EJECTED." (§3.5).
  - otherwise: sound 0x26 (eject3), ticker 14 (blank), arrows dimmed, label 0, `passenger_aboard` = 0,
    `passenger_eject` 0x1e720 (the passenger is thrown out as a running pedestrian, behaviour 2 sub-state 5,
    speed from the cab), `cockpit_clear_porthole`, `mission_state` = 0, `target_kind` = 0. No money, no
    progression change, `mission_type`/`fare_selector` keep their values. Ejecting a mission passenger
    abandons the job silently (the same A/B text comes back).
  - E with no passenger: if no pickup ping, arrows dimmed and target_kind = label = 0.

### 1.7 Arrival (drop-off)

Regular fares (type 0) and PACKAGE (type 7) only, in `game_key_commands`:

```
if (passenger_aboard && (mission_type == 0 || mission_type == 7)
    && cab_cell_ptr == fare_dest_cell_ptr && abs(speed) < 10 && knockback_mag (0x938f8) == 0)
    { screen_request = 2; overview_map_screen(1) }
```

So "arrived" means: inside the exact destination cell (512×512 units), nearly stopped, not being knocked
back. All other mission types end through the mission state machine (§3.4), which opens the map itself.

On entry in mode 1 with a passenger and no boarding flag:

```
if (fare_dest_cell_ptr == cab_cell_ptr && map_dialog_state != 2) {
    if (fare_limit - fare_elapsed < 1) { map_dialog_state = 6; if (fare_mission_k) fare_value = 0 }   // late
    else map_dialog_state = 3                                                                          // on time
} else if (fare_dest_cell_ptr != cab_cell_ptr) map_dialog_state = 4
```

(`mission_active_update` sets `fare_dest_cell_ptr = cab_cell_ptr` just before, so missions always take the
3/6 branch.)

### 1.8 Payment and completion (states 3 and 6)

Every map frame while state is 3 or 6 (0x50f28):

```
target_kind = 0
if (fare_value >= 5)      { cash += 5; fare_value -= 5; panel_redraw = 3 }
else if (fare_value != 0) { cash += 1; fare_value -= 1; panel_redraw = 3 }
// 0x50f9d: "cmp cx, 25000" with no branch -> the cash cap is NOT enforced (BUG/dead code)
limit = (word 0x938dc < 20 && mode == 1) ? 1800 : 420                  // map frames
if (frame > limit || screen_request == 0) finish()
```

Space/Esc during states 3/6 sets the frame counter to 0x1a5e0 (skip) unless this is the final mission
(`word 0x938dc` < 20) and fewer than 300 frames have passed. **Skipping finishes on the next check, so any
part of `fare_value` not yet transferred is lost** (BUG; $5 per frame needs ≤ 392 frames for $1960).

```
finish():                                              // 0x50fd4
    final := (word 0x938dc < 20 && mode == 1)
    if (mission_type == 5 || mission_type == 11) {     // BOMB JOB / PACKAGE(B)
        if (drop_result == 2) { if (final) word 0x938dc = 0; progression_fare_done(); missions_completed++ }
        // else: no progression call at all (same mission, same A/B text again)
    } else if (fare_mission_k != 0 && state != 6) {    // mission success
        if (final) word 0x938dc = 0
        progression_fare_done(); missions_completed (word 0x938e2)++
    } else if (state == 6) progression_mission_failed()   // regular late fare: no-op (selector > 0)
    else progression_fare_done()                       // regular fare on time
    mission_type = 0
    despawn the fare ped (slot fare_ped_slot1-1)       // normally already gone
    fare_ready_to_board = fare_ped_slot1 = map_dialog_state = 0; word 0x934fc = 0
    passenger_aboard = 0; screen_request = 0 (leave map); word 0x8c724--; dword 0x93504 = 0
```

Consequences:
- A late regular fare pays what is left of the meter but does **not** count toward the next mission.
- A late mission (fare timer at 0 when the map opens) pays 0, shows the failure text and sets the B flag.
- `mission_state` is not touched here. It is already 0 for jobs that end through state 99, but after a PACKAGE (type 7) delivery it **stays 7** until the next accepted fare overwrites it (harmless: target_kind is 0).

### 1.9 Passenger picture

- **On the map (offer)**: `passenger_random_appearance` 0x44d40 picks the BODA parts (word 0xa9150 =
  "sassy version" switch):

| var | normal | sassy (rand()&3 = case) |
|---|---|---|
| 0xa915e body frame | rand()%4 | same |
| 0xa9158 | rand()%16 | same |
| 0xa915c | rand()%45 | same |
| 0xa915a | rand()%14 | c0: −1, c1: rand()%14, c2/c3: rand()%3+11 |
| 0xa9154 | rand()%6 | c0: rand()%6, c1: −1, c2: rand()%6, c3: −1 |
| 0xa9152 | rand()%13 | −1 |
| 0xa9156 | rand()%7 | same (not set when the switch hits no case, impossible) |

  `boda_draw` 0x44ee0 draws, all with frame `a915e`, transparent, at (x,y) on the 640-wide map:
  boda1, boda(a9158+2), boda(a915c+18), [boda(a915a+63)], [boda(a9154+77)], [boda(a9152+83)], boda(a9156+96)
  (bracketed layers skipped when −1).
  Position: `mx = (dest_map_x + cab_map_x) >> 1`, `my = (dest_map_y + cab_map_y) >> 1` (map pixels =
  world/256 + district offset). Clamp: if mx−160 > 319 → mx = 479; if mx−160 < 0 → (BUG) the scroll x word
  0xa9c98 = 160 instead of mx; if my−90 < 60 → my = 150; if my−90 > 280 → my = 370. Portrait at
  (mx+90, my−90). For types 5, 7, 11 the PACK sprite ([0x8e8a4]) is also drawn at (mx−50, my−90).
  The picture is drawn only in mode 1. Outside the offer (arrival, end of a job) the saved parts are redrawn,
  except that with `mission_state` == 7 (PACKAGE arrival) the look is re-randomised first (quirk).
- **Porthole**: when the map closes with a passenger aboard, the BODA portrait is drawn at (0,0) and a 40×45
  block from x = 8 is grabbed into [0x9334c] (`vga640_grab_rect` 0x4f734); `cockpit_draw_porthole` then
  shows it, or WAYP2 ring + MONI ([0x8e8a0]) for types 5/7/11 (cockpit_hud_spec §3.16).
- **Sprites**: `load_passenger_sprites` 0x2c898 (called on map entry and at level start) loads
  MONIxxxx (porthole picture, 0x8e8a0), PACKxxxx (map picture, 0x8e8a4) and TOSSxxxx (3D thrown object,
  0x8e8a8) with `idx = word(0x86e54 + zone*0x2c + m*4)` (m = next mission number), file number idx+1;
  −1 = keep the previous sprites. `passenger_sprite_idx` (word 0x864e0) = idx; 2 and 12 are bombs.

| zone \ m | 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 | 8 | 9 | 10 |
|---|---|---|---|---|---|---|---|---|---|---|---|
| 0 | 6 | − | 2 | − | − | 2 | − | | | | |
| 1 | 0 | 3 | 2 | − | 1 | − | − | | | | |
| 2 | − | 5 | − | 4 | − | − | − | − | − | | |
| 3 | 7 | − | − | 2 | − | − | 8 | − | 9 | − | 2 |
| 4 | 10 | − | 2 | − | 2 | − | 11 | 12 | | | |

---------------------------------------------------------------------------------------------------
## 2. Overview map screen (`overview_map_screen(mode)` 0x50260)

Callers: M key (`game_key_commands`, mode 0; blocked in zone 5 and when mission_state = 99), boarding and
arrival (mode 1), `mission_active_update` (mode 1, end of a job), `bay_sequence` for bay type 2 (mode 1; no
door has type 2, dead), `game_main` screen_request 2 (mode 1).

### 2.1 Entry

```
fopen_wait_cd("q.exe")                                 // CD check
a9c54 = a9c58 = 0 (typewriter ptr, selected icon);  map_answer = 0;  saved_zone 0xa9c8c = zone
map_dialog_state = 0
if (mode == 0) { pickup_mode a9c94 = 0; result = -1; if (passenger) state = 4 }
else { pickup_mode = 1; result = 99
       if (fare_ready_to_board) { if (passenger) state = 1 /*dead*/ else { passenger = 1; result = 1; state = 2; sound 0x1c } } }
if (passenger) load strings / mission type / MISSIL (1.3)
panel_redraw a9c8e = 1;  a9c08[0..15] = 1 (unused)
arrow autorepeat off; fade out game palette 0x92dc0
VGA: split off; logical width 640 (CRTC 0x13 = 80); split line 160 (rows 0..159 scroll, rows 160..199 = VRAM offset 0)
KEMOMAP1..4.ZZZ -> the four 320x200 quadrants of a 640x400 planar screen (palette 0x92ac0 from kemomap1)
district highlight: for i in [lo, hi) of word pair 0x8c730+4*zone: set palette entry i to (r,g,b) =
    words (0x8c744,0x8c746,0x8c748) + 6*(i-lo)      // (17,25,20) (23,31,22) (0,19,48) (5,38,0) (36,22,0) (0,23,33)
    ranges: zone0 230..235, zone1 224..229, zone2 236..241, zone3 242..247, zone4 248..253
scroll = (0, 100); if (mode 0) jump-scroll to the cab (2.4)
load_passenger_sprites();  MAPICONS.SPR -> [0x9339c]
icon list = load_bay_dat(zone) (BAY<zone>.DAT) at [0x9331c]; count word 0x8c726; draw icons (2.2)
if (state == 2) draw "Y"+"ES" at (190,9), "N"+"O" at (190,19)
else if (result >= 0 && passenger) arrival check (1.7)
if (result >= 0 && state == 2) destination, fare, time (1.4, 1.5)
map_draw_frame() once; if (result >= 0) passenger picture (1.9)
fade in palette 0x92ac0
```

### 2.2 Screen layout

The visible screen is 320×200:
- Rows 0..159: a 320×160 window into the 640×400 map (start address = y·160 + x/4, pel pan = x & 3).
- Rows 160..199: VRAM rows 0..39, x 0..319 of the map = the **panel** (top 40 rows of KEMOMAP1, art: "MONEY
  TOTAL" box x≈0..45, black text window x≈46..213, "DIST./FARE/TIME" box x≈215..275, legend x≈275..319).
- VRAM rows 0..39, x 320..639 (top of KEMOMAP2, never scrolled into view because scroll y ≥ 40) is a
  **scratch area**: text is printed there and then copied into the panel.

Map coordinates: `map_x = world_x/256 + ox`, `map_y = world_y/256 + oy` (scale words 0x8c700/0x8c708 = 1/256).

MAPICONS.SPR frames: 0..58 font page 0 (char c → c−0x20), 59..117 font page 1, 120..127 cab arrow (8
directions), 128..131 bay icons, 135 cursor (32×23), 137 destination marker (16×16).

Drawn content:

| item | how |
|---|---|
| bay icons | at load: for each record with type < 5, frame 0x7f+type at (map_x+2, map_y+2), opaque (`mx_blit640`). Types: 1 REPAIR, 2 EXIT, 3 WEAPON (BAY%d.DAT, 40-byte records {s16 type, s16 zone, s32 global x, s32 global y, ..., s16 +0x24 rnd}). |
| cab arrow | every frame, transparent: frame 120 + `table_0x8c768[((heading_deg)+22) % 359 / 45]` (= [4,3,2,1,0,7,6,5]) at (cab map_x, cab map_y). heading_deg = word 0x8ec90 >> 4. Redrawn in place every frame. |
| cursor | when panel_redraw ≠ 0: restore the previous 20×20 background, save 20×20 at (sx−3, sy−3), draw frame 135 at (sx−3, sy−3). (sx, sy) = selected icon's map position, or the cab's. |
| destination marker | every frame when a passenger is aboard and state ∉ {3,6,9}: frame 137 at (tx−16, ty) and a label at (tx−76, ty+16): "TARGET LOCATION" (types 1, 5, 12), " GROUP LOCATION" (3), "HUMAN TARGET LOCATION" (4, at tx−100), "DROPOFF POINT" (others, at tx−68). (tx,ty) = map position of `target_x/y`, or of actor `mission_target_obj` when type = 1 and it is ≥ 0. Type 2 adds a second marker at rect corner (x1,y1) with "   TARGET DESTINATION". For every type ≠ 1 this code sets `mission_target_obj` = −1 (BUG for FLY BOSS: the compass and BOSS STRENGTH lose the boss after the map was opened). |

Panel (`map_draw_panel` 0x523ac), all text in MAPICONS font, 4 px per char, 7 px per line:

| element | position | content |
|---|---|---|
| cash | (8,20) page 1, after blanking (8,19) 24×7 | "$%d" cash (word 0x93926); redrawn when panel_redraw ≠ 0 (3 = cash only) |
| text window | typewriter from (52,5), 28 columns, 5 lines; blanked by copying 120×32 from scratch (516,0) to (52,4) | dialogue strings (1.3) |
| place (browse) | printed in scratch (320,5/13/21), then slid in: a 140−s wide strip copied to (s,4) for s = 136, 132, ..., 48 (one step per frame) | "CURRENT LOCATION" when nothing selected; else place name (0x8c7b4[type]: REPAIR BAY, EXIT BAY, WEAPON BAY), district name (0x8c7dc[zone]), "RELATIVE DISTANCE: %d.%d" with d/100, d%100 (d = trunc distance in cells; note "0.23" for 23 cells, unlike the "2.3KM" of the offer) |
| DIST, FARE (offer, answer ≠ 8) | printed at scratch (448,5) "%d.%00dKM" (d/10, d%10, d = fare_distance) and (448,12) "$%d" fare_value; revealed over 12 frames: strip (448,4) 24×(24−s) copied to (246, s+9), s = 22, 20, ..., 0 | |
| TIME | printed at scratch (448,16) "%d:%d" or "%d:0%d" (t/60, abs(t%60)), t = fare_limit − fare_elapsed; copied 20×5 to (246,25) | every frame when answer ≠ 8, no slide is running, state ≠ 4, and (a bay is selected or mode = 1). In browse mode it shows the stale timer of the last fare (quirk). |

1 cell is shown as 0.1 KM (same as the compass, cockpit_hud_spec §3.11).

### 2.3 Typewriter (`fare_text_typewriter_step` 0x4fdd8, once per map frame)

```
starting a string s (map_draw_panel): ptr a9c54 = s; x a9c7e = line_x a9c7a = 52; y a9c7c = 5; col a9c80 = 0
step:
    if (!ptr) return
    c = *ptr; if (c == 0) { ptr = 0; return }
    if (c == ' ' || c == '#') {
        len = chars until the next ' ' or NUL after ptr
        if (col + len > 28) { ptr++; x = line_x; col = 0; y += 7 }   // the space is dropped, the next letter starts the line
    }
    draw MAPICONS frame (*ptr - 0x20) transparent at (x, y);  col++;  x += 4;  ptr++
```

At 70 Hz this is 70 characters per second. No shipped string contains '#'.

### 2.4 Scrolling and controls

`map_scroll_to(px, py)` 0x4fc48, called every frame with the point of interest:
- browse (mode 0): point = selected icon, else the cab. Scroll x (word 0xa9c98) moves 1 px per frame toward
  px−160 within 0..319; scroll y (word 0xa9c96) moves 1 px per frame toward py−100 within 40..239.
- mode 1: point = midpoint of cab and `fare_dest_g` (map pixels); scroll = (px−160 clamped 0..319, py−100
  clamped 50..239) at once.

Keys (`map_input` 0x51538, key latches cleared when used):

| key | effect |
|---|---|
| arrows (browse mode, no passenger) | `map_select_icon_dir(key, cur)`: cur = selected icon or cab (global). For every icon ≠ selected: dx = (icon.x−cur.x)>>9, dy = (icon.y−cur.y)>>9, a = atan2_deg(dx,dy) (0 = +x, 90 = +y), keep the smallest dx²+dy² with Right: a ≥ 315 or a ≤ 45; Down: 45 ≤ a ≤ 135 (44 < a < 136); Left: 135 ≤ a ≤ 225; Up: 225 ≤ a ≤ 315. If one is found: selected = it, `map_dest_g` = its position, `target_kind` = type (EXIT 2 → 4), panel_redraw = 2. The compass then points at that bay (label REPAIR / WEAPON / EXIT) after leaving the map. |
| Y / Space / Esc, N | offer answer (1.3) |
| Space / Esc | otherwise: leave the map (browse, state 4); skip waits (1.3, 1.8) |

### 2.5 Main loop (0x50e1b)

```
while (screen_request != 0) {
    joy_poll_buttons_menu()
    frame = map_input(frame) + 1               // map_input returns 0 after a Y/N answer
    fare_text_typewriter_step()
    map_draw_frame()                           // icons, cursor, panel, scroll, wait 1 retrace, marker
    if ((state != 2 || answer < 0 || answer == 7 || answer == 8) && (Space || Esc)) {
        if ((state == 3 || state == 6) && result >= 0) {
            if (word 0x938dc >= 20 || mode == 0 || frame > 300) frame = 0x1a5e0
        } else if (word 0x938dc < 20 && state != 2 && mode != 0) {
            if (frame > 300) frame = 0x1a5e0
        } else { frame = 0x1a5e0; screen_request = 0 }
        clear Space, Esc
    }
    if (state == 3 || state == 6) payment step and maybe finish (1.8)
    if (state == 9 && frame > 72000) { ... }   // state 9 is never set (dead)
    if ((answer == 7 || answer == 8) && frame > 420) execute answer (1.3)
}
```

### 2.6 Exit (0x513c5)

Fade out; `word 0x8ec18` = −1; HUD target caches reset; pel pan 0; autorepeat on; clear `offscreen_buf` and
VRAM page 0; if passenger: build the porthole portrait (1.9); logical width 320; split HUD on; if the zone
changed (never in play) reload the .MAP; **hud_mode (word 0x93924) = 2, look_dir = 0**; reload CAB, HUD
caches, `cockpit_draw_porthole`, render 3 frames, fade in the game palette.

---------------------------------------------------------------------------------------------------
## 3. Missions

### 3.1 Records and progression (0x45a84..0x45b6e)

| variable | meaning |
|---|---|
| `fares_until_mission` word 0x937ac | countdown; 2 at every zone start (`progression_reset`, called by `reset_level_state`) |
| `mission_progress` word 0x938d8 | bits 0..6 = next mission m (0-based); bit 7 = use the B text |
| byte 0x8ae38+zone | countdown reload: 1 1 1 1 1 |
| byte 0x8ae3d+zone | missions per zone: **7 7 9 11 8** |

```
progression_next_mission():            // at the hail (1.1)
    m = progress & 0x7f
    if (m >= missions[zone] || fares_until_mission >= 0) return 0
    fares_until_mission = reload[zone]                  // 1
    return (progress & 0x80) ? 2m+2 : 2m+1
progression_fare_done():                // successful fare or mission
    fares_until_mission = max(-1, fares_until_mission - 1)
    if (fare_selector < 0) progress = (progress & 0x7f) + 1          // also clears bit 7
progression_mission_failed():
    if (fare_selector < 0) progress |= 0x80
```

Resulting sequence in a zone: on-time regular fares count the countdown 2 → 1 → 0 → −1, so the **4th**
hail is the mission; after any mission offer the countdown is 1, so after that every **2nd** counted fare.
Declines, ejects, late regular fares and silent aborts do not count. Mission m stays the same until it is
completed; failure switches it to the B wording (record 2m+2), success clears the flag. When m reaches the
zone's count only regular fares come — but the last mission disables fares (§4.1).

Code characters of string 0 (hex digit, `c >= 'A' ? c−0x37 : c−0x30`): char 0 = `mission_type`,
char 1 = MISSIL record. The mission records `[-k]` and their texts are in `out/text/fares_readable.txt`
(FARE1 "UNMARKED PACKAGE B" has 5 strings, so its failure text is the next record's offer; see
`text_audio.md`).

### 3.2 MISSIL<zone>.IMG (`load_missil_script(r)` 0x454e8)

Skip r+1 ':' bytes, read 400 bytes, then: the number after the first ',' → **word 0x938dc**; all further
",number" values up to the next ':' → `mp[i]` = word 0x93140+2i (64 words). Then
`x1 = mp[0]` (word 0x93902), `x2 = mp[1]` (0x938fc), `y1 = mp[2]` (0x93900), `y2 = mp[3]` (0x938f6).

| field | meaning |
|---|---|
| 0x938dc ("time limit" in the old notes) | **60** for every mission except the last one of each zone, which has **10**. It is not a time: `< 20` marks the final (password) mission, and 0 disables fare peds. `level_start` sets it to 60. |
| mp[0..3] | target rectangle in cells, inclusive (x1, x2, y1, y2) |
| mp[4] (0x93148) | payment: copied to `fare_value`; kept only for types 2, 3, 5 (1.5) |
| mp[5] (0x9314a) | count: GANG JOB vehicles to spawn; BOMB explosion area width in cells |
| mp[6..] | GANG/HIT: spawn entries of 9 words {x, y, group, b66, angle, f5c, f5e, hp, speed}; BOMB: mp[6] = explosion area height; FLY BOSS: mp[6] = boss hp |

Spawn entry i is at 0x9314c + 18i: x/y = cell, group = ENEMY.ENC group (only entry 0's group, word 0x93150,
is used), b66 → obj byte +0x66, angle (degrees) → obj +0x4a/+0x52/+0x54, f5c → +0x5c, f5e → +0x5e,
hp → +0x46, speed → +0x4e.

### 3.3 Accepting a job (0x51272, `map_answer` = 7)

```
mission_count (word 0x9390c) = 0
switch (mission_type) {             // jump table 0x5022c, index type-1
 1 HIT CAR:  mission_state = -4
 3 GANG JOB: target_kind = 2; label = 5; fare_limit += mp[5]*30
             hud_ticker_set(10); hud_ticker_set_number(10, 14, mp[5]); mission_state = -1
 4:          nothing (type unused)
 5 BOMB:     -3
 6 MAD MOB:  -6
 7 PACKAGE:  -7
 8 FLY BOSS: fare_limit += 30; -5
 9 TOILETS:  -9
 10 FOOTBALL: -10
 11 PACKAGE(B): -2
 12 ZOMBIES: -8
 13 ZOO:     -11
 default (0 regular, 2): mission_state = 0; target_kind = 2; label = 9 (DROP OFF)
}
```

### 3.4 Mission state machine (`mission_state` word 0x9390a)

`player_think` calls, before anything else each frame: `mission_setup_dispatch` 0x45b9c if state < 0,
`mission_active_update` 0x4601c if state > 0.

**Setup (negative states)** — each runs once (GANG JOB once per spawned vehicle):

| state | type | setup |
|---|---|---|
| −1 | GANG JOB | per frame while a street slot is free: `slot = street_pool_alloc(0,10)`; `enemy_spawn_init(group = word 0x93150, slot)`; `sub_174ec`; entry i = mission_count: pos = (x*512+256, y*512+256), z = ground + vehicle_hover(0x936a8[type*5]) − 5, b66, angle, f5c, f5e, hp, speed from entry i; obj+0x70 = **2**; if i == 0: word 0x870b0 = −1, `gang_target_next()`; mission_count++; when mission_count ≥ mp[5]: clock = 30:00, state = **1** |
| −4 | HIT CAR | one vehicle as above from entry 0 but at `target_x/y` (spawn cell centre), obj+0x70 = 1, max hp word 0xa91ce = hp; `mission_target_obj` = slot; mission_count = 1; clock 50:00; target_kind 2; label 6; ticker 11 "BOSS STRENGTH"; state = **4** |
| −5 | FLY BOSS | `mission_setup_flyboss` 0x13460: street-pool ped, think `ped_think`, behaviour 11 (`hoverboy_think` 0x13614), at target_x/y, z −16, size 0x200, hp = word 0xa91ce = mp[6] (350 / 250), class +0x24 = 4; `mission_target_obj` = slot; mission_count = 1; clock 5:00; target_kind 2; label 10; ticker 11; state = **5** |
| −3 | BOMB JOB | clock 50:00; drop_cell = (−1,−1); target_kind 2; package_tossed = 0; label 8; state = **3** |
| −2 | PACKAGE(B) | same, label 7; state = **2** |
| −7 | PACKAGE | same, label 7; state = **7** |
| −6 | MAD MOB | spawner `madmob_spawner_think` 0x20dd4 (group 2) at target_x/y; fare_limit += 60; clock 50:00; mission_count = 30; target_kind 2; label 11; ticker 10; state = **6** |
| −8 | ZOMBIES | spawner 0x20ac8 at target_x/y; mission_count = 30; clock 5:00; fare_limit += 60; target_kind 2; label 12; ticker 10; state = **8** |
| −10 | FOOTBALL | spawner 0x2106c at world (0x3b00, 0x5e40); mission_count = 30; clock 5:00; +60; label 14; ticker 10; state = **10** |
| −11 | ZOO | spawner 0x212b0 at world (0x9700, 0xa620); mission_count = 40; clock 5:00; +60; label 15; ticker 10; state = **10** |
| −9 | TOILETS | spawner 0x4f524 at target_x/y; mission_count = 15; clock 5:00; label 13; ticker 13 "TOILETS LEFT"; state = **9** |

("clock m:ss" = `mission_clock_min` word 0x938fa = m, `mission_clock_sec` word 0x938f4 = ss, last second
word 0x938d0 = now. ticker n = `hud_ticker_set(n)`.)

Spawners (actor think functions in group 2) create flagged pedestrians (obj+0x70 = 1) until their own total is
reached, while `mission_state` ≠ 0, then kill themselves:

| spawner | total | spawned actor |
|---|---|---|
| mad mob 0x20dd4 | 60 | ped behaviour 6, sub-state 2, z −140, random speed/heading; delay `0x8f79a[rand8()%5]` frames (fps-scaled table) between spawns |
| zombies 0x20ac8 | 50 | ped behaviour 7, sub-state 3, from 3 spawn points (table 0x859a0, 6-byte entries + offsets 0x85994), delay word 0x8f79a |
| football 0x2106c | 50 | ped behaviour 6 |
| zoo 0x212b0 | 60 | ped behaviour 6 |
| toilets 0x4f524 | 15 | think `toilet_think` 0x4e574, class 7, hp 1, at (0x4700, 0x2b00) + table 0x8c6c4[i] |

Whenever a flagged actor dies (vehicle wreck `sub_1b7ec`, ped deaths 0x1da4c / `player_hit_ped` /
0x1e9e8 / 0x1f670 / 0x20f44, boss 0x13614) and its obj+0x70 ≠ 0: `mission_count = max(0, mission_count−1)`
and the flag is cleared. With `mission_state` = 0 the vehicle think only clears the flag.

**Active update (positive states)**, every frame:

```
if (game second changed) {
    clock_sec--
    if (clock_sec < 0) { clock_min--; if (clock_min < 0) { mission_state = 0; mission_count = 0;
                          hud_ticker_set_if_idle(3) /* "MISSION COMMENCING" (sic) */ } else clock_sec = 59 } }
switch (mission_state) {
 1 GANG:      if (count <= 0) complete(5) else ticker_number(10, count)       // ENEMIES LEFT
 4, 5 HIT/BOSS: if (count <= 0) complete(5) else ticker_number(11, hp(obj[mission_target_obj])*100 / word 0xa91ce)
 6, 8..11 MOBS: if (count <= 0) { complete(2); target_kind = 0 } else ticker_number(state == 9 ? 13 : 10, count)
 2 PACKAGE(B):  clock = 0:02 (never expires)
                if (fare_limit - fare_elapsed <= 0 || drop_cell_x >= 0) {
                    if (drop_cell_x < 0)            { drop_result = 1; fare_value = 0 }          // time out
                    else if (drop cell inside rect) drop_result = 2
                    else                            { drop_result = 4; fare_value = 0 }
                    clock_sec = 3; clock_min = 0; mission_state = 99 }
 3 BOMB:        clock = 0:02
                if (fare_limit - fare_elapsed <= 0 || drop_cell_x >= 0) {
                    if (drop_cell_x < 0) { player_bump_update(0,1); player_take_damage(100); clock_sec = 3;
                                           fare_value = 0; drop_result = 1 }                    // explodes in the cab
                    else if (inside rect) { bomb_success_explosions(); clock_sec = 8; drop_result = 2 }
                    else                  { clock_sec = 3; fare_value = 0; drop_result = 4 }
                    clock_min = 0; mission_state = 99 }
 7 PACKAGE:     nothing (ends by arriving, 1.7)
 99 DONE:       if (clock_sec == 0) { mission_state = 0; screen_request = 2; fare_dest_cell_ptr = cab_cell_ptr;
                                      mission_target_obj = -1; overview_map_screen(1) }
}
complete(s): hud_ticker_set(5) /* MISSION COMPLETED */; mission_state = 99; mission_count = 0; clock_sec = s; clock_min = 0
ticker_number(id, v): hud_ticker_set_number(id, 14, v)   // writes 3 digits, does not restart the ticker
"inside rect": x1 <= drop_cell_x <= x2 && y1 <= drop_cell_y <= y2
```

So every job ends with the map in mode 1 a few seconds after completion (5 s for gang/hit/boss, 2 s for
mobs, 3 or 8 s for package(B)/bomb), where the **fare timer decides success**: `fare_limit − fare_elapsed ≥ 1`
→ state 3 (success text, payment, next mission); otherwise state 6 (failure text, $0, B flag). The fare
timer keeps running during the delay, so a job finished in the last seconds can still fail. Types 5/11 use
`drop_result` instead (§1.8).

Running out of fare time does **not** end gang, hit, boss or mob jobs; the meter just drops to $0 and the job
fails when it is finally completed. The separate mission clock (30:00 gang, 50:00 hit/mad mob, 5:00 boss and
the other mobs) aborts the job silently when it runs out: `mission_state` = 0 and the ticker shows "MISSION
COMMENCING" (id 3; id 4 "TIME UP...MISSION FAILURE" is never used, **BUG/GUESS** intended). The passenger
stays aboard with a non-zero `mission_type`, so no drop-off is possible; only E (eject) clears it. No
progression change.

### 3.5 Per-type rules (what the player does)

| type | label | goal | success | failure |
|---|---|---|---|---|
| 1 HIT CAR | 6 HIT CAR | destroy one vehicle spawned at the target cell; compass and map marker follow it | kill it, fare time left | fare time ran out before the map; mission clock 50:00 → silent abort |
| 3 GANG JOB | 5 GANG JOB | destroy mp[5] vehicles; ticker "ENEMIES LEFT =nnn"; compass on one gang member, **T** (scancode 0x14, `gang_target_next` 0x2fe20) cycles to the next living one | all destroyed in time | as above (clock 30:00 after all spawned) |
| 5 BOMB JOB | 8 BOMB JOB | carry the bomb (porthole: MONI bomb), press **E** inside or above the rect; if the cab's cell is inside the rect when E is pressed the bomb blows at once, otherwise it flies and explodes where it lands | landing cell in rect → explosions over (x1..x1+mp[5], y1..y1+mp[6]) cells for a while, white flash, rect cells become rubble | lands outside ($0), or fare time ends with the bomb aboard (100 damage + bump, $0) |
| 11 PACKAGE(B) | 7 PACKAGE | throw the package with E so it lands inside the rect | landing cell in rect | outside, or time out |
| 7 PACKAGE | 7 PACKAGE | drive to cell (x1,y1) and stop (1.7) | on time | late ($0, B text). Pressing E throws the package away: when it has sunk into the ground the job is aborted silently (passenger, type, mission_state cleared; same A text next time) |
| 6 MAD MOB | 11 MAD MOB! | kill 30 of up to 60 spawned pedestrians | count 0 | — |
| 12 ZOMBIES | 12 ZOMBIES! | kill 30 of 50 | | |
| 10 FOOTBALL | 14 FOOTBALL | kill 30 of 50 at the stadium | | |
| 13 ZOO MOB | 15 ZOO MOB! | kill 40 of 60 | | |
| 9 TOILETS | 13 TOILETS! | destroy 15 toilets; ticker "TOILETS LEFT =nnn" | | |
| 8 FLY BOSS | 10 FLY BOSS | kill the hover boss (hp mp[6]); ticker "BOSS STRENGTH=nnn%" | | |

Thrown objects (`package_toss` 0x3224c, `tossed_package_think` 0x32324): spawned at the cab, size 0x200, z =
cab z − 16, vz = −5 rising to +16 by +1 per frame, forward speed from the cab velocity, sprite TOSS
([0x8e8a8]) with a shadow (SHAD8DK) on the floor; `package_tossed` = 1. Bombs (`passenger_sprite_idx` 2 or
12): if the cab cell is in the rect at the first think, `drop_cell` = cab cell and the object becomes an
explosion (size 0x400, 0xc18 for idx 12). On landing (z ≥ floor − 10): `drop_cell` = landing cell; bombs
explode (`explosion_think_b`); other objects sink 1 unit per frame and are removed when below the floor
(type 7: job aborted as described).

Bomb success (`bomb_success_explosions` 0x466c4 → `random_explosions_think` 0x46448): an object at
(x1·512, y1·512) spawns an explosion every frame at a random point in (mp[5]·512) × (mp[6]·512) with sound,
for a fps-scaled number of frames; when its second counter hits 0 it spawns `screen_flash_white_think`, sets
fog word 0x88c58 = 300 and writes block id **0x7f** (0x7e in zone 4) into every cell of the rect (x1..x2,
y1..y2), recording {x1, y1, x2−x1, y2−y1} in `rubble_list` 0x8ed50 (30 entries, count word 0x937a8).

### 3.6 Message ticker texts (cockpit_hud_spec §5.1)

| id | text | set by |
|---|---|---|
| 3 | MISSION COMMENCING | mission clock expired (if no message running) |
| 5 | MISSION COMPLETED | gang/hit/boss/mob completion |
| 6 | PACKAGE EJECTED. | E with a package or bomb |
| 8 | PASSENGER PICKUP | hail (if idle) |
| 10 | ENEMIES LEFT =nnn | gang accept, mob setups; number updated every frame |
| 11 | BOSS STRENGTH=nnn% | HIT CAR and FLY BOSS setup |
| 13 | TOILETS LEFT =nnn | toilets setup |
| 14 | (blank) | E eject of a passenger |
| 1, 2, 4, 7, 9, 12 | | never set by the shipped code |

### 3.7 Missions per zone

Columns: m, name, code, type, MISSIL record, 0x938dc, rect x1,x2,y1,y2, payment, mp[5], extra (number of spawn
entries / bomb area height / boss hp), sprite idx. Payment is ignored for types 1, 6..13 (distance pay).

| zone | m | name | code | type | rec | dc | rect | pay | mp5 | extra | spr |
|---|---|---|---|---|---|---|---|---|---|---|---|
| 0 | 0 | TELECOM GADGET | 70 | 7 PACKAGE | 0 | 60 | 41,41,24,24 | 500 | 10 | | 6 |
| 0 | 1 | TANKER | 31 | 3 GANG JOB | 1 | 60 | 61,67,24,28 | 1000 | 3 | 3 entries | − |
| 0 | 2 | TOWER | 52 | 5 BOMB JOB | 2 | 60 | 17,18,26,27 | 500 | 2 | 2 | 2 |
| 0 | 3 | RESERVOIR | 33 | 3 GANG JOB | 3 | 60 | 18,26,44,48 | 1000 | 4 | 4 entries | − |
| 0 | 4 | BOULEVARD | 14 | 1 HIT CAR | 4 | 60 | 29,29,9,9 | 1000 | 1 | 1 entry | − |
| 0 | 5 | DISTILLERY | 55 | 5 BOMB JOB | 5 | 60 | 16,18,22,24 | 500 | 3 | 3 | 2 |
| 0 | 6 | REPLICA | 16 | 1 HIT CAR | 6 | **10** | 31,31,12,12 | 1000 | 1 | 1 entry | − |
| 1 | 0 | UNMARKED PACKAGE | 70 | 7 PACKAGE | 0 | 60 | 118,118,13,13 | 500 | 10 | | 0 |
| 1 | 1 | DELIVER CD'S | 71 | 7 PACKAGE | 1 | 60 | 58,58,28,28 | 500 | 10 | | 3 |
| 1 | 2 | TV STATION BOMB | 52 | 5 BOMB JOB | 2 | 60 | 11,11,38,38 | 500 | 1 | 1 | 2 |
| 1 | 3 | DRIVE IN HIT | 33 | 3 GANG JOB | 3 | 60 | 87,90,33,35 | 1000 | 3 | 3 entries | − |
| 1 | 4 | PIZZA DELIVERY | 74 | 7 PACKAGE | 4 | 60 | 10,10,27,27 | 500 | 10 | | 1 |
| 1 | 5 | YELLOW BIKE HIT | 15 | 1 HIT CAR | 5 | 60 | 59,59,13,13 | 1000 | 1 | 1 entry | − |
| 1 | 6 | CAB KILL | 36 | 3 GANG JOB | 6 | **10** | 3,19,26,28 | 1000 | 4 | 4 entries | − |
| 2 | 0 | RING O TREES | 60 | 6 MAD MOB | 0 | 60 | 32,42,68,78 | 500 | 10 | | − |
| 2 | 1 | COFFIN | 71 | 7 PACKAGE | 1 | 60 | 74,74,69,69 | 500 | 10 | | 5 |
| 2 | 2 | BANG GANG | 32 | 3 GANG JOB | 2 | 60 | 87,91,43,50 | 1000 | 5 | 5 entries | − |
| 2 | 3 | MINNOWS | B3 | 11 PACKAGE(B) | 3 | 60 | 54,65,53,61 | 500 | 10 | | 4 |
| 2 | 4 | ZOO | D4 | 13 ZOO MOB | 4 | 60 | 73,79,79,82 | 500 | 10 | | − |
| 2 | 5 | ZOMBIE | C5 | 12 ZOMBIES | 5 | 60 | 31,41,28,31 | 500 | 10 | | − |
| 2 | 6 | HOVERBOY | 86 | 8 FLY BOSS | 6 | 60 | 41,47,21,25 | 500 | 10 | hp 350 | − |
| 2 | 7 | DUMP A LUMP | 97 | 9 TOILETS | 7 | 60 | 36,36,22,22 | 500 | 10 | | − |
| 2 | 8 | CANYON | 38 | 3 GANG JOB | 8 | **10** | 22,30,7,10 | 1000 | 3 | 3 entries | − |
| 3 | 0 | BEER | 70 | 7 PACKAGE | 0 | 60 | 29,29,48,48 | 500 | 10 | | 7 |
| 3 | 1 | CHOPPERS | 31 | 3 GANG JOB | 1 | 60 | 27,29,9,13 | 1000 | 2 | 2 entries | − |
| 3 | 2 | HOVER BOY 2 | 82 | 8 FLY BOSS | 2 | 60 | 29,33,57,61 | 500 | 10 | hp 250 | − |
| 3 | 3 | SCHOOL | 53 | 5 BOMB JOB | 3 | 60 | 21,24,21,22 | 500 | 2 | 2 | 2 |
| 3 | 4 | CARBON GANG | 34 | 3 GANG JOB | 4 | 60 | 15,26,19,24 | 1000 | 3 | 3 entries | − |
| 3 | 5 | PARKDALE GUY | 15 | 1 HIT CAR | 5 | 60 | 33,53,19,29 | 1000 | 1 | 1 entry | − |
| 3 | 6 | PLUTONIUM | 76 | 7 PACKAGE | 6 | 60 | 19,19,21,21 | 500 | 10 | | 8 |
| 3 | 7 | ROSEDALE GANG | 37 | 3 GANG JOB | 7 | 60 | 64,71,17,20 | 1000 | 3 | 3 entries | − |
| 3 | 8 | FOOTBALL | 78 | 7 PACKAGE | 8 | 60 | 29,29,48,48 | 500 | 10 | | 9 |
| 3 | 9 | FOOTBALL PLAYERS | A9 | 10 FOOTBALL | 9 | 60 | 26,33,48,49 | 500 | 10 | | − |
| 3 | 10 | STADIUM BLAST | 5A | 5 BOMB JOB | 10 | **10** | 25,34,47,50 | 500 | 4 | 4 | 2 |
| 4 | 0 | DOUGHNUTS | 70 | 7 PACKAGE | 0 | 60 | 38,38,46,46 | 500 | 10 | | 10 |
| 4 | 1 | TANK BOSS | 11 | 1 HIT CAR | 1 | 60 | 83,92,35,37 | 1000 | 1 | 1 entry | − |
| 4 | 2 | WATER BOMB | 52 | 5 BOMB JOB | 2 | 60 | 126,130,17,21 | 500 | 4 | 4 | 2 |
| 4 | 3 | FORKLIFT | 33 | 3 GANG JOB | 3 | 60 | 179,180,49,56 | 1000 | 3 | 3 entries | − |
| 4 | 4 | ANOTHER WATER BOMB | 54 | 5 BOMB JOB | 4 | 60 | 181,183,25,27 | 500 | 3 | 3 | 2 |
| 4 | 5 | CUBE VAN | 35 | 3 GANG JOB | 5 | 60 | 132,141,28,31 | 1000 | 3 | 3 entries | − |
| 4 | 6 | PAMPHLETS | B6 | 11 PACKAGE(B) | 6 | 60 | 4,10,33,39 | 500 | 10 | | 11 |
| 4 | 7 | FINAL | 57 | 5 BOMB JOB | 7 | **10** | 6,8,48,50 | 500 | 2 | 2 | 12 |

The spawn entries are listed in `out/text/missil.json`.

---------------------------------------------------------------------------------------------------
## 4. Level progression

### 4.1 Earning the password

The last mission of each zone (MISSIL `0x938dc` = 10) is the password mission. Its success text (string 4)
contains the zone's password; its result text stays on screen up to 1800 map frames (≈26 s) and cannot be
skipped for the first 300. On success `word 0x938dc` = 0, so no fare peds spawn any more in this zone
(`fare_ped_spawn`); `level_start` re-arms it (60) in the next zone. In zone 4 the final mission's fare limit is
`fare_elapsed + 600` (10 minutes).

The exit terminal only compares the typed text with the password; it does not check that the missions were
done. A player who knows the password can leave at once.

| zone | password (0x8413c[zone]) |
|---|---|
| 0 OLD KEMO | THE MEEK SHALL INHERIT ZILCH |
| 1 DOWNTOWN CORE | OMNICORP IS ALL KNOWING |
| 2 THE PARKLANDS | KEEP THE OPRESSOR OPRESSING |
| 3 THE PROJECTS | HAVE YOU HAD YOUR HYDERGINE TODAY |
| 4 THE WHARF | KEMO CITY A NICE PLACE TO VISIT |

### 4.2 Exit terminal (`baylink_exit_terminal` 0x12d04, screen_request 3)

Entered by driving into an exit-bay door (bay door type 4, driving_spec §6.1).

```
fade out; bayl0001.img; sound 0x11; ICOBAYLINK.KPG; load CWICON3, EFONT1; tbaylink.img (kfloor.img as aux)
text_input_buf (0x8e710) = 40 spaces; cursor = 0
terminal state (word 0x8e744) = 0, timer (0x8e740) = 60
loop per retrace until done (word 0x8e73c == 0): baylink_frame(); page flip
baylink_frame (0x12f94), text at (64,40), input line at (64,50), cursor EFONT frame blinking every 16 frames at x = 64+4*pos, y = 50:
 0: "WELCOME TO THE EXIT" for 60 frames, then state 1, fail count (0x8e742) = 0
 1: "PLEASE ENTER A PASSWORD OR ESCAPE TO EXIT"; text_input_edit(0, 39) (keymap 0x84150: digits, letters, space,
    backspace; 1 click sound 5 per key);
    Esc -> state 2, timer 60;  Enter -> if prefix_match(password[zone], buf) state 4, timer 60
                                        else { buf = spaces; fails++; state 3; timer 180 }
 2: "PASSWORD ABORTED..." until timer 0 -> leave
 3: message[fails]: 1 "INCORRECT...2 ATTEMPTS LEFT...", 2 "THIS IS YOUR FINAL ATTEMPT",
    3 "TAMPERING DETECTED...SECURITY ALERTED"; until timer 0 or any key;
    then fails == 3 -> leave, else back to state 1
 4: zone 4 ? "EXTERNAL ACCESS GRANTED" : "ACCESS TUNNEL OPENED"; after 60 frames enter_scity(), leave
leave: bayl0033.img, sound 0x11, BAYLKREV.KPG, screen_request = 0, reload CAB and HUD
```

`baylink_check_password` 0x13374 succeeds when every character of the password equals the buffer at the same
position (extra typed characters after it are ignored). Failing three times only throws the player out; the
count restarts on the next visit.

### 4.3 SCITY tunnels (zone 5)

`enter_scity` 0x2c750: byte `scity_from_zone` 0x9313e = zone; zone = 5; cab at cell `(word 0x86d78+4z,
word 0x86d7a+4z)` → world (x·512+256, y·512+128), z = −250, heading 0, speed and steering 0; load SCITY walls,
map, BLK, floor, shade tables, radar icons, animated blocks; `target_kind` = 4. The compass shows EXIT and
points to the exit cell `(word 0x86d8c+4z, word 0x86d8e+4z)`:

| from zone | entry cell | exit cell | next zone (word 0x86da0+2z) |
|---|---|---|---|
| 0 | (3,1) | (28,5) | 3 |
| 1 | (58,7) | (33,5) | 2 |
| 2 | (85,4) | (62,11) | 0 |
| 3 | (90,2) | (94,20) | 4 |
| 4 | (118,3) | (96,12) | ending |

Entry cells are SCITY block 7, exit cells block 8. In zone 5 there are no spawns, and M and Esc do nothing.
The exit is a lift: geometry handler `blockanim_scity_exit_lift` 0x3fce0 runs while the cab is in a block-8
cell; it advances the block's phase counter 0xa1570[block] and moves the floor (byte +3 of the floor record
in [0xa15f4]); when the phase exceeds 0x94 it sets screen_request = 4 (**GUESS** for the exact lift timing;
the phase stepping is done by the generic block animation code, `maps.md`).

screen_request 4 (`game_main` 0x10574): if `scity_from_zone` == 4 → ending (4.6); else `leave_scity`
0x2c854: zone = next[scity_from_zone]; `reset_level_state` (passenger, missions, progression, timers, HUD
reset); cam_pos = −1; word 0x864e4 = 1; level restart (LDOOR35 screen, wait screen, `level_load`,
`level_start`, overlay 3 "WELCOME TO <zone>" / "PRESS ANY KEY TO CONTINUE"). Cash, weapons, armour and hull
are kept. `player_place_zone_start` 0x310dc places the cab when cam_pos == −1:

| zone | 0 | 1 | 2 | 3 | 4 | 5 |
|---|---|---|---|---|---|---|
| start cell (x, y) | (33,52) | (135,19) | (15,45) | (40,34) | (104,31) | (3,1), z −200 |
| heading (deg) | 90 | 90 | 90 | 90 | 90 | 0 |

### 4.4 Order of play

A new game (`options_menu_select` 0x2ad04) starts in **zone 1** (DOWNTOWN CORE). With the next-zone table
the campaign is **1 DOWNTOWN CORE → 2 THE PARKLANDS → 0 OLD KEMO → 3 THE PROJECTS → 4 THE WHARF → ending**
(7 + 9 + 7 + 11 + 8 = 42 missions). The final-mission texts agree (OLD KEMO: "...RESIDES IN THE PROJECTS").

### 4.5 Zone teleports (door types 10..14)

`player_terrain_effects` calls `zone_teleport(type)` 0x31d70 for door types 10..14: zone = [0,1,3,2,4][type−10],
`load_level`, cab placed by `player_place_teleport` 0x31174 from table 0x88b44 (by old and new zone) when
cam_pos == −1, speed 30. **No shipped door table contains these types** (nor type 2), so this is dead debug
code.

### 4.6 Game over and ending

- Game over: hull (word 0x93920) ≤ 0 → `player_state` 3 (dying, overlay "GAME OVER") → state 4 → after 3
  frames `game_state` = 2 → FOLDERF5.IMG (120 frames), FOLDERF6.IMG + sound 13 (stamp), wait for a key →
  back to the start menu (zone 1, cash 10). There is no other way to lose (no money or time loss condition).
- Ending (`play_ending` 0x10918): stop CD audio if CDTYPE = 0; fade; END.FLI (`fli_play_once`);
  `slideshow(1)` = ENDSS2, ENDSS3, ENDSS4 (≈2 s each, not skippable, the last one stays without fade);
  `story_scroller(1)` (epilogue text 0x8bd35); CRED1..4.IMG, each faded in, 300 frames, faded out; then back
  to the start menu as after game over.

---------------------------------------------------------------------------------------------------
## 5. Money

| item | value |
|---|---|
| cash | word 0x93926 (s16). Start: GAME.ENC word 0 = **$10**, copied to word 0x8ed4a and restored by `reset_player_inventory` at a new game / load. Not reset between zones. |
| income | only fare/mission payouts, transferred $5 per map frame (1.8) |
| spending | weapon and repair bays (`bay_shop_select` 0x1284c, prices from GAME.ENC, `text_audio.md`) |
| cap | **none**: the only comparison with 25000 (0x50f9d) has no branch. Above 32767 the s16 wraps (HUD shows 5 digits, negative values draw garbage glyphs). |

GAME.ENC fields used here: word 0 (start cash), words 173..177 → `fare_rate_per_cell` (20 15 15 30 40 $ per
cell), words 178..182 → `fare_time_pct` (70 140 55 90 100). Words 2..4 (0x938d2, 0x938e0, 0x938d4) are not
fare related. MISSIL payments are 500/1000.

---------------------------------------------------------------------------------------------------
## 6. State to persist

The original saves 105 blocks from the table at 0x8afa0 (`tools/savegame.py out/le`). The fare/mission part:

| address | name | meaning |
|---|---|---|
| word 0x9391a | zone | 0..4 (saving is impossible in 5) |
| word 0x93926 | cash | |
| word 0x93920 | hull | (plus weapons 0x915b8, bay items 0x92588; see the shop spec) |
| word 0x88c4c | passenger_aboard | |
| word 0x93508 | fare_selector | FARE record or −k |
| word 0x938ec | fare_mission_k | |
| word 0x9390e | mission_type | |
| word 0x9390a | mission_state | |
| word 0x9390c | mission_count | |
| word 0x93912 | mission_target_obj | actor slot |
| words 0x93140.. (64) | MISSIL values | rect copies 0x93902/0x938fc/0x93900/0x938f6 also saved |
| word 0x938dc | missil_time_field | 60 / 10 / 0 (fares on, final, off) |
| words 0x938fa, 0x938f4, 0x938d0 | mission clock min, sec, last second | |
| words 0x931b8/0x931bc/0x931be | drop result / cell | **not saved** (lost when saving with a bomb in flight; harmless otherwise) |
| word 0x8e9c8 | package_tossed | |
| 0x934f8..0x93513 | fare_dest_cell_ptr (raw pointer!), word 0x934fc, fare_elapsed 0x934fe, fare_limit 0x93500, dword 0x93504, fare_selector, fare_dest_gx/gy 0x9350c/0x93510 | a port should save the destination as a cell index |
| dword 0x93490, 0x9348c | target_x/y | |
| word 0x937c0, 0x87156, 0x937ae | target_kind, target label, pickup ping | |
| words 0x938ca, 0x938da, 0x938e2 | fare ped slot+1, ready flag, missions completed | |
| word 0x938d8, 0x937ac | mission_progress, fares_until_mission | |
| word 0x938e8 | fare_value | |
| words 0xa9152..0xa915e | passenger portrait parts | |
| word 0x864e0 | passenger_sprite_idx (sprites are reloaded with it) | |
| word 0xa91ce, 0xa91d2 | boss max hp, mission vehicle speed | |
| word 0x870b0 | gang compass target index | |
| 0x8ed50 (240), word 0x937a8 | rubble list and count | |
| words 0x937a6/0x937aa/0x937a2 | ticker position / id / count | |
| actor table 0x8fc20 (50×124) | fare peds, mission vehicles, spawners, thrown packages | think pointers as indices into 0x8b2e8 |

Not saved but needed: `map_dest_gx/gy` 0x932cc/0x932d0 (compass target for a selected bay; after a load the
arrow points at a stale point, **BUG**), the fare-scan cursor 0x93304/0x932fc/0x93300 (reset at level start),
`scity_from_zone`.

Loading calls `rubble_list_reapply` 0x4672c, but the level restart that follows reloads the .MAP and
`level_start` clears `rubble_count`, so destroyed buildings come back after a load (**BUG**, inferred from the
call order load_game → game_state 3 → level_load → level_start → 0x466b4). A port that wants bombed buildings
to stay should re-apply the list after loading the map.

---------------------------------------------------------------------------------------------------
## 7. Quirks and bugs to decide on

1. Skipping the payment screen early loses the untransferred fare (1.8).
2. No cash cap (5).
3. Mission clock timeout shows "MISSION COMMENCING" and leaves an un-droppable passenger (3.4).
4. Opening the map during FLY BOSS sets `mission_target_obj` = −1; the boss strength then reads actor −1
   (0x8fc20 − 124 + 0x46) and the compass falls back to the start point (2.2).
5. Late regular fares do not advance the mission countdown; declines and silent aborts neither (3.1).
6. Mission jobs of types 1 and 6..13 are paid by distance, not by the MISSIL payment (1.5).
7. The browse-mode "RELATIVE DISTANCE" prints cells/100, the offer prints cells/10 KM (2.2).
8. In the portrait clamp, x < 160 writes the scroll variable instead of the portrait x (1.9).
9. At a PACKAGE arrival the passenger's look is re-randomised (1.9); `mission_state` stays 7 afterwards (1.8).
10. The 30..39 s base allowance starts when the cab enters the spot cell, before boarding (1.1).
11. Zone 2 suppresses all spawning (including fare peds) during most mission states (1.1).
12. `per_second_update` ticks the fare clock and the late penalty even without a passenger (harmless).

---------------------------------------------------------------------------------------------------
## 8. Port checklist

- Fare peds: tags 60..63, spawn only when `word 0x938dc` ≠ 0; hail on entering the spot cell; board when in
  the cell with |speed| < 10 → open the map in pickup mode.
- Map: 640×400 KEMOMAP, 320×160 view + 320×40 panel, 70 Hz loop, typewriter 1 char/frame, 420/1800/300-frame
  waits, $5/frame payout.
- Destination 8..49 cells to a random fare spot (20/256 acceptance, round-robin scan); pay = rate·d ±3 %;
  time = 30..39 + pct·1.1·d/100 s; −$10/s when late.
- Drop-off: exact cell, |speed| < 10, no knockback. Mission jobs end through state 99 + map.
- Progression: 4th hail then every 2nd counted fare; A/B text; final mission disables fares and gives the
  password; order 1 → 2 → 0 → 3 → 4.
- Terminal: prefix compare, 3 attempts; SCITY entry/exit tables; ending after zone 4.

---------------------------------------------------------------------------------------------------
## 9. Notes from the C++ port (checked against the disassembly while porting)

Corrections and additions; none of them changes the rules above.

- **Zombie spawn points** (0x20ac8): two spawn cells, not three. The 6-byte entries start at 0x859a2
  ({cell x, cell y, base heading}: (32, 29, 59) and (40, 29, 239)), alternated by the spawner's +0x3a; the
  in-cell offsets are 4-byte entries at 0x85996 ((352, 416), (352, 96), (96, 224)), cycled by +0x38. Ped z = 20,
  heading = base + (rand8() & 0x3f), speed 0, radius 1, state 3 (rising).
- **Mob spawner details**: mad mob and zoo peds start at z −0x8c, football at −0xcc; speed rand8()%8 + 8 (zoo
  + 12), cruise rand8()%2 + 5, vz −(rand8()%2 + 4) (zoo + 6); headings: mad mob rand8() (0..255 degrees),
  football 0, zoo 70 + rand8()%40; zoo peds get tint 1. The delay between spawns is fps_mul(5 + rand8()%5)
  (0x8f79a indexes the fps_mul table at 5), fps_mul(5) for the zombies.
- **actor_set_goal mode 0** (0x46b36): cell x = x1 + rand8()%(x2−x1) + 1, y likewise; the point is
  cell·512 + 0x80 + rand8(). It never picks the rect's first row or column, and a one-cell-wide rect would
  divide by zero (no mission that uses mode 0 has one).
- **Hover boss** (0x13614 and helpers 0x13d6c, 0x13f9c, 0x141c0, 0x14274): fully decodable; the port follows
  the code (states 1 bob, 2/3 climb, 4 hover and shoot every 8 frames, 5 chase, 6 back into the area, 7
  swoop, 8 leave, 99 blow up). Its hp is mp[6] (word 0x9314c). `player_hit_knockback` 0x142c8: direction =
  atan2 of ((2·boss v − cab v/8)·m + cab v/8·10)/(m + 10) per axis, magnitude = its length; cab speed 0.
- **Random explosions** (0x46448): each child is explosion_think_c 0x3d9b0 (BLAMMOG 12..23, one frame per
  game frame, rising +0x36 = (rand8()&7)+5 a frame), z = rand8() & 0x1f, size 0x400 + rand8(); the spawner
  lives fps_mul(90) frames and makes the rubble when its fps_mul(50) counter passes 0. The rubble write
  replaces the whole map word (tag and variant too).
- **HIT CAR set-up** keeps the z that enemy_spawn_init computed at the slot's stale position; the port uses the
  ground at the target. GANG vehicles get z = ground + hover − 5.
- **set_target_speed** 0x19ea8: mission vehicles (+0x70 ≠ 0) cruise at word 0xa91d2 (the entry's speed).
- **0x16dd4** (called for HIT CAR vehicles in straight_road_checks) is an empty function.
- **The exit terminal's picture** is BAYLINK.IMG: the code passes "tbaylink.img" + 1.
- **E with no passenger**: the "no pickup ping" test can only see 0, because the HUD clears the ping at the end
  of each frame and the fare ped sets it after the player's think; so E always clears the target (**GUESS**
  that this was intended to keep PICK UP).
- **MAPICONS**: frame 135 (the 32×23 "cursor") is the diamond drawn on the cab or the selected bay, and frame
  137 (16×16) is a diagonal leader line from the destination point down to its label, not a separate marker.
  Frames 128..130 are the 4×2 bay dots (0x7f + type).
- **MISSIL**: the last record of each file has no closing ':'; the loader then parses stale stack bytes after
  the end of the read (the port stops at the end of the file).
- **toilet_eject_ped** fires on every frame of the last mission toilet's burst while its frame is still 0
  (until the next 12 Hz tick), so the last toilet can throw out two or three peds.
- The port counts game seconds as 38 driving frames, so time spent on the map does not count; the
  original's game_seconds kept running there, but per_second_update and the mission clock act only once per
  change of the second, so at most one second was lost on the map anyway.
