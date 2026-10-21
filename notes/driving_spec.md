# Quarantine driving model: implementation spec

Derived from SKIPIT.EXE (code object at 0x10000, data object at 0x80000). Every rule gives its address.
**GUESS** marks anything not checked instruction by instruction. Everything else was read from the
disassembly (`tools/core_funcs.py dis`). Ghidra output was used only as a guide, because it mixes up
the 16.16 globals.

Pseudocode conventions (the same as `renderer_spec.md`):
- `>>` on signed values is an arithmetic shift (floor).
- `/` is C division (truncates toward 0). This matters, because the game always divides first and
  shifts afterwards.
- `s16(x)` means the value is stored as, or truncated to, 16 bits.

Many "16.16" globals are only read as `dword[X] >> 16`, which is really the s16 word at `X+2`. This
spec always names the **word** address that is actually used. For example, `speed` is the word at
0x9381c, even though the code reads it as `dword[0x9381a] >> 16`.

New names are in `tools/names_drive.txt`. Read this spec with `engine.md` §3-4, `renderer_spec.md` §1
and `maps.md`.

**Units**
- World: 512 units per map cell. z is **down-positive**: ground floor is z = +20 and the eye on the
  ground is z = 0.
- The player's horizontal position is kept in **1/8 units**: x8 is 0x932f4 and y8 is 0x932f0 (note the
  order). Then `cam_pos.x = x8 >> 3` and `cam_pos.y = y8 >> 3` (0x93480/0x93484).
- Angles are in 1/16 degree (0x1680 = 360°). 0 faces +y and 0x5a0 faces +x. Forward is
  (sin h, cos h). **A larger heading turns left.**
- `sincos16(a, &s, &c)` (0x30ae4) returns s16 values in 1.11 fixed point (0x800 = 1.0).
- `atan2_deg(y, x)` (0x30980) returns whole degrees 0..359 in the same compass convention: 0 is +y,
  90 is +x, and the result is the direction of the vector (x, y).

---------------------------------------------------------------------------------------------------
## 0. Per-frame order (player slot 0, `player_think` 0x31210)

`player_state` (word 0x9393a) works like this:
- 0: wait for any key (`kbd_any_key`), then go to 1.
- 1: run `player_cam_script` 0x31604, the intro camera script (§5.6). No driving happens in this
  state. When the script ends, go to 2.
- 2: drive.
- 3: dying (camera script row 2). Entered when hull (word 0x93920) < 1.
- 4: game over countdown, then `game_state = 2`.

Each frame, in this order:

```
mission update; game_clock_update 0x30888 (every 18 ticks: clock_seconds 0x937cc++)
weapon cooldown 0x93880--
if nitro_timer 0x937d8: { if !airborne && cam.z < 10: cam.z++ ; nitro_timer-- }   // §6.3: has no visible effect
animation dividers 0x9392c / 0x93934 (reload from fps_mul_table[1] = 0x8f792), 0x930c0/0x930c2, 0x937da
--- state 2 only ---
cell_ptr 0x93310 = &map[cam.x>>9 + W*(cam.y>>9)]; map_lookup_cell(cam)  // sets cur_block_id 0x937b0, cur_road_type 0x937be
player_apply_spin       0x32008   §6.2
player_apply_knockback  0x25d7c   §4.6
player_drive_physics    0x1ad98   §3 (input, speed, steering, heading, velocity, map-object slide,
                                      wall collision, integration)
player_ram_objects      0x2e240   ram weapon only (0x938c6); no effect on the cab's motion
player_collide_objects  0x26c48   §4.5 street-pool objects and vehicles
player_block_triggers   0x316c0   §5 floor/eye height, gravity, jumps, lifts, water
player_bump_update      0x31eac   §5.5 camera bump
player_terrain_effects  0x26514   §6.1 camera lag and bay doors (the name is misleading)
hud_view_mode_update    0x31e08   F1/F2/F3 look direction (§1.3)
player_update_view_heading 0x1b340 §6.4
player_hazard_damage    0x32114   §6.5
if hull < 1: player_state = 3
word 0x9388c = wrap(heading + 16*look_dir); word 0x93882 = wrap(view_heading - 16*look_dir)  // fire direction
game_key_commands       0x2cb64   §1.2
```

Slot 48 (`render_view_think`) runs later in the same frame. While it draws, `render_draw_list`
records the map objects the cab is touching (§4.4). `player_drive_physics` uses that list **on the
next frame**.

---------------------------------------------------------------------------------------------------
## 1. Input

### 1.1 Keyboard ISR (`kbd_isr` 0x2ca64, installed by `kbd_install_isr` 0x2c920 on int 9)

```
sc = inp(0x60); outp(0x20, 0x20)
if sc == 0xE0 || sc == 0xE1: return            // prefixes ignored: grey arrows = keypad arrows,
                                               // right Ctrl = 0x1d, right Alt = 0x38
k = sc & 0x7f; if k > 0x53: return
if sc & 0x80:                       key[k] = 0; seen[k] = 0          // break
else if norepeat[k] == 0:           key[k] = 1                       // repeating key: set on every make
else if seen[k] == 0:               key[k] = 1; seen[k] = 1          // one-shot key: set once per press
```

The three arrays are:

| Array | Address | Meaning |
|---|---|---|
| `key[]` | 0x91458 | held/pressed flag; consumers clear it to "eat" a one-shot press |
| `seen[]` | 0x914d8 | |
| `norepeat[]` | 0x8fba0 | |

`kbd_install_isr` sets `norepeat[]` = 1 for every key, then calls `kbd_arrows_autorepeat_on` 0x2c9e4.
That function clears it for Up 0x48, Down 0x50, Left 0x4b, Right 0x4d, '2' 0x03, '4' 0x05, '6' 0x07,
'8' 0x09 and Space 0x39. `kbd_arrows_autorepeat_off` 0x2ca24 sets the four arrows back to one-shot
(used by menus, GUESS).

For a port, `key[k]` is "held" for the arrows and Space. Every other key is a press latch that stays 1
while the key is held, until a consumer clears it. Ctrl is never cleared, so it acts as held.

### 1.2 Key map (scancode set 1)

| Key | sc | Read by | Effect |
|---|---|---|---|
| Up | 0x48 | drive_physics 0x1ae11 | throttle (§3.2) |
| Down | 0x50 | drive_physics 0x1ae68 | brake, then reverse |
| Left | 0x4b | drive_physics 0x1af15 | steer + (left) |
| Right | 0x4d | drive_physics 0x1af60 | steer − |
| Alt | 0x38 | drive_physics (blocks both steer keys while set), game_key_commands | `weapon_cycle`. game_key_commands clears it the same frame, so steering is blocked for 1 frame per press. |
| Ctrl | 0x1d | game_key_commands | `weapon_fire(weapon)` every frame while held. On release: 0x938c6 = 0x938a0 = 0 and the loop sounds stop. |
| Tab | 0x0f | game_key_commands 0x2cd60 | nitro (§3.7) |
| Space | 0x39 | game_key_commands | `special_launch()` every frame while held (not cleared) |
| Z | 0x2c | game_key_commands 0x2cdb0 | `player_jump_start(0x20)` (0x31f44, named `player_shake_start` in names_core): a **jump**, unconditional (§5.4) |
| E | 0x12 | | eject passenger / toss package |
| T | 0x14 | | if mission state 0x9390a == 1: 0x2fe20 (GUESS: accept fare) |
| M | 0x32 | | city map |
| Esc | 0x01 | | menu |
| P | 0x19 | | pause |
| Q / W | 0x10 / 0x11 | | high / low detail |
| C | 0x2e | | next CD track |
| Enter | 0x1c | | sound 0x0f (horn, GUESS) |
| F10 | 0x44 | | sound 0x22 |
| F1 | 0x3b | `hud_view_mode_keys` 0x2cf0c | hud_mode 0, `look_dir` 0x93930 = +90 (look left) |
| F2 | 0x3c | | hud_mode 2, look_dir = 0 (forward, split-screen HUD) |
| F3 | 0x3d | | hud_mode 1, look_dir = −90 (look right) |

There are no handbrake and no dedicated look-back keys.

### 1.3 Input devices (`load_input_dat` 0x30420, INPUT.DAT)

| INPUT.DAT | `input_handler_ptr` 0x932c8 | `joy_type` 0x9392e | 19 Hz `joy_timer_poll` 0x2ff60 |
|---|---|---|---|
| keyboard (anything else) | `input_kbd_null` 0x2ffa0 (does nothing) | 0 | no |
| "TM" ThrustMaster | `input_joy_tm` 0x2ffa8 | 1 | yes |
| "J2" | `input_joy_j2` 0x30194 | 2 | yes |
| "J3" | `input_joy_j3` 0x30304 | 0 | yes |

`player_drive_physics` calls the handler first. The keyboard throttle and steering code (§3.2, §3.3)
runs only when `joy_type == 0`. J3 therefore goes through the keyboard path: it writes fake key flags.

Joystick calibration is 20 bytes read to 0x8ec40. The words used are:

| Word | Meaning |
|---|---|
| 0x8ec42 | xmax |
| 0x8ec44 | xmin |
| 0x8ec46 | ymin |
| 0x8ec48 | ymax |
| 0x8ec4c | TM brake button mask |
| 0x8ec4e | special button mask |
| 0x8ec50 | fire button mask |

Axis readings are word 0x8ec6c (X) and word 0x8ec6a (Y). Buttons are active low on port 0x201.

The handlers alternate axes by frame parity (counter 0x8ec58): X on odd frames, Y on even frames.

```
steerX = (2*480*(X - xmin)) / (xmax - xmin) - 480        // 480 = phys_steer_max
pos    = ((Y - ymin)*100) / (ymax - ymin)                // 0..100
```

- **TM.** The handler sets `steer = steerX` directly.
  - If pos < 40, let f = 50 − pos.
    - Brake button up: `speed_fx += ((speed_fx >= 0 ? accel[speed>>5] : accel[0]) * f << 4) / fps`.
    - Brake button down: `speed_fx -= (accel[0]*f << 4) / fps`.
    - Either way, `analog_throttle = 1`.
  - If pos > 60: `speed_fx` moves toward 0 by `(pos − 50)*256` per frame. This step is **not**
    fps-scaled, and the result is clamped at 0.
  - Then word 0x9381c = **low** word of speed_fx. This is a bug, but drive_physics overwrites the
    value straight away.
- **J2.** Same as TM, but `steer = s − (s >> 2)` and there is no brake button.
- **J3.** On X frames, `key[Left] = steerX > 240` and `key[Right] = steerX < −240`. On Y frames,
  `key[Up] = pos < 40` and `key[Down] = pos > 60`.
- **All joystick types.** `key[Ctrl] = fire button down` and `key[Space] = special button down`.
- Full stick (f = 50) gives 50/16 ≈ 3.1× the keyboard acceleration.

For TM/J2, drive_physics then always takes the "coast" branch (§3.2). That branch applies drag and
clears `analog_throttle` before it is ever read (§3.4).

---------------------------------------------------------------------------------------------------
## 2. Timing

- **Tick.** `timer_tick_cb` 0x308fc is an HMI SOS timer event registered at **19 Hz** (0x30924,
  rate 0x13). Each tick increments the word `timer_ticks` 0x937ce and the word `ticks_this_window`
  0x937d4.
- **Game clock.** `game_clock_update` 0x30888 subtracts 18 from `timer_ticks` and increments
  `clock_seconds` 0x937cc. So the clock assumes 18 ticks per second and runs about 5% fast.
  `game_seconds` 0x933f4 is total ticks × 5/91.
- **Frame-rate measure** (main loop 0x105af..0x106dc). Every 4th frame:

```
slot = (slot + 1) & 3                                   // fps_sample_slot 0x937c8
t = ticks_this_window                                   // ticks during the last 4 frames
fps_samples[slot] = t ? (4*70) / (5*t) : 70             // 0x8f998[4]; = 56/t
fps_measure 0x937d0 = (s0 + s1 + s2 + s3) >> 2
update_framerate_tables(fps_measure); ticks_this_window = 0
```

  - Real frame rate = 4 frames / (t/19 s) = 76/t. So **fps_measure ≈ 56/76 × real fps = 0.737 ×
    real fps**: t = 2 gives 28 (38 real fps), t = 3 gives 18 (25.3), t = 4 gives 14 (19.0) and
    t = 8 gives 7 (9.5). Above 76 fps (t = 0) it saturates at 70.
  - It starts at 10 on level start (0x103fe).
  - `update_framerate_tables` 0x10844 treats fps = 0 as 10. It rebuilds the tables only when fps
    changed by more than 3 since the last rebuild (word 0x8e702 holds the last value):
    - `fps_div_table`[i] 0x8f9a0 = i·12/fps
    - `fps_mul_table`[i] 0x8f790 = i·fps/12
    - Each entry is forced to at least 1, except index 0 of div_table.
  - The **drive code divides by the word 0x937d0 directly.** The listing labels it
    `timer_ticks >> 16` because it is read as `dword[0x937ce] >> 16`.

**dt scaling.** There is no frame cap (engine.md §3). Rates written as `X / fps` per frame are
"X per game-second". One game-second is 56/76 = 0.737 real seconds, so a rate of X is
X × 76/56 ≈ **1.357·X per real second**, whatever the frame rate. That holds within the quantisation
of t.

Many effects are **per frame and not scaled**, so they speed up with frame rate:
- coast drag (§3.2)
- joystick brake (§1.3)
- gravity integration (§5.3: velocity is fps-scaled but position is not, so the real-time
  acceleration ∝ real fps)
- lift and water sinking (2 units per frame)
- the bump, intro and jump-decay timers (paced by `fps_mul_table[1]` = fps/12, which is roughly
  frame-rate independent)
- nitro_timer (40 frames)
- spin decay

**Port recommendation.** Run the simulation at a fixed step and use a constant `fps_measure`, chosen
as an exact original pair (real Hz = 76/t, fps_measure = 56/t):
- **38 Hz with fps_measure = 28** (t = 2, the original on a fast Pentium). This is the default
  recommendation, and the tables in §7 use it.
- **19 Hz with fps_measure = 14** (t = 4, a 486-class machine). Per-frame drag and gravity are then
  half as strong in real time.

Build the 0x8f9a0/0x8f790 tables once from that value. Render with interpolation if a higher display
rate is wanted.

---------------------------------------------------------------------------------------------------
## 3. `player_drive_physics` 0x1ad98

### 3.1 State and constants (`player_physics_init` 0x1ad00, called by `level_start`)

| Address | Name | Type | Init | Meaning |
|---|---|---|---|---|
| 0x93418 | speed_fx | s32 | 0 | speed << 8 (8.8) |
| 0x9381c | speed | s16 | | speed_fx >> 8, refreshed every frame |
| 0x937fe | steer | s16 | 0 | positive = left |
| 0x9340c | drift | s32 | 0 | 1/64 degree (§3.4) |
| 0x93428 | drift_rate | s32 | 0 | |
| 0x9342c | analog_throttle | s32 | 0 | |
| 0x93814 | reverse_limit | s16 | **−100** | |
| 0x93808 | coast_drag | s16 | **1** | speed units per frame |
| 0x937f8 | brake_rate | s16 | **−1000** | per game-second |
| 0x93806 | steer_rate | s16 | **1000** | per game-second |
| 0x93804 | steer_center | s16 | **1536** (0x600) | per game-second |
| 0x93810 | steer_max | s16 | **480** (0x1e0) | |
| 0x93800 | — | s16 | 3 | unused |
| 0x93812 | — | s16 | 395 (0x18b) | unused (only read as the low half of dword 0x93812) |
| 0x88cc8 | drift_divisor | s32 | 75 | data |
| 0x88ccc | drift_return | s32 | 320 | data |
| 0x88cd0 | drift_limit | s32 | 20 | data |

`accel_table` (s16, read as `dword[0x852a6 + 2i] >> 16`, so it starts at **0x852a8**), indexed by
`i = max(0, speed >> 5)`:

```
i      0  1  2   3   4   5   6  7  8  9 10 11 12 13 14 15 16 17
accel 48 64 96 128 112 112 96 96 80 80 64 64 48 32 32 32 16  0
```

There is **no separate top-speed clamp**. Entry 17 (speed 544..575) is 0, so the cab stops
accelerating at about 544. The array is not bounds-checked:
- Entries 18, 19 and 22, 23 are 0.
- Entry 20 (speed 640..671) is **13228** (0x33ac) and entry 21 is 9.
- From entry 24 on, the 8-byte records at 0x852d0 repeat (0x33ac, 9, …).

Speeds at or above 576 only happen after nitro (§3.7). Pressing Up at 640..671 then gives a huge jump
in speed. This is an original bug. A port should either clamp i to 17 or reproduce the bug on
purpose.

### 3.2 Throttle and brake

```
fps = word[0x937d0]
(*input_handler_ptr)()
sincos16(drift >> 2, &s, &c);  ca = abs(s16(c) >> 3)        // 256 when drift == 0 (always, see 3.4)
if key[0x48] && joy_type == 0:                               // Up
    i = max(0, speed >> 5)                                   // speed = previous frame's value
    a = (ca * accel[i]) / fps
    speed_fx += a
    if speed_fx < 0: speed_fx += a                           // double force while still rolling back
elif key[0x50] && joy_type == 0:                             // Down: brake, then reverse
    speed_fx += (brake_rate / fps) << 6                      // (-1000/fps)<<6
    if speed_fx < reverse_limit << 8: speed_fx = reverse_limit << 8
else:                                                        // coast (always taken for TM/J2)
    analog_throttle = 0
    if speed_fx < 0: speed_fx += coast_drag << 8; if speed_fx > 0: speed_fx = 0
    if speed_fx > 0: speed_fx -= coast_drag << 8; if speed_fx < 0: speed_fx = 0   // NOT fps-scaled
if speed_fx < reverse_limit << 8: speed_fx = reverse_limit << 8                   // -100.0
speed = s16(speed_fx >> 8)                                   // word 0x9381c
```

Up has priority over Down.

### 3.3 Steering (only when joy_type == 0)

```
r = steer_rate / fps;  ctr = steer_center / fps
if !key[0x38] && key[0x4b]:            // Left
    steer += r;  if steer > steer_max: steer = steer_max
    if steer < 0: { steer += ctr; if steer > 0: steer = 0 }
elif !key[0x38] && key[0x4d]:          // Right
    steer -= r;  if steer < -steer_max: steer = -steer_max
    if steer > 0: { steer -= ctr; if steer < 0: steer = 0 }
else:                                  // self-centring
    if steer > 0: { steer -= ctr; if steer < 0: steer = 0 }
    if steer < 0: { steer += ctr; if steer > 0: steer = 0 }
```

Steering does not depend on speed. Counter-steering returns at r + ctr per frame.

### 3.4 Drift / skid (0x1b023..0x1b20b): present in the code, inert in the shipped game

```
if analog_throttle != 0 && steer != 0:
    drift_rate += (((steer*3*ca) / drift_divisor) / fps) >> 4
elif speed > 10:
    k = drift_return / fps
    if drift > 0: drift_rate -= k  elif drift < 0: drift_rate += k
    if (drift_prev ^ drift) < 0:                        // drift changed sign last frame
        drift_rate >>= 1
        if (drift_rate > 0 && 2*k > drift_rate) || (drift_rate < 0 && -2*k < drift_rate):
            drift_rate = 0; drift = 0
else:
    heading += drift >> 2; drift_rate = 0; drift = 0     // fold into heading at low speed
drift_prev = drift
drift += (drift_rate << 4) / fps
L = drift_limit
if drift >  L*64: heading += (drift >> 2) - L*16; drift =  L*64      // excess becomes heading
if drift < -L*64: heading += (drift >> 2) + L*16; drift = -L*64
```

The rendered view is turned by `drift >> 2` (1/16°, at most ±20°), while the velocity follows
`heading`. Acceleration is scaled by |cos(drift)|.

**This never activates.**
- Only the TM/J2 handlers set `analog_throttle = 1`.
- With TM/J2, the coast branch of §3.2 always runs straight afterwards and clears it.
- Nothing else writes a non-zero value. The writers are 0x1ad00, 0x1aeae, 0x264b9, 0x26628,
  0x328d1, 0x4dd55 (all zero) and 0x300bb, 0x300f7, 0x3029f (cleared before use).

So drift, drift_rate and the view offset stay 0. A port can leave this out, or keep it behind a flag
to reproduce "intended" behaviour (GUESS about intent).

### 3.5 Heading and velocity

```
heading += (speed * steer / fps) >> 6          // word 0x8ec90; speed is the NEW value
if heading >= 0x1670: heading -= 0x1680        // (0x1670..0x167f go negative, then +0x1680 below)
if heading < 0:       heading += 0x1680
set_view_angle(heading)                        // view_cos 0x8ed28 = cos, view_neg_sin 0x8ed2c = -sin
vy8 = s16( (cos * speed / fps) >> 7 )          // word 0x93816
vx8 = s16( -((-sin * speed) / fps) >> 7 )      // word 0x93818  (== ((sin*speed)/fps) >> 7)
if word[0x9391c]:                              // collision enabled (set by reset_level_state)
    player_collide_prep()   0x25e30            // map-object effects, §4.4
    player_collide_map()    0x260c8            // walls, §4.1-4.3; may zero vx8/vy8
y8 += vy8;  x8 += vx8
cam.x = x8 >> 3;  cam.y = y8 >> 3
```

- **Turning.** At full lock the yaw rate is speed·480/1024 1/16° per game-second. That is a
  **fixed turning radius** of 2048·180/(π·steer) ≈ 117350/steer world units, which is **245 units**
  (about half a cell) at full lock, at any speed. This is pure kinematic steering: there is no grip
  limit and no understeer.
- **Speed in world units.** speed·2/fps per frame, which is 2·speed per game-second, or
  ≈ 2.71·speed per real second.

### 3.6 Derived numbers (fps_measure = 28 at 38 Hz; per real second)

| quantity | value |
|---|---|
| top speed (Up held) | 544 → vy8 = 310 per frame = 38.75 units per frame ≈ 1473 units/s ≈ 2.9 cells/s |
| 0 → 544 | ≈ 7.7 s (sum over bins of 32/(1.357·accel[i])) |
| accel at speed 0..31 / 96..127 | 65 / 174 speed/s |
| brake / reverse | (−1000/28)<<6 = −2240 per frame = −8.75 speed per frame ≈ −332 speed/s; 544 → 0 in ≈ 1.6 s |
| reverse max | −100 ≈ 271 units/s |
| coast drag | 1 speed per frame = 38 speed/s (19 at 19 Hz); 544 → 0 in ≈ 14 s |
| steer 0 → 480 | r = 35 per frame, 14 frames ≈ 0.37 s; centring 54 per frame |
| yaw at 544, full lock | (544·480/28)>>6 = 145 per frame = 9.06° per frame ≈ 344°/s |

### 3.7 Nitro (`game_key_commands` 0x2cd60)

```
if key[Tab]: key[Tab] = 0
    if nitro_count (word 0x925a4) != 0 && nitro_timer (0x937d8) == 0:
        nitro_timer = 40; speed = 700; nitro_count--; speed_fx = 700 << 8; sound_play(0x1e)
```

Nothing ever lowers the speed from 700 except coasting, braking and collisions. With Up held,
accel[21] = 9 raises it to 704, and from there accel[22] = 0 keeps it at **704 for good**. Speed
704 is ≈ 1906 units/s.

`nitro_timer` only drives the HUD blink (`hud_draw_boost` 0x2e424) and the camera tweak in
player_think, which has no visible effect (§6.3).

---------------------------------------------------------------------------------------------------
## 4. Collision

### 4.1 `player_collide_map` 0x260c8 (5 forward probes, swept against block walls)

```
wall_hit_sprite 0x93908 = 99; wall_hit_set 0x93914 = 99
if knockback_mag (0x938f8) != 0:
    sincos16(knockback_dir*16, &s, &c)
    ex = s16((s*knockback_mag) >> 15) + vx8 + slide_dx8;  ey = s16((c*knockback_mag) >> 15) + vy8 + slide_dy8
else:
    ex = vx8 + slide_dx8; ey = vy8 + slide_dy8
if ex == 0 && ey == 0: return
mdir = atan2_deg(ey, ex) * 16                 // direction of motion, 1/16°
ang[0..4] = { mdir-400, mdir+400, mdir-0xd0, mdir+0xd0, mdir }   // -25°, +25°, -13°, +13°, 0; each wrapped
                                              // to [0,0x1680); "angle ERROR!!!" if still out of range
mdir wrapped (<0: +0x1680; >0x1670: -0x1680)
for i in 0..4: sincos16(ang[i], &s, &c)
    P[i].x = ((s*120) >> 11) + (x8 >> 3);  P[i].y = ((c*120) >> 11) + (y8 >> 3)   // 120 units ahead
sweep_ref_z 0x938ee = word cam.z
for i in 0..4:
    d = (s16(P[i].x - prev[i].x), s16(P[i].y - prev[i].y))        // prev = wall_probe_prev 0x930c8
    hit = d != 0 ? collide_sweep_block_walls(P[i].x, P[i].y, -d.x, -d.y) : 0
    if hit: break
sweep_ref_z = 0
if !hit: prev[0..4] = P[0..4]; return             // prev is only updated when nothing is hit
y8 += wall_push_dy8 (0x93440);  x8 += wall_push_dx8 (0x93444)
knockback_mag = 0
md = mdir >> 4;  lo = md-45 (+360 if <0);  hi = md+45 (-360 if >359);  wa = wall_hit_angle 0x938f2
head_on = lo < hi ? (lo < wa && wa < hi) : (lo < wa || wa < hi)
if head_on:
    if speed > 48: player_take_damage(speed >> 7); player_bump_update()   // probably meant player_bump_start(0)
    sound_play(0x10)
    vx8 = vy8 = 0                                  // no movement this frame
    speed = -(speed >> 2); speed_fx = speed << 8   // bounce back at 1/4 speed
    analog_throttle = 0
else:                                              // glancing hit (> 45° from the wall normal)
    heading += (i == 0) ? +0x50 : -0x50            // ±5°, no speed loss; velocity is still applied this frame
```

- The probes start at the position after knockback and slide, but before this frame's velocity is
  added. Each one sweeps the path from its last non-colliding position to its current position.
- `wall_probes_reset` 0x25d10 sets all 5 to cam_pos when a level is entered (0x2c0c3, `enter_scity`,
  0x31168, 0x31205).
- The glance turn depends only on which probe hit. Probe 0 (−25°, the right-front side) turns left.
  Every other probe turns right, including the −13° probe on the right. This is an original quirk.
- Damage at speed 544 is 4. The call `player_bump_update` (0x2647f, made with eax = 0) only advances
  any bump already in progress; it does not start one.

### 4.2 `collide_sweep_block_walls(px, py, dx, dy)` 0x435c4

Arguments are in world units. The segment runs from P to P+(dx,dy), which is "current probe back to
previous probe". The two stack arguments are unused (`ret 8`). It returns 1 on a solid hit.

```
D = atan2_deg(-dy, -dx)                       // motion direction, degrees
lo = D-91 (+360 if <0); hi = D+91 (-360 if >359)
cell = &map[(px>>9) + W*(py>>9)]  (no bounds check);  cx0 = px & ~511; cy0 = py & ~511
lx = px & 511;  ly = py & 511;  DX = dx; DY = dy   (DXo = dx, DYo = dy kept)
repeat 2 times:                               // the start cell plus at most one neighbour
  blk = block_ptr_table[*cell & 0x7f]          // id 0 = NULL: no walls
  if blk && blk.nWalls > 0:
    st = blk.styles + 2*(blk.stylesPerVariant * ((*cell >> 8) & 3)) + 2*blk.nFloors
    for w in blk.walls (20-byte records, maps.md):
      if sweep_ref_z < w.zb && w.zb - w.height < sweep_ref_z:      // wall spans the EYE height (strict)
        front = lo < hi ? (lo < w.angle && w.angle < hi) : (lo > hi && (w.angle > lo || w.angle < hi))
        if (texflags[st.set*14 + st.spr] & 2) || front:            // single-sided walls: front side only
          AABB of wall (x..x+len*dx, y..y+len*dy) vs AABB of sweep (lx..lx+DX, ly..ly+DY),
          closed intervals; on no overlap: next wall
          wdx = len*w.dx; wdy = len*w.dy
          if wdx == 0:   hx = w.x;  hy = (DX ? (w.x - lx)*DYo/DXo : 0) + ly        // x = const wall
          elif wdy == 0: hy = w.y;  hx = (DY ? (w.y - ly)*DXo/DYo : 0) + lx        // y = const wall
          else:                                                      // diagonal, 22.10 slopes
             if DXo == 0: DXo = 1
             mw = (wdy<<10)/wdx;  ms = (DYo<<10)/DXo
             bw = w.y - ((mw*w.x)>>10);  bs = (py&511) - (((px&511)*ms)>>10)   // uses the START cell
             if ms == mw: mw++
             hx = ((bs-bw)<<10)/(mw-ms);  hy = bw + ((mw*hx)>>10)
             if !point_in_rect(hx,hy, wall bbox) || !point_in_rect(hx,hy, sweep bbox): next wall
          hit: wa = w.angle; if !front: wa = (wa+180) % 360 (wraps once)
               wall_hit_angle = wa;  wall_hit_set = st.set;  wall_hit_sprite = st.spr
               sincos16(wa*16, &s, &c)
               wall_push_dx8 = ((hx+cx0) - px)*8 - ((s<<6)>>11)    // end 8 units before the wall
               wall_push_dy8 = ((hy+cy0) - py)*8 - ((c<<6)>>11)
               if !(texflags[st] & 8): return 1                   // bit 3 = non-solid: keep scanning
      if w.stylefield < 0: st += 2*w.len - 2       // per-segment styles: only the FIRST segment's style is tested
      st += 2
  if 0 <= lx+DX <= 511 && 0 <= ly+DY <= 511: return 0
  if lx+DX > 511: DX = lx+DX-512; lx = 0;   cell += 1; cx0 += 512
  elif lx+DX < 0: DX = lx+DX;     lx = 512; cell -= 1; cx0 -= 512
  if ly+DY > 511: DY = ly+DY-512; ly = 0;   cell += W; cy0 += 512
  elif ly+DY < 0: DY = ly+DY;     ly = 512; cell -= W; cy0 -= 512
return 0
```

- **Wall geometry.** `w.angle` (word at wall+2) is set at BLK load to `atan2_deg(dx, -dy)`, which is
  the direction of the vector (−dy, dx). That is the wall's normal pointing **into** the wall from its
  solid, front side. A wall only blocks you when you move into its normal (within 91°), unless its
  texture is double-sided (`texture%d.dat` bit 1). Then you are pushed out along the reversed normal.
- **Height.** A wall only blocks the cab if it spans the eye height z (`zb − height < z < zb`). Kerbs
  and low walls whose top is below the eye (more than 20 units under it) are driven over.
- **Wall surface textures.** Texture flag **bit 3 (non-solid)** makes walls pass-through. The sweep
  still records `wall_hit_*` for them, which the bay-door check uses (§6.1).
- **Quirks.** The diagonal-wall intercept in the second cell mixes the start cell's local start point
  with the new cell's local wall coordinates. The vertical-wall case tests the remaining DX but divides
  by the original DXo. Reproduce both for exactness.
- `point_in_rect(px,py, rx,rw, ry,rh)` 0x43cac: `rx <= px <= rx+rw && ry <= py <= ry+rh`.

### 4.3 Outside the map and void cells

There is no bounds check on map indices. Reading outside the map is undefined (the original reads
whatever memory is there). Block id 0 (NULL) has no walls and no floors:
`floor_height_below` returns 0, so the eye target becomes −20 (§5.1). Levels are walled in by their
blocks.

### 4.4 Map objects (BLK objects, obj%d.dat behaviours)

**Detection** happens in the renderer, `render_draw_list` 0x40964 (0x40a7c..0x40bbd). At the start of
each frame's render it sets `mapobj_hit_count` 0x938fe = 0.

`obj_draw_world` 0x42730 transforms each drawn static object into view space and stores word 0x93448
(view x, lateral, + = right) and word 0x9344a (view z, depth). The object position is snapped to the
32-unit grid. This happens before any culling. Then:

```
if -50 < vx < 50:
    if speed > 0 && 0 < vz < 100  ||  speed < 0 && -100 < vz < 0:
        mapobj_hits[count++] = { vx, obj.page (word +6), obj.sprite (byte +8) }   // 0x93520, 6 bytes each
```

- Only objects in cells that were actually drawn are tested, and the test is done in the **view**
  frame, which includes `look_dir`. Looking sideways (F1/F3) therefore "hits" objects beside the cab
  instead of in front of it. That is an original quirk.
- The camera position used lags one frame (§6.1).
- The record array is not bounds-checked.

**Response** is `player_collide_prep` 0x25e30, called from drive_physics after velocity is computed.
It uses **entry 0 only**, from the previous frame's render. The behaviour comes from
`b = objdat_line[page][sprite]`, where 0x8f120 holds the line pointers and the digit has already had
'0' subtracted:

```
slide_dx8 = slide_dy8 = 0;  if count <= 0: return
switch b:
 case 4,5,6 (slide): s = b==4 ? speed>>2 : b==5 ? speed : speed*2      // s16
     // Push sideways, AWAY from the object, by |s|*2/fps world units this frame.
     // cos/sin = view_cos and -view_neg_sin, which still hold the CAR heading here.
     // R = (-cos, +sin) is the car's right vector. vx0 = mapobj_hits[0].view_x.
        s>0,  vx0<0 : dx = (-((cos*s)/fps))>>7 ; dy = ((sin*s)/fps)>>7     // +R*s: object on left, push right
        s>0,  vx0>=0: dx = (  (cos*s)/fps )>>7 ; dy = (-((sin*s)/fps))>>7  // -R*s: push left
        s<=0, vx0>0 : dx = (-((cos*s)/fps))>>7 ; dy = ((sin*s)/fps)>>7     // +R*s (s<0): push left
        s<=0, vx0<=0: dx = (  (cos*s)/fps )>>7 ; dy = (-((sin*s)/fps))>>7  // -R*s (s<0): push right
     (each product uses the s32 view_cos / view_neg_sin; "-sin*s/fps" is computed as (neg_sin*s)/fps)
     x8 += dx; y8 += dy;  slide_dx8 = dx; slide_dy8 = dy        // these words also feed the wall sweep
 case 7 (stop, no bounce): if word 0x938c6 == 1 (ram weapon active): 0x938a0 = 5   // object gets rammed
                           else speed = 0, speed_fx = 0
 case 8 (stop & bounce):   if 0x938c6 == 1: 0x938a0 = 5
                           else speed = (speed >> 1) - speed  (≈ -speed/2), speed_fx = speed << 8
 case 9 (tree):            if speed_fx > 0xa00 (10.0):
                               speed_fx -= fps_div_table[200] * 50       // (2400/fps)*50
                               if speed_fx < 0x3c00: speed_fx = 0x3c00   // never below 60.0 (quirk: 10..60 jumps UP to 60)
 case 0..3: nothing.     // 1 weak jump, 2 jump, 3 big jump are NOT implemented by the shipped code
speed (word 0x9381c) is written back (cases 7 and 8 change it). Case 9 leaves word speed unchanged until next frame.
```

- These cases do not cause damage or sound.
- The velocity for this frame has already been computed, so a stop takes effect on the next frame.
- **GUESS (unverified):** for cities other than PCITY the record's page word is 0, so the first
  obj%d.dat line applies.

### 4.5 Street-pool objects and vehicles (`player_collide_objects` 0x26c48)

For each of the 20 street-pool slots (indices at word 0x930f8 + 2i): skip the slot if
`obj+0x48 == 0` or `obj+0x3e == 0`.

`obj_overlaps_player` 0x43e58 tests these boxes (closed intervals):
- the cab: [cam.x−32, cam.x+32] × [cam.y−32, cam.y+32] × [cam.z−10, cam.z+10];
- the object: centre (+8, +0xc, +4) with half-sizes r = word +0x3e in x and y, and h = word +0x42 in z.

The cab is a **64×64×20 box**. The **first** overlapping slot whose class has a handler dispatches
on it (word +0x24, table 0x26c1c) and the function returns. Classes 1, 2, 9, above 10 and the
negative ones (−1 before init, compared unsigned) go to 0x26d23, the loop's increment: they are passed
over and the next slot is tested (actors_spec §8.1). The handlers:

| class | handler | effect on the cab |
|---|---|---|
| 0 | `player_hit_pushable` 0x4dcc4 | If the object is still (+0x4c == 0): it gets heading = car heading and speed (speed>>2)+16. Cab: `speed = speed − (speed>>1)`, speed_fx = the new speed << 8, vx8 = vy8 = 0, analog_throttle = 0, sound 0x10 if the object is ahead. Otherwise: object hp (+0x46) = 0, `player_take_damage(12)` and one extra `player_bump_update`. |
| 3 | `player_hit_vehicle` 0x14a6c | below |
| 4 | `player_hit_ped` 0x1dcd4 | Pedestrian. The cab's speed is untouched. A ped in state 0xb calls `player_hit_knockback` 0x142c8. |
| 5 | `cityobj_hit` 0x4c65c | explodes: `player_take_damage(word 0xa9166)`, bump(0), **jump(0x1e)** |
| 6 | `cityobj_knocked` 0x4c800 | object flies off with speed (speed>>3)+24; bump(0), damage(word 0xa9166) |
| 7 | 0x4e618 | if the object has hp: it takes speed (speed>>3)+4 and sound 0x10 plays |
| 8 | 0x4e67c | mine-like: `player_take_damage(4)`, bump(0), jump(0x14) |
| 10 | 0x4cbf0 | like class 6, but the object explodes |

**`player_hit_vehicle` 0x14a6c.** The cab has mass 10; the enemy has mass m = word obj+0x68 and
velocity (word +0x10, +0x12).
- If the enemy state (+0x48) is 9: bump(0), destroy it (0x20f44), state 3. Return.
- If its state is 3: return.
- If the ram weapon is armed (word 0x9388a == 1) and the enemy is ahead (`enemy_side_of_player`
  0x15070 == 1): ram it (0x2df1c), bump(0), destroy it.

Otherwise, momentum exchange:

```
px = vx8*32, py = vy8*32
cx = (10*px + m*(e.vx*512 - px)) / (10+m);   cy likewise
enemy dir  (+0x5a) = atan2_deg(py + cy - e.vy*256, px + cx - e.vx*256)
enemy spd  (+0x58) = (sqrt(...) + 1024) >> 1           (x87 fsqrt, 16-bit +0x400 on the high byte, then >>1)
knockback_dir 0x93910 = atan2_deg(cy, cx)
knockback_mag 0x938f8 = (sqrt(cx²+cy²) + 1024) >> 1
sound 0x10 if speed > 192 || knockback_mag > 192 || e.speed(+0x4c) > 16 || e.spd > 16
dmg = min(speed >> 6, 5)                                  // damage dealt to the enemy
```

The outcome depends on `side = enemy_side_of_player(slot)`, the relative bearing of
(enemy − cam + v/8) against the heading: 1 is within ±45° ahead, 2 is 45..135 (left), 0 is 135..225
(behind) and 3 is right. Headings are compared after `heading_quantize4` 0x25cd0, which maps 45..135°
to 90, 135..215° to 180, 215..315° to 270 and everything else to 0.

- **Ahead (1):**
  - Enemy parked (+0x4c == 0): enemy hp −= dmg; cab speed = 0.
  - Same quantised heading (rear-ending it): knockback_mag = 0; cab speed = old knockback_mag >> 4;
    enemy +0x4c += 2.
  - Opposite heading (head-on): cab speed = 0, enemy stops, enemy hp −= dmg. Also
    `player_spin_add(rand%4 + 2, +1)`, and a screen effect if m ≥ 15 and enemy speed > 4.
  - Otherwise: cab speed = 0, enemy hp −= dmg.
- **Behind (0):** if enemy speed > 16, spin(rand%4 + 4, +1). Cab speed += enemy_speed·8 (it gets
  shunted). The enemy stops.
- **Side (2/3):** if enemy speed > 12, spin(enemy_speed >> 2, −1 for left, +1 for right).
  `player_take_damage((m/10)·(enemy_speed >> 2))` if that is positive. Cab speed = 0.

**`player_hit_knockback` 0x142c8.**
```
k = mass
knockback = ((2*e.v - v8/8)*k + (v8/8)*10)/(k+10)
dir = atan2_deg(that y, that x), mag = sqrt(...)
speed = 0; word 0x93860 = 0
```

### 4.6 Knockback and spin

`player_apply_knockback` 0x25d7c runs before the physics:

```
if knockback_mag: sincos16(knockback_dir*16, &s, &c)
    x8 += s16((s*knockback_mag) >> 15);  y8 += s16((knockback_mag*c) >> 15)    // mag/16 eighths max per frame
    knockback_mag = max(0, knockback_mag - fps_div_table[128])                 // 1536/fps per frame
```

Spin is described in §6.2.

### 4.7 Damage (`player_take_damage(d)` 0x31f88)

```
if armour (word 0x9259c):
    armour -= d
    d >>= table[0x88c34 + 2*armour_level]   // armour_level = word 0x92598; table: 0,1,2,3
    if d < 0: d = 0
    if armour <= 0: armour = armour_level = 0
hull (word 0x93920) = max(0, hull - d)
0x2eef0(d)                                  // HUD
```

Hull and armour have **no effect on handling**: no damage slowdown exists.

---------------------------------------------------------------------------------------------------
## 5. Height: floors, eye, gravity, jumps, lifts, water (`player_block_triggers` 0x316c0)

### 5.1 Floor probes

`floor_height_below(x, y, zref)` 0x41484 (names_render):

```
blk = block_ptr_table[map[x>>9 + W*(y>>9)] & 0x7f];  if !blk: return 0
lx = x & 511; ly = y & 511; best = 32000
for f in blk.floors (18-byte FLOOR records, maps.md):
    if f.v0.y >= f.v2.y: continue                       // floors only; v0.y > v2.y are roofs (5.4)
    if v0.x*32 <= lx <= v2.x*32 && v0.y*32 <= ly <= v2.y*32:   // AXIS-ALIGNED rect v0..v2, inclusive
        z = f.h*4 + 20
        if z < best && z >= zref: best = z               // highest surface that is not above zref
return best == 32000 ? 0 : best
```

- Floors are flat. Ramps are made of stepped flat floors.
- Vertices v1 and v3 are ignored, so non-rectangular floors are treated as their v0..v2 box.
- `get_ground_height(x, y)` 0x41594 returns the lowest surface (largest z) under the point. Its "none"
  check compares the −32000 sentinel against +32000, so it returns −32000 when nothing is found (a bug;
  only the water code uses it).

### 5.2 Eye target (0x3188b..0x31b08)

```
P(a) = (cam.x + ((sin(a)*100) >> 11), cam.y + ((cos(a)*100) >> 11))       // radius 100
for a in { heading-400, heading+400, heading+0x9b0, heading+0xcd0 }:      // -25°, +25°, 155°, 205° = 4 corners
    h = floor_height_below(P(a), cam.z) - 20
    if h < eye_target - 20: h = eye_target        // eye_target = word 0x93928 from the PREVIOUS frame
    T = min(T, h)                                 // (first probe initialises T)
hc = floor_height_below(cam.x, cam.y, cam.z) - 20;  if hc < T: T = hc     // centre: no clamp
eye_target = T
```

- The eye is **20 units above the highest floor under any corner or the centre**, taking only floors
  at or below the current eye (z ≥ cam.z).
- **Step-up limit: 20 units.** A floor counts only if it is not above the eye. A higher surface, such
  as a deck above you in KCITY or a building roof, is ignored. A lower deck under you is also ignored,
  because the highest qualifying floor wins.
- **Multi-storey roads (KCITY)** follow from this rule. You stay on the level you are on. Driving off
  an edge makes T drop and you fall (§5.3). Stepped ramps lift you up to 20 units per step.
- A corner over a void cell (id 0) gives 0 − 20 = −20. Because the minimum wins, this can lift the
  eye.

### 5.3 Vertical motion when grounded (`airborne` 0x937e0 == 0; 0x31b41..0x31c37)

```
if eye_target > cam.z && water_state != 2:
    vz += fps_div_table[160]              // 1920/fps per frame (word 0x937ee)
else:
    vz = 0; cam.z = eye_target            // snap UP immediately (step up, landing)
    if cur_road_type == 16 && water_state == 0: water_state = 1; load "wave.spr"     // fell into water
cam.z += vz >> 6
if cam.z > eye_target:                    // overshoot
    cam.z = eye_target; vz = 0; (same water check)
```

- Falling acceleration is (1920/fps)/64 units per frame², and position integration is per frame.
- At 38 Hz with fps 28 that is 68/64 per frame², ≈ 1534 units/s².
- At 19 Hz with fps 14 it is 137/64 per frame², ≈ 773 units/s².
- So gravity in real time grows with the frame rate.

### 5.4 Jumps and the roof check

`player_jump_start(n)` 0x31f44 (named `player_shake_start` in names_core):

```
if !airborne: vz = n << 4; airborne = 1; jump_phase (0x937f2) = -1; jump_bounces (0x937f0) = (n<<4) >> 3
```

Callers:

| Caller | n |
|---|---|
| Z key | 0x20 |
| `cityobj_hit` | 0x1e |
| class-8 objects | 0x14 |
| mines 0x2166e, 0x22f20 | GUESS |

Roof check (0x31b01): if `jump_phase < 0` and `r = roof_height_above()` (0x4168c) is non-zero and
`cam.z − r < 50`, then vz = 0 and jump_phase = 1. That is a head bump.

`roof_height_above` (0x4168c):
- It looks at floors with v0.y > v2.y in the cam cell, using the rect v3..v1 (x from v3.x to v1.x,
  y from v3.y to v1.y).
- It returns the largest `h*4 − 20` that is ≤ cam.z, or 0 if there is none.

Airborne motion (0x31c37..0x31d61):

```
if jump_phase < 0:                        // rising
    cam.z -= vz >> 6
    if counter 0x93934 == 0: vz -= 192    // 0x93934 cycles fps_mul_table[1]..0, i.e. every fps/12+1 frames
    if vz < 0: vz = 0; jump_phase = 1
else:                                     // falling
    cam.z += vz >> 6
    if vz < 0x300: vz += 192              // terminal 12 units/frame
    if cam.z >= eye_target:               // landed
        jump_bounces--
        if jump_bounces <= 0: cam.z = eye_target; airborne = 0
        else: if bump_step == 0: bump_row = 4, bump_step = 1      // landing squash (5.5)
              airborne = 0; cam.z = eye_target; jump_phase = -1; vz = jump_bounces*2
              // the grounded code zeroes vz on the next frame: there is no second hop
```

- A jump only moves the **camera** z. Horizontal driving and steering carry on in the air, and
  collisions use the same eye z.
- Z jump at 38 Hz: vz = 512, so the cab rises 8, 8, 8, 5, 5, 5, 2, 2, 2 units (about 45) and then
  falls about 6 frames.
- obj%d.dat jump behaviours 1..3 are not hooked to this (§4.4).

### 5.5 Camera bump (`player_bump_update` 0x31eac, `player_bump_start(row)` 0x31f20)

- `player_bump_start(row)`: if bump_step == 0, then bump_step = 1 and bump_row = row.
- `player_bump_update`:

```
if bump_step:
    cam.z += bump[row][bump_step]                 // s16 at 0x88b90 + 32*row + 2*step
    if --bump_counter (0x88c32) < 0:
        if bump[row][bump_step+1] == 99: bump_step = 0      // counter stays negative
        else: bump_step++; bump_counter = fps_div_table[1]  // max(1, 12/fps): 1 at fps >= 7
```

Each step is applied for counter+1 frames (2 frames at fps ≥ 7). Rows (step 1..n, then 99):

```
row 0: 8 -4 4 -8 10 -10 3 -10 5 -2 4 -2 2 0
row 1: -10 10 -8 8 -6 6 -4 4 -2 2 -1 1 0 0
row 2: -6 6 -4 2 -6 2 4 -2 2 2
row 3: 2 -2 1 1 -2 1 -1
row 4: 5 4 3 2 1 -1 -2 -4 -5 -3 -2 2          // landing
```

Each row sums to 0. Because block_triggers re-targets z every frame (it snaps up and falls with
gravity), the bump is a short visual jolt.

Callers: row 0 for most hits (vehicles, pedestrians, city objects, `cityobj_hit`) and row 4 for
landing. Rows 1..3 come from other callers (GUESS).

### 5.6 Lifts, water and the scripted camera

**Lifts** (0x317a1..0x3188a).
- Condition: zone (word 0x9391a) == 3 (JCITY) with cur_block_id 0x67 or 0x70, or zone == 2 (PCITY)
  with block 0x29. The cam must also be at least 8 units inside the cell
  (8 ≤ cam.x % 512 ≤ 0x1f8, same for y; C `%`).
- Then:

```
on_lift 0x88a6a = 1
top = (zone == 3 && block == 0x67) ? -92 : -200
if cam.z <= top: return
cam.z -= 2;  if cam.z < top: cam.z = top + 10          // (only for odd z)
return                                                 // the whole floor/gravity code is skipped
```

  The lift rises 2 units per frame, which is not fps-scaled. Leaving the cell returns control to
  §5.2/§5.3.

**Water** (0x3172d..0x3179c). It starts when the cab is grounded on a COLLDAT type 16 cell
(§5.3: water_state = 1). From the next frame:

```
g = get_ground_height(cam.x, cam.y) - 20
if g < cam.z: (stop CD audio if cdtype 0x8e700 == 0); water_state = 2; speed_fx = 0
cam.z += 2                                             // sink 2 units per frame
if g + 50 < cam.z: game_state = 2                      // drowned: game over
```

**Intro and death camera** (`player_cam_script` 0x31604, player_state 1 and 3).
- Row r = word 0x9380e − 1, index i = word 0x937f6.
- If `word[0x88a6e + 0x34*r + 2*i] == 99` the script ends (0x9380e = 0). Otherwise
  `cam.z = word[0x88a6e + 0x34*r + 2*i]`, and every `fps_mul_table[1]` frames i++.
- row 0 (start): `12 10 8 6 4 2 0 -2 -4 -5 -5 -4 -3 -2 -1 0 1 2 1 0 0 0 0 0 0`
- row 1 (death): `0 2 4 6 8 10 12 14 12 10 8 7 8 9 10 11 12 13 12 11 12 12 12 12 12`

---------------------------------------------------------------------------------------------------
## 6. Other per-frame effects on driving feel

### 6.1 Camera lag and bay doors (`player_terrain_effects` 0x26514)

```
if speed < 0: wall_hit_set = wall_hit_sprite = 99; return
cam.x -= vx8 >> 3;  cam.y -= vy8 >> 3          // render/collide at the PRE-move position (x8/y8 untouched)
for e in bay_door_tables[zone] (0x8625c; {set, sprite, type}, set 99 ends):
    if e.set == wall_hit_set && e.sprite == wall_hit_sprite
       && wall_hit_angle within (heading_deg-30, heading_deg+30) (same wrap test as 4.1):
        wall_hit_* = 99; speed = speed_fx = analog_throttle = 0; word 0x93802 = e.type
        if 10 <= e.type <= 14: zone_teleport(e.type); screen_request = 0
        elif e.type == 4: screen_request = 3        // exit terminal
        else: screen_request = 1                    // bay / shop
        return
```

When driving forward, the camera (render position, the map-object test and the street-object box on
the next frame) lags one frame behind the physics position: at top speed that is about 39 units at
38 Hz. Reverse has no lag.

Door tables, as (wall set, sprite, type):

| Zone | Entries |
|---|---|
| CITY | (5,2,1) (5,3,1) (5,4,4) (5,5,4) (12,6,3) (12,7,3) |
| KCITY | (5,2,1) (5,3,1) (10,6,3) (10,7,3) (10,9,4) (10,10,4) |
| PCITY | (2,6,3) (2,7,3) (3,8,1) (3,9,1) (3,10,4) (3,11,4) |
| JCITY | (3,0,1) (3,1,1) (2,8,3) (2,9,3) (2,10,4) (2,11,4) |
| WCITY | (1,2,1) (1,3,1) (1,6,3) (1,7,3) (1,4,4) (1,5,4) |
| SCITY | none |

Type 3 = Weapon King, 1 = repair (GUESS from the bay screens), 4 = exit terminal.

### 6.2 Spin (`player_apply_spin` 0x32008, `player_spin_add(n, dir)` 0x32068)

- `player_spin_add(n, dir)`: if spin_frames ≤ n, spin_dir 0x937fc = dir. Then spin_frames 0x9380a += n.
- Each frame: if spin_frames, `heading += (spin_dir == 1 ? +16 : -16) * spin_frames` (with wrap), then
  spin_frames--.
- So a spin of n frames rotates the heading by n + (n−1) + … + 1 degrees. Velocity follows the
  heading.

### 6.3 Nitro camera tweak (player_think 0x31258)

While nitro_timer is running and the cab is not airborne, cam.z is increased by 1 per frame while it
is < 10. `player_block_triggers` snaps z back to eye_target in the same frame (§5.3 else-branch), so
this has **no visible effect**.

### 6.4 View heading (`player_update_view_heading` 0x1b340)

```
view_heading (word 0x9387c) = heading + (drift >> 2) + 16*look_dir
if > 0x1670: -= 0x1680;  if < 0: += 0x1680
set_view_angle(view_heading)
```

`drift` is always 0 (§3.4). `look_dir` 0x93930 is ±90 or 0 (F1/F3/F2). There is no other look or
camera offset. The renderer spec's "look offset" 0x9340c is this drift term.

### 6.5 Hazard cells (`player_hazard_damage` 0x32114)

On COLLDAT types 14/15:
- If the protection counter (word 0x92594) is 0: `player_take_damage(1)` and sound 0x27 every
  `fps_mul_table[4] + 1` frames (counter 0x88c3c).
- Otherwise the counter is decremented once per clock second (sound 0x27).

Off hazard cells, if an upgrade (word 0x92590) is fitted, the counter regains 1 per clock second
(2 on block 0x71), up to `word[0x9156c + 8*upgrade]`. There is no effect on speed.

### 6.6 HUD and sound fed by the driving state

- **There is no speedometer.** No HUD routine reads speed.
- `hud_draw_steering` 0x2f828 shows steer as frame 0..6, with breakpoints −350/−210/−70/70/210/350:
  - frame 0 if steer < −350;
  - frame 1 if steer < −210;
  - frame 2 if steer < −70;
  - frame 3 if steer is in −70..70;
  - frame 4 if steer is in 71..210;
  - frame 5 if steer is in 211..350;
  - frame 6 if steer > 350.
- `hud_draw_boost` 0x2e424 shows nitro_count and blinks while nitro_timer runs.
- Engine sound (`sound_engine_update` 0x4aca6) runs every frame:
  `pitch = min(|speed|, 350)*0x745d/350 + 0x8ba2`. That is 16.16 relative to the sample rate, from
  0.545 at idle to 1.0 at speed ≥ 350.

---------------------------------------------------------------------------------------------------
## 7. Port checklist (fixed 38 Hz, fps_measure = 28)

Table values at fps 28:

| Table entry | Value |
|---|---|
| fps_div[1] | 1 |
| fps_div[128] | 54 |
| fps_div[160] | 68 |
| fps_div[200] | 85 |
| fps_mul[1] | 2 |
| fps_mul[4] | 9 |
| fps_mul[8] | 18 |

1. Input: Up, Down, Left, Right, Alt, Tab, Z, Ctrl, Space and F1..F3 as in §1.2. Joystick paths are
   optional.
2. Speed (§3.2), steering (§3.3), heading and velocity in 1/8 units (§3.5). Skip drift (§3.4).
   Decide whether to clamp accel_table at index 17.
3. Map-object reaction from the previous render (§4.4) → wall probes and sweep (§4.1/4.2) →
   integrate.
4. Street-object box and the vehicle exchange (§4.5); knockback, spin and damage (§4.6, §6.2, §4.7).
5. Eye target from 5 floor probes with the 20-unit step rule, gravity, jump, roof check, lifts and
   water (§5).
6. Camera lag, bay doors, bump and view heading (§6).

Unverified (GUESS): T key meaning; Enter/F10 sounds; menu use of `kbd_arrows_autorepeat_off`; the
callers and use of bump rows 1..3; bay type 1 = repair; the PCITY-only page assumption in §4.4; mine
jump strengths; the exact field meanings of street objects (+0x4c speed, +0x68 mass) in §4.5.
