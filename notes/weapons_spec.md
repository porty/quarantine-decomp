# Quarantine weapons, projectiles, effects and destruction: implementation spec

This spec was derived from SKIPIT.EXE. The code object is at 0x10000 and the data object at 0x80000.
- Each rule gives its address.
- Ghidra output was used only as a guide. Arithmetic and 16.16 word addresses were checked in the
  disassembly (`tools/core_funcs.py dis`).
- **GUESS** marks anything not checked instruction by instruction.
- New names are in `tools/names_weapons.txt`.

Read this together with:
- `engine.md` §3-4 (object table)
- `driving_spec.md` (§1.1 key latches, §2 timing, §4.2 `collide_sweep_block_walls`, §4.5 street-pool
  collisions, §4.7 `player_take_damage`)
- `cockpit_hud_spec.md` (§3.8 ammo/icon, §3.14 overlays and firing animations, §3.15 windscreen
  effects, §5.1 ticker)
- `renderer_spec.md` (§7.3 `actor_draw`, §8.4 tint tables)

---------------------------------------------------------------------------------------------------
## 0. Conventions

**Pseudocode.**
- `>>` on signed values is an arithmetic shift.
- `/` is C division, which truncates toward 0.
- `s16(x)` means the value is truncated to 16 bits.
- Many globals are read as `dword[X] >> 16`. This spec always names the **word** that is actually read
  (X+2).

**Object record.** Records are 0x7c bytes at 0x8fc20 + 0x7c·slot. `o.NN` is the s16 at obj+0xNN unless
noted. The slot that is running is byte 0x9394e.

| off | meaning |
|---|---|
| +0 | think ptr (0 = free) |
| +4 | z (s16; **down-positive**; ground floor is z = +20, eye on the ground is z = 0) |
| +8, +0xc | x, y (s32 world units, 512 per map cell) |
| +0x10, +0x12 | vx, vy (s16 units per frame) |
| +0x16 | size (sprite scale, see §2.9) |
| byte +0x20 | frame / animation counter |
| byte +0x21 | sub-mode or lifetime byte (99 = "silent explosion") |
| +0x24 | collision class: 0 pushable, 1 turret, 3 vehicle, 4 pedestrian, 5/6/10 city objects, 7 toilet, 9 launcher, 99 enemy mine/bomb |
| +0x28 | behaviour / type |
| +0x32 | enemy fire cooldown |
| +0x3e | collision half-width r (0 = not collidable) |
| +0x42 | collision half-height h |
| byte +0x44 | last-hit cause (weapon slot+1 and others, §4.1) |
| +0x46 | hp |
| +0x48 | state (0 = inactive for street-pool tests) |
| +0x4a, +0x52 | headings (whole degrees unless noted) |
| +0x4c | speed (usually an index into `fps_div`) |
| +0x70 | mission-target flag (§4.4) |

**Timing** (driving_spec §2). The port runs at a fixed 38 Hz with `fps_measure` = 28.
- `fps_div[i]` = word 0x8f9a0[i] = i·12/fps. The minimum is 1, except fps_div[0] = 0.
- `fps_mul[i]` = word 0x8f790[i] = i·fps/12, minimum 1. Both tables have 256 entries.

Values at fps 28:

| i | fps_div[i] | fps_mul[i] |
|---|---|---|
| 1 | 1 | 2 |
| 2 | 1 | 4 |
| 3 | 1 | 7 |
| 5 | 2 | 11 |
| 6 | 2 | 14 |
| 8 | 3 | 18 |
| 10 | 4 | 23 |
| 12 | 5 | 28 |
| 16 | 6 | 37 |
| 18 | 7 | 42 |
| 20 | 8 | 46 |
| 40 | 17 | 93 |
| 45 | 19 | 105 |
| 48 | 20 | 112 |
| 50 | 21 | 116 |
| 60 | 25 | 140 |
| 64 | 27 | 149 |
| 80 | 34 | 186 |
| 90 | 38 | 210 |
| 96 | 41 | 224 |
| 100 | 42 | 233 |
| 112 | 48 | — |
| 120 | 51 | 280 |
| 128 | 54 | — |
| 240 | 102 | — |

**`anim_tick` (word 0x93934)** is a 12 Hz divider. It is **not** a pause flag, so cockpit_hud_spec §5.1
is wrong to call it "paused".
- `player_think` runs `if (--anim_tick < 0) anim_tick = fps_mul[1]` (0x3136a).
- So `anim_tick == 0` on one frame in `fps_mul[1]+1`. At 38 Hz that is every 3rd frame.
- Throughout this spec, **`tick`** means "this frame has anim_tick == 0". Code that does
  `cmp word [0x93934],0; jne skip` acts only on tick frames.

**FIRE animation clock** (`player_think`):

```
if (--fire_div(0x9392c) < 1) { fire_div = fps_mul[1]; fire_phA(0x93936) = (fire_phA+1) % 6; fire_phB(0x93932) likewise }
```

Both phases are reset together (0x3273a), so they are always equal.

**Angles.** 1/16° (0x1680 = 360°) where marked `a16`; otherwise whole degrees.
- 0 faces +y, 90° faces +x, and a larger heading turns left.
- `sincos16(a16, &s, &c)` returns 1.11 fixed point.
- `atan2_deg(Y, X)`: eax = Y, edx = X. It returns the compass direction of (X, Y) in degrees.
- The **bearing idiom** `atan2_deg(cam.x−ox, oy−cam.y) + 90` (wrapped) equals the bearing from the
  object to the cab.

**Player headings** (set at the end of `player_think` 0x31555..0x315e0, just before
`game_key_commands`):

| name | address | value |
|---|---|---|
| `heading` | word 0x8ec90 | cab heading, a16 |
| `view_heading` | word 0x9387c | heading + look offset |
| `fire_heading` | word 0x93882 | view_heading − look_dir·16, wrapped. This is the cab's forward direction. The high word of the same dword, **word 0x93884, is `current_weapon`**. |
| `aim_heading` | word 0x9388c | heading + look_dir·16, wrapped. This is where the player is looking (F1/F3). |

**Movement helpers** (they act on the current slot unless a slot is given):

```
obj_set_velocity_polar(a16, i)  0x2d50c: vx = s*fps_div[i]>>11; vy = c*fps_div[i]>>11   (i<0: -fps_div[-i])
obj_set_velocity_fps(a16, i)    0x2d616: same, i >= 0 only
obj_set_velocity_raw(a16, v)    0x2d5ac: vx = s*|v|>>11; vy = c*|v|>>11                 (not fps scaled)
obj_move_polar(a16, i)          0x2d67c: obj_set_velocity_polar(a16, i); x += vx; y += vy
obj_add_player_velocity()       0x2dc4c: x += vx8>>3; y += vy8>>3        (one frame of cab motion; vx8 = word 0x93818, vy8 = 0x93816)
obj_spin(n)                     0x2dc9c: +0x14 += n*16, wrapped
obj_place_from_cab(deg, d)      0x2d834: pos = cam + (s,c)(heading + deg*16)*d >> 11   (negative deg = to the right)
obj_place_from_cab_slot(slot, deg, d) 0x2d99c
obj_place_self_from_view(deg, d) 0x2d8e8 and obj_place_from_view(deg, d, slot) 0x2e058: same, around view_heading
obj_offset_polar(slot, a16, d)  0x2d760 / obj_offset_self_polar(a16, d) 0x2d7c8: pos += (s,c)(a16)*d >> 11
obj_gravity_to_floor(off)       0x24c34:
    fl = floor_height_below(x, y, z) + off
    if z < fl: { if o.34 < fps_mul[16]: o.34++;  z += o.34 }
    if z > fl: { z = fl; if o.34 == fps_mul[16]: return 1 /*hard landing*/; o.34 = 0 }
    return 0
```

**Spawning.**
- `obj_spawn(think, group)` 0x32acc returns the first free slot in the group, or 0 if there is none.
  - Group 0 is slots 0..9.
  - Group 1 is slots 10..29 (the street pool).
  - Group 2 is slots 30..49.
  - Group −1 is any slot.
  - It sets +0 = think and clears dword +0x1c. Nothing else is cleared, so **new objects inherit the
    slot's stale fields** unless the spawner sets them.
- Weapons are fired from `player_think` (slot 0). `obj_run_all` walks the slots in ascending order, so
  a newly spawned projectile in slot ≥ 30 **runs its first think in the same frame**.

**Draw list.** `drawlist_add(frame, set, x, y, z, size)` 0x412e0 and `drawlist_add_ex(..., tint)` 0x4138c
queue an `actor_draw` entry (renderer_spec §7.3). The list holds at most 40 entries per frame (word
0xa166a); extra entries are dropped.
- The frame byte (+0x14) doubles as the flags byte: 0x80 means composite (low 5 bits = part count) and
  0x40 means mirrored. "0x81" is a single-part composite whose `set` is a pointer to an 8-byte part
  `{u32 &setptr, u8 frame, s8 dx, s8 dy}`.
- Plain `drawlist_add` does **not** write the tint byte +0x15, so the stale value from that list index
  is used (quirk). A port should use "no tint".

**Sprite bank pointers** (from `load_effect_sprites` 0x2c328 and `load_weapon_sprites` 0x2c484; every
3D bank is column-major linear):

| ptr | file | ptr | file |
|---|---|---|---|
| 0x933d0 | EXPLO | 0x93374 | EPLASMA |
| 0x9335c | BLAMMOG | 0x93378 | EMISSILE |
| 0x93350 | FIRE | 0x9337c | ETRACERS |
| 0x8f5dc | SHAD8DK | 0x93380 | EMINES |
| 0x8f760 | UZISPR | 0x93384 | MINEWALK |
| 0x8f990 | DAMAGE | 0x933d8 | CITYOBJ |
| 0x8f994 | EFFECTS | 0x933dc | CITYGUN |
| 0x8f5e0 | MFLASH | 0x8f5e4 | SPIKE (loaded, no user found) |

Per-level projectile banks are loaded only for the owned level (table 0x86d00[slot·5 + L], entries
{name, x, y, frame, &ptr}):

| ptr | slot | L1 | L2 | L3 | L4 |
|---|---|---|---|---|---|
| 0x8f738 | 0 | CANNON1 | CANNON4 | CANNON1 | – |
| 0x8f73c | 1 | PLASMA1 | PLASMA2 | PLASMA3 | PLASMA4 |
| 0x8f740 | 2 | MISSILE1 | MISSILE2 | MISSILE3 | MISSILE2 |
| 0x8f744 | 3 | MINE1 | MINE2 | MINE3 | MINE4 |
| 0x8f74c | 5 (special) | GUN1 | GUN1 | GUN1 | |

---------------------------------------------------------------------------------------------------
## 1. Player weapons

### 1.1 Inventory

`weapon_table` 0x915b8 holds 6 entries of 8 bytes: word +0 = level, word +4 = ammo.

| entry | level word | ammo word | category |
|---|---|---|---|
| 0 | 0x915b8 | 0x915bc | roof gun |
| 1 | 0x915c0 | 0x915c4 | hood weapon |
| 2 | 0x915c8 | 0x915cc | missile rack |
| 3 | 0x915d0 | 0x915d4 | mine rack |
| 4 | 0x915d8 | 0x915dc | rear / bumper |
| 5 | 0x915e0 = special type | 0x915e4 = special count | front machine gun (Space key) |

- Level 0 means not owned; otherwise the level is 1..4.
- **Record index** = slot·5 + level − 1 into the GAME.ENC weapon records at 0x925b0. The records are
  30 × {price, damage, max_ammo, ammo_price}, and damage is word 0x925b2 + 8·idx.
- `reset_player_inventory` 0x3297c:
  - clears slots 0..4;
  - sets special type = 1 and count = 250;
  - sets hull to 400;
  - calls `weapon_select_first` 0x2d40c, which sets `current_weapon` to the first slot 0..4 with
    level ≠ 0, or −1 (so −1 at a new game).
- `shop_buy_weapon` 0x1200c sets level[cat] = item+1 and ammo[cat] = max_ammo. If cat ≠ 5 it also sets
  `current_weapon` = cat. Buying ammo adds word 0x83c36 to ammo[cat] (0x129b1).

GAME.ENC weapon records (`python3 -I` dump of words 5..124):

| idx | slot.L | name | price | damage | max ammo | ammo price |
|---|---|---|---|---|---|---|
| 0 | 0.1 | PUNISHER 20mm rail gun | 549 | 3 | 300 | 1 |
| 1 | 0.2 | SHOTGUN 10 gauge | 249 | 10 | 35 | 3 |
| 2 | 0.3 | BANSHEE 60mm rail gun | 849 | 6 | 300 | 2 |
| 3 | 0.4 | SHOCKER hover-wave amp | 1199 | 0 | 5 | 100 |
| 4 | 0.5 | – | 0 | 0 | 0 | 0 |
| 5 | 1.1 | FIRE BELCHER gel lobber | 399 | 10 | 50 | 4 |
| 6 | 1.2 | CHARBROILER flamethrower | 949 | 1 | 400 | 1 |
| 7 | 1.3 | CAN-MAN mortar | 2599 | 0 | 5 | 500 |
| 8 | 1.4 | FISSION BOY photon spinner | 999 | 8 | 50 | 10 |
| 9 | 1.5 | – | 0 | 0 | 0 | 0 |
| 10 | 2.1 | REAPER ballistic missile | 349 | 20 | 10 | 18 |
| 11 | 2.2 | HIDE & SHRIEK targeted missile | 529 | 30 | 15 | 20 |
| 12 | 2.3 | OBLITERATOR remote bomber | 439 | 50 | 10 | 30 |
| 13 | 2.4 | SNAKE BITE multi-target | 989 | 30 | 10 | 70 |
| 14 | 2.5 | – | 0 | 0 | 0 | 0 |
| 15 | 3.1 | WIDOWMAKER hover mine | 399 | 10 | 10 | 5 |
| 16 | 3.2 | DEVASTATOR matter disruptor | 1899 | 0 | 10 | 50 |
| 17 | 3.3 | BACK JACK spike mines | 199 | 10 | 30 | 4 |
| 18 | 3.4 | GROUND ROUND roller mines | 699 | 20 | 25 | 20 |
| 19 | 3.5 | – | 0 | 0 | 0 | 0 |
| 20 | 4.1 | THRASHER circular saw | 899 | 1 | 150 | 5 |
| 21 | 4.2 | BACKSTABBER bumper charges | 899 | 0 | 3 | 200 |
| 22..24 | 4.3..4.5 | – | 0 | 0 | 0 | 0 |
| 25 | 5.1 | 22 cal MG | 199 | 1 | 250 | 10 rounds per $1 |
| 26 | 5.2 | 33 cal MG (GUESS: name) | 899 | 2 | 300 | 5 rounds per $1 |
| 27 | 5.3 | 50 cal MG (GUESS: name) | 1099 | 3 | 350 | 5 rounds per $1 |
| 28, 29 | – | – | 0 | 0 | 0 | 0 |

### 1.2 Keys, dispatch, cycle and cooldown

`game_key_commands` 0x2cb64 handles three keys. key[] is the latch array 0x91458 (driving_spec §1.1).
Ctrl and Alt are one-shot latches: a key stays 1 while held until a consumer clears it, and after
that it is not set again until the key is released and pressed again.

```
if key[0x38 Alt]:  key[Alt] = 0; weapon_cycle()
if key[0x39 Space]: special_launch()                 // Space auto-repeats; never cleared
if key[0x1d Ctrl]: weapon_fire(current_weapon)
else:              saw_active(0x938c6) = 0; saw_contact_ctr(0x938a0) = 0; sound_loopA_stop(); sound_loopB_stop()
```

Weapons that clear key[Ctrl] inside their fire routine are **semi-automatic** (one shot per press).
The others fire **while the key is held**.

```
weapon_fire(w) 0x2d454:
    if w == -1 || ammo[w] == 0: return
    switch w: 0 -> weapon0_fire 0x28d40; 1 -> weapon1_fire 0x29840; 2 -> weapon2_fire 0x277c0;
              3 -> weapon3_fire 0x238b0;
              4 -> level 1: weapon4_fire_l1 0x2de50, level 2: weapon4_fire_l2 0x2dea0

weapon_cycle() 0x2d4cc:                 // next owned slot (ammo is ignored); -1 stays -1
    if cur == -1: return
    s = cur
    do { s++; if s == cur: return; if s > 4: s = 0 } while level[s] == 0
    cur = s
```

`weapon_cycle` never selects the special, which is slot 5.

**Cooldown** (`weapon_cooldown` word 0x93880).
- `player_think` decrements it at 0x31237, flooring at 0. This happens before `game_key_commands`, so a
  cooldown of N gives one shot every N frames.
- `weapon_set_cooldown()` 0x2e100 sets `weapon_cooldown = ammo_flash_ctr(0x93892) = fps_mul[T[cur][level]]`.
  T is the dword table 0x87038, 6 entries per slot, indexed by level 0..5:

| slot | L0 | L1 | L2 | L3 | L4 | L5 |
|---|---|---|---|---|---|---|
| 0 | 0 | 0 | 6 | 0 | 0 | 0 |
| 1 | 0 | 5 | 0 | 20 | 1 | 0 |
| 2 | 0 | 10 | 10 | 10 | 10 | 0 |
| 3 | 0 | 10 | 40 | 10 | 10 | 0 |
| 4 | 0 | 0 | 0 | 0 | 0 | 0 |

`ammo_flash_ctr` > 0 turns the HUD ammo digits red (cockpit_hud_spec §3.8). Continuous weapons set it
to 1 every frame.

### 1.3 Summary per weapon (rates at 38 Hz / fps 28)

| slot.L | name | fire | kind | rate | ammo | damage (to hp +0x46) | sound |
|---|---|---|---|---|---|---|---|
| 0.1 | PUNISHER | hold | hitscan, 1120 units | 1 shot / 4 frames | 1 per shot | 3 | 0x13 PUNISHER |
| 0.2 | SHOTGUN | semi | slug, 48 u/f, pierces | cooldown 14 | 1 | 10 **per frame of overlap** | 0x1d SHOTGUN |
| 0.3 | BANSHEE | hold | hitscan, 1120 units | 1 shot / frame | 1 per shot | 6 | 0x13 |
| 0.4 | SHOCKER | semi | travelling wave | ~74 frames per use | 1 | none; enemies are blown away (§1.4.5) | 0x16 SHOCKER |
| 1.1 | FIRE BELCHER | semi | gravity lob, 20 u/f | cooldown 11 | 1 | 10 | 7 FIREBELC |
| 1.2 | CHARBROILER | hold | flame box, 6 segments | continuous | 1 per frame | 1 per frame | 8 FLAMTHRO / 6 frames |
| 1.3 | CAN-MAN | semi | mortar shell + kill zone | cooldown 46 | 1 | zone destroys every vehicle/ped in ±512 | 4 CANMAN |
| 1.4 | FISSION BOY | hold to charge, release | bolt, 27 u/f | cooldown 2 after release | 1..3 | 8 × (1..3) | 0x1f FUSION |
| 2.1 | REAPER | semi | straight missile, 42 u/f | cooldown 23 | 1 | 20 | 7 |
| 2.2 | HIDE & SHRIEK | semi | lock-on homing, 41 u/f | 23 | 1 | 30 | 7 |
| 2.3 | OBLITERATOR | semi | bomber dropping bombs | 23 | 1 | 50 per bomb | 7 |
| 2.4 | SNAKE BITE | semi | road follower, splits in 3 | 23 | 1 | 30 per hit | 7 |
| 3.1 | WIDOWMAKER | semi | forward mine, 38 u/f | 23 | 1 | 10 | 7 |
| 3.2 | DEVASTATOR | semi | hover disruptor | 93 | 1 | any vehicle/ped in 512 box: hp = 0 | 6 DEVASTAT |
| 3.3 | BACK JACK | semi | 3 spikes, ±16° | 23 | 1 (for 3) | 10 each | 7 |
| 3.4 | GROUND ROUND | semi | road-following roller | 23 | 1 | 20 | 7 |
| 4.1 | THRASHER | hold | saw probe 96 units ahead | continuous | 1 per 9 frames | vehicles 1 per frame; peds killed | loops 0x28/0x29 |
| 4.2 | BACKSTABBER | semi: arm/disarm | contact charge | per kill | 1 per kill | vehicle destroyed outright | 5 CLICKER |
| 5.x | front MG (Space) | hold | hitscan, 960 units | 1 shot / 3 frames | 1 per shot | 1 / 2 / 3 | 0xe HOODGUN |

### 1.4 Slot 0: roof gun (`weapon0_fire` 0x28d40, jump table 0x28d30)

```
L1 PUNISHER, L3 BANSHEE (hold):
   if roofgun_busy(0x938e6) == 0 && (o = obj_spawn(roofgun_burst_think 0x28f08, 2)):
       o.2a = 2 (tracer timer); o.34 = 5 (sound timer); sound_play(0x13); roofgun_busy = 1
L2 SHOTGUN (semi):
   key[Ctrl] = 0
   if cooldown == 0 && (o = obj_spawn(shotgun_think 0x294f8, 2)):
       ammo--; weapon_set_cooldown()      // fps_mul[6] = 14
       ammo_flash = 1; sound_play(0x1d); o.34 = 0; o.48 = 0
L4 SHOCKER (semi):
   key[Ctrl] = 0
   if roofgun_busy == 0: obj_spawn(shocker_init_think 0x297bc, 2)
       if (BX != 0) { ammo--; sound_play(0x16); roofgun_busy = 1 }
       // BUG: this tests the caller's BX register, not the spawn result. Port: test the spawn result.
```

#### 1.4.1 `roofgun_burst_think` 0x28f08 (one shared controller, locked by roofgun_busy)

```
hud_front_flag 0x938ac = 1
if --o.34 == 0:
    if key[Ctrl] && ammo[current_weapon] != 0: o.34 = fps_mul[2] (4); sound_play(0x13)   // re-trigger every 4 frames
    else goto end
if --o.2a <= 0: o.2a = fps_mul[1] (2); (L1 ? punisher_tracer_spawn 0x292b4 : banshee_tracer_spawn 0x293ac)()
if L1: { old = punisher_rate_ctr(0x9389a); ctr++; if old <= fps_mul[1]: return }   // L1: 1 shot per fps_mul[1]+2 = 4 frames
ctr = 0
roofgun_hitscan()                                   // 0x29044; L3 runs it every frame
if --ammo[current_weapon] <= 0: ammo[slot0] = 0; goto end
return
end: roofgun_busy = 0; 0x938ac = 99 (HUD rest frame); obj_kill_self()
```

Quirk: the ammo test and decrement use `current_weapon`. If the player presses Alt during a burst, the
burst spends the newly selected weapon's ammo.

#### 1.4.2 `roofgun_hitscan` 0x29044 (runs in the controller's own slot)

```
o.42 = 6; o.z = cam.z; o.pos = cam_pos; o.3e = 16
vx = s(fire_heading)*56>>11; vy = c(fire_heading)*56>>11       // obj_set_velocity_raw, 56-unit steps
for i in 0..19:                                                 // range 1120 units
    t = obj_find_colliding(self)
    if t != -1:
        enemy_take_weapon_damage(t, 1)                          // 3 or 6; first target only
        if t.24 == 4 /*ped*/: t.52 = fire_heading >> 4          // GUESS: direction the ped is flung
        impact_fx_spawn(x, y, 1, 1, -1, o.z); return
    sweep_ref_z = o.z
    if collide_sweep_block_walls(x, y, +vx, +vy):               // +v (see §2.1 facing quirk)
        impact_fx_spawn(s16 sweep_hit_x, s16 sweep_hit_y, 1, 0, 0, o.z); return
    x += vx; y += vy
impact_fx_spawn(x, y, 2, 0, 0, 14)                              // end of range: EFFECTS 9..12 at z = 14
```

There is no floor test. A target is hit only if its z box overlaps eye z ± 6.

#### 1.4.3 Roof-gun tracers (cosmetic; no damage; bank CANNON 0x8f738)

```
punisher_tracer_spawn 0x292b4:
    pos = place_from_cab_slot(s, +8, 20); dir(o.4a) = (fire_heading>>4) - 1 + rand8()%2  (wrapped 0..359)
    o.52 = dir; obj_offset_polar(s, dir*16, 128); z = cam.z - 13; life o.3a = 10
banshee_tracer_spawn 0x293ac:
    k = rand8() % 6; (deg, d) = words 0x86480[k] = (8,32) (20,32) (32,32) (-6,32) (-14,32) (-20,32)
    pos = place_from_cab_slot(s, deg, d); dir = fire_heading>>4 (no jitter); then as above
roofgun_tracer_think 0x29468:
    if --life < 0: kill
    z += 2; drawlist_add(0, CANNON, x, y, z, 0x60)
    obj_move_polar(dir*16, 120) (51 u/f); obj_add_player_velocity()
```

#### 1.4.4 SHOTGUN slug (`shotgun_think` 0x294f8; CANNON4)

```
if o.48 == 1:                                    // in flight
    obj_move_polar(o.52, o.4c = 112)             // 48 u/f; o.52 is a16 here
    drawlist_add(0, CANNON, x, y, z, 0x100)
    z += 1; if --o.36 <= 0: kill; return
    if projectile_move_and_hit(1) == 2 && o.34 >= 5: kill; return
    // a return of 1 is ignored: the slug PIERCES and deals 10 damage on every frame it overlaps a target
if o.34 < 5:                                     // HUD and launch sequencer
    0x938ac = 1; old = o.34++; hud_shotgun_idx(0x938bc) = (o.34 == 5) ? 99 : old     // 0,1,2,3,99
    if o.34 == 2:                                // launch on the 2nd think
        o.3e = 32; o.42 = 20; o.48 = 1; place_from_cab(0, 20); z = cam.z - 16; o.4c = 112
        obj_add_player_velocity(); o.36 = fps_mul[60] (140 frames); o.52 = fire_heading
```

#### 1.4.5 SHOCKER hover-wave

The SHOCKER does no hitscan and no direct damage; its record damage is 0.

```
shocker_init_think 0x297bc:
    shocker_anim_idx(0x93888) = 0; shocker_wave_active(0x93890) = 0
    o.3e = 0x200; o.42 = 0x10; pos = cam_pos; puffs_clear() 0x240fc; think = shocker_wave_think
shocker_wave_think 0x296ac:
    0x938ac = 1; ammo_flash = 1
    f = word 0x8423e[shocker_anim_idx]                     // HUD OW13 frame (cockpit_hud_spec §3.14)
    if f == -1: roofgun_busy = 0; wave_active = 0; 0x938ac = 0; kill; return
    if f == 7 && !wave_active:
        obj_spawn(screen_flash_white_think 0x354b4, 0)    // DAC all white for 1 frame (§2.7); fog is NOT set to 300 here
        shocker_wave_heading(0x93886) = aim_heading       // fires where the player is LOOKING (F1/F3)
        wave_x/y(0x93470/0x9346c) = o.pos; wave_active = 1  // o.pos = where the cab was when the shot was fired
    if wave_active:
        if tick: shocker_anim_idx++
        obj_move_polar(wave_heading, 240) (102 u/f); obj_add_player_velocity()
        wave_x/y = o.pos
        puff_spawn_beside_wave(1)                         // 0x243ac, §2.6
    else shocker_anim_idx++
```

Table 0x8423e has 37 words: idx 0..11 = 0,1 ×6; idx 12..19 = 2..9; idx 20..35 = 0; idx 36 = −1.
- The charge takes 17 frames (no wave yet).
- The flash happens at idx 17.
- The wave then travels for 19 ticks (about 57 frames at 38 Hz; the index advances only on tick frames,
  checked at 0x29753), at 102 u/f, so about 5800 units (11 cells).

**Wave effect.** Other code reads the wave every frame while `wave_active == 1`.
- **Enemy vehicles** (`enemy_area_effects` 0x1a5e8, unless the vehicle is in state 3 or 99): if the
  vehicle is inside [wave_x−400, wave_x+400] × [wave_y−400, wave_y+400]:
  - state = 99 ("blown away"), speed = 0, +0x44 = 0
  - byte +0x21 = rand8()%32 + 48
  - +0x5a = wave_heading >> 4
  - +0x58 = (rand8()%32)·128 + 0x3000
  - +0x4e = 0
  - The state-99 handler destroys the vehicle (§4.1) once +0x58 < 0xa00. **GUESS**: +0x58 is a fling
    speed that decays.
- **Pushable city objects** (think 0x4ccd4) in the same box: +0x4c = 180, +0x4a = wave_heading (pushed
  away; §4.3).

### 1.5 Slot 1: hood (`weapon1_fire` 0x29840, jump table 0x29830)

```
L1 FIRE BELCHER (semi): key[Ctrl]=0; if cooldown==0 && obj_spawn(belcher_spawn_think 0x29b94,2):
                            ammo--; weapon_set_cooldown() (11); sound_play(7)
L2 CHARBROILER (hold):  if hood_busy(0x938a2)==0 && obj_spawn(flamer_init_think 0x2a5a4,2):
                            sound_play(8); ammo_flash=1; hood_busy=1; ammo--
L3 CAN-MAN (semi):      key[Ctrl]=0; if cooldown==0 && obj_spawn(mortar_spawn_think 0x29ec4,2):
                            ammo--; sound_play(4); weapon_set_cooldown() (46)
L4 FISSION BOY (hold):  if cooldown==0 && hood_busy==0 && (o=obj_spawn(fission_think 0x2a6f4,2)):
                            ammo_flash=1; o.34=0; hood_busy=1; o.48=0          // no ammo or sound yet
```

#### 1.5.1 FIRE BELCHER (bank PLASMA1)

```
belcher_spawn_think 0x29b94:
    o.3e = 20; o.42 = 8; HUD 0x938be = 1 (OW21 sequence), 0x938ba = 0
    size = 0x100; o.36 = 0; o.4c = 48 (20 u/f); anim o.3a = 0
    vz o.34 = -4; z = cam.z + 3; dir o.52 = heading (a16); frame = 2
    place_from_cab(-28, 30) (front right); obj_move_polar(heading, 8)
    drawlist_add(frame, PLASMA, x, y, z, size); think = belcher_think
belcher_think 0x299b8:
    if tick && vz <= 16: vz++                       // gravity, terminal vz 17 (down-positive)
    frame = vz < -1 ? 2 : vz > 1 ? 4 : 0            // rising 2/3, apex 0/1, falling 4/5
    if tick: frame += (anim++ & 1)
    obj_move_polar(dir, 48); obj_add_player_velocity(); drawlist_add(frame, PLASMA, x, y, z, size)
    z += vz
    r = projectile_move_and_hit(2)                  // 10 damage
    if r == 0:
        g = get_ground_height(x, y, z) (0x41594); if z <= g - 5: return
        z = g - 5; size *= 2; frame = 0; think = explosion_think_b      // ground splash, BLAMMOG 0..11
    else: frame = 0; think = explosion_think                            // object or wall, BLAMMOG 12..23
```

#### 1.5.2 CHARBROILER flamethrower (PLASMA2; no projectile objects)

```
flamer_init_think 0x2a5a4: o.3e = 80; o.42 = 20; o.2a = o.2c = o.32 = o.26 = 0; size 0x80
                           len o.34 = 1; o.36 = 4; sound timer o.2e = 6; think = flamer_think
flamer_think 0x2a1e8:
    ammo_flash = 1
    if o.26:                                        // shutting down
        if --o.26 == 0: hood_busy = 0; ammo_flash = 0; kill
        if hud_mode == 2: mx_blit_t(OW22 frame 0 at (276,106), back page); return
    if ammo && key[Ctrl]: { if len < 6: len++ } else if --len <= 0: { len = 0; o.26 = 3; return }
    if --o.2e <= 0: o.2e = 6; sound_play(8)
    o.3c = (o.3c+1) % 3; ammo = max(0, ammo-1)     // 1 ammo per frame, also while the flame shrinks
    if hud_mode == 2: mx_blit_t(OW22 frame o.3c+1 at (276,106), back page)
    o.2a = (o.2a+1) % 3; o.2c = (o.2c+1) % 4
    obj_place_self_from_view(-20, 25)               // pos = cam + polar(view_heading - 20 deg, 25)
    a = view_heading + 4*16 (wrapped)
    for i in 0..len-1:
        pos += (s,c)(a)*(3*i)>>11                   // cumulative offsets 0, 3, 9, 18, 30, 45
        if i+1 == o.32: { fr = o.2c + 3; z = cam.z + 1 } else { fr = o.2a; z = cam.z + 2 }
        if hud_mode == 2: drawlist_add(fr, PLASMA, x, y, z, 0x80)
    o.32 = (o.32+1 > 5) ? 0 : o.32+1                // the bright segment travels along the jet
    pos += (s,c)(a) * word 0x86498[o.32] >> 11      // {32, 64, 96, 128, 160, 204}
    t = obj_find_colliding(self)                    // box r=80, h=20 around that point
    if t != -1: t.46 -= word 0x925e2 (record 6 damage = 1); byte t.44 = 2     // 1 target, 1 damage per frame
```

The flame segments are drawn only in HUD mode 2, but the collision runs in every mode.

#### 1.5.3 CAN-MAN mortar (PLASMA3)

```
mortar_spawn_think 0x29ec4: as belcher_spawn but HUD 0x938be = 2; vz = -7; o.4c = 50 (21 u/f); frame 0
mortar_think 0x29cc8:
    if vz < 0:                                      // flight: 7 ticks, rises about 21 units
        if tick: vz++
        frame = vz < -1 ? 0 : 2
        obj_move_polar(dir, 50); obj_add_player_velocity(); drawlist_add(frame, PLASMA, ...)
        z += vz; sweep_ref_z = z
        if collide_sweep_block_walls(x, y, vx, vy): pos = sweep_hit; size *= 2; think = explosion_think
        // no object test and no ground test in flight
    else:                                           // burst at the apex: 6 frames
        if o.36 == 0: explosion_spawn_big_at_self() 0x2a63c   // explosion_think object, size<<3, frame 0
        if o.36 >= 3: mortar_zone_active(0x93894) = 1
        mortar_spawn_fragments() 0x29fe8
        mortar_zone_x/y(0x9344c/0x93450) = pos
        if ++o.36 >= 6: mortar_zone_active = 0; kill
mortar_spawn_fragments 0x29fe8: 4 x obj_spawn(mortar_fragment_think 0x2a0ec, -1)   // any slot
    size = shell size >> 1; pos, z = shell's; o.34 vz = (rand8()&7) + 12
    o.4c = (rand8()&7) + 16 (6..9 u/f); dir o.4a = (rand8()%90)*4 degrees
    (the shell's own r=20, h=8 are set here)
mortar_fragment_think 0x2a0ec:
    g = get_ground_height(x, y, z); z += vz
    if z >= g - 10: z = g - 10; frame = 0; size *= 2; think = explosion_think_b   // still moves and draws this frame
    obj_move_polar(dir*16, o.4c); drawlist_add(2, PLASMA, x, y, z, size)
```

The damage comes from the **kill zone**; the record damage is 0. While `mortar_zone_active == 1`
(burst frames 3..5):
- Every enemy vehicle in [zone_x−512, zone_x+512] × [zone_y−512, zone_y+512] → `enemy_destroy` (§4.1).
- Every pedestrian in the same box (`ped_area_blast` 0x20164) gets hp = 0 and +0x44 = 2, unless its
  behaviour is 1 or 2 (already dead or dying).

#### 1.5.4 FISSION BOY (PLASMA4) (`fission_think` 0x2a6f4)

```
if o.48 == 0:                                       // charging, invisible
    0x9388e = 1; ammo_flash = 1
    if key[Ctrl]:
        if tick: o.34 = min(8, o.34+1)
        c = o.34>>2 (0..2); hud_fission_frame(0x9387e) = c; o.3c = c+1
        size = word 0x864a4[c] = {0x100, 0x180, 0x200}; o.3e = o.42 = word 0x864aa[c] = {16, 32, 48}
    else:                                           // release
        sound_play(0x1f); 0x9387e = 99; ammo = max(0, ammo - ((o.34>>2)+1))
        weapon_set_cooldown() (fps_mul[1] = 2); o.48 = 1; hood_busy = 0; o.4c = 64 (27 u/f)
        o.36 = o.2a = 0; o.3c = (o.34>>2)+1; frame = 0; z = cam.z + 3; dir = heading
        place_from_cab(-32, 34); obj_move_polar(heading, 32); drawlist_add(frame, PLASMA, ..., size)
else:                                               // flight: no lifetime, no gravity, no ground test
    obj_move_polar(dir, 64); obj_add_player_velocity()
    if tick: frame = (frame+1) % 3
    drawlist_add(frame, PLASMA, x, y, z, size)
    save = word 0x925f2; word 0x925f2 *= o.3c       // damage 8 x (1..3)
    if projectile_move_and_hit(2) != 0: frame = 0; think = explosion_think
    word 0x925f2 = save
```

Full charge takes 8 ticks (24 frames). Flight ends only on an object or wall hit. Without one, the bolt
flies until it leaves the map (GUESS: out-of-map cells read garbage; a port should kill it after a
range limit).

### 1.6 Slot 2: missile rack (`weapon2_fire` 0x277c0)

```
key[Ctrl] = 0                         // a press during the cooldown is lost
if cooldown != 0: return
weapon_set_cooldown()                 // fps_mul[10] = 23, set BEFORE spawning
spawn = {L1: 0x27a08, L2: 0x27ee8, L3: 0x28558, L4: 0x27e60}[level]      // jump table 0x277b0
if obj_spawn(spawn, 2): ammo--; sound_play(7)
```

**`missile_common_init` 0x27f50** runs inside the first think:

```
o.34 = o.36 = o.3a = o.48 = o.50 = 0
size = 0x200; o.42 = 8; o.3e = 20; z = cam.z + 4
o.4a = o.52 = heading >> 4 (degrees); frame = 0; dword o.1c = dword 0x933c4 (always 0)
place_from_cab(+30, 48)               // 48 units ahead, 30 deg to the left
obj_move_polar(heading, 64)           // one fps_div[64] step forward
HUD: word 0x938a6 = 1, 0x938c2 = 0    // OW31 launcher animation
```

#### 1.6.1 REAPER (MISSILE1)

`reaper_init_think` 0x27a08 runs the common init, then `obj_set_velocity_polar(heading, 100)`. That is
a constant fps_div[100] = 42 u/f along the launch heading, with no homing.

```
reaper_think 0x278b8:
    o.38++                                            // unused
    dz = DZ[o.34] (s16 0x8640c); if dz != 99: z += dz; frame = FR[o.34] (0x86430); o.34++ else frame = 3
    // DZ = 0,1,2,3,2,1,1,1,1,1,0,-1,-2,-3,-3,-2,-1,99   (dips 13 units, then climbs back to +1)
    // FR = 0,1,2,1,2,1,2,1,2,1,2,7,8,7,8,7,8
    if projectile_move_and_hit(3) || ++o.36 > fps_mul[90] (210): frame = 0; think = explosion_think; return
    drawlist_add(frame, MISSILE, x, y, z, size); x += vx; y += vy
```

**`missile_draw_rotated(mode)` 0x28bf0** (mode 0 = player MISSILE 0x86344, mode 1 = EMISSILE 0x863e8):

```
a = atan2_deg(s16(cam.x - x), s16(cam.y - y)) + o.52 + 101, wrapped to 0..359 (at most twice)
v = ((2*a)/45 + 8) & 15; flags = 0x81
if v > 8: v = 16 - v; flags |= 0x40
drawlist_add(flags, PARTS[v], x, y, z, size)
```

| v | frame | dx | dy |
|---|---|---|---|
| 0 | 0 | 0 | 0 |
| 1 | 15 | −3 | 1 |
| 2 | 14 | −3 | 1 |
| 3 | 13 | −3 | 0 |
| 4 | 12 | −4 | 0 |
| 5 | 11 | −3 | 0 |
| 6 | 10 | −4 | 0 |
| 7 | 9 | −5 | 0 |
| 8 | 8 | 1 | 0 |

#### 1.6.2 HIDE & SHRIEK and SNAKE BITE (MISSILE2)

Init:
- H&S 0x27ee8: o.4a = o.52 = o.54 = heading>>4; o.28 = 1; o.14 = 0.
- Snake Bite 0x27e60: o.4a = o.54 = heading_quantize4(heading)>>4; o.52 = heading>>4; o.28 = 0; o.14 = 0.
- Both then do `obj_add_player_velocity()`, set think = 0x27a80 and call `missile_draw_rotated(0)`.
  o.56 is not initialised (GUESS: a port should set it to 0).

`homing_missile_think` 0x27a80 loads the enemy-AI globals:

| field | global | name |
|---|---|---|
| pos | 0x93434 / 0x93438 | |
| o.48 | 0x9386c | st |
| o.50 | 0x93852 | turn |
| o.4a | 0x93876 | qhead |
| o.52 | 0x93854 | head |
| o.54 | 0x93872 | tgt |
| o.56 | 0x93874 | jflag |

```
if st == 1:                                     // locked on (only H&S stays here)
    frame = 0; T = slot o.14                    // never re-validated: it keeps following that slot after the target dies
    tgt = atan2_deg(s16(T.y - y), s16(T.x - x)); ai_turn_dir(); ai_turn_step(12)
if o.28 == 1:                                   // H&S
    if o.3a++ > 2 && st != 1: missile_seek_target(x, y)
else:                                           // Snake Bite
    frame = 3
    if turn == 0: { if head != tgt: ai_turn_dir(); ai_turn_step(6); turn = 0; qhead = hq4(head*16)>>4 }
    else: { ai_turn_step(9); if tgt == head: turn = 0; qhead = hq4(tgt*16)>>4 }
if o.28 == 0:                                   // Snake Bite follows the roads
    ai_lane_center(6, 8); obj_lookahead_road(0xf0)
    if jflag && cur_block_id(0x937b0) != o.2e: jflag = 0
    o.2e = cur_block_id
    switch cur_road_type(0x937be):              // jump table 0x27a54
      1,2:   if o.3a++ > 2 && st != 1: missile_seek_target(x, y)
      3:     if !jflag: ai_cross_pick()
      4..7:  if !jflag: ai_corner_turn()
      8..11: if !jflag: { ai_tjunction_pick(); ai_set_turn_target(tgt) }
store the globals back
obj_set_velocity_polar(head*16, 96)             // 41 u/f
if projectile_move_and_hit(3) || ++o.36 > fps_mul[90]: frame = 0; think = explosion_think; return
x += vx; y += vy; missile_draw_rotated(0)
```

`missile_seek_target(x, y)` 0x28050:
- A **valid target** is a street-pool slot with class 3 and state ∉ {0, 3}.
- It takes the first valid target with `obj_rel_view_div32` (0x28250) giving −6 < word 0x93448 < 6 and
  1 < word 0x9344a < 10. That is |lateral| < 192 and depth 64..319. The transform uses the **player's
  current view rotation** (0x8ed28/0x8ed2c), with the missile as origin.
- On a match: st = 1, o.14 = slot.
- If o.28 == 0 (Snake Bite): `snakebite_split(slot)`; o.16 >>= 1; frame = 0; think = explosion_think.
  The parent detonates at half size.

`snakebite_split(t)` 0x288bc spawns 3 × think 0x28a28 (group 2). For i = 0..2:
- x = mx − 8 + rand8()%8, y = my − 8 + rand8()%8, z = o.z − 4 + rand8()%8
- size = parent size; o.28 = i; o.26 = t; o.52 = head; o.4c = 80 + rand8()%16; o.36 = 0
- The parent's o.14 is set to the last child.
- r and h are **not** set, so the children keep the slot's stale values (quirk; a port should use
  r = 20, h = 8).

```
snakebite_child_think 0x28a28:
    frame = 0; head = o.52; tgt = atan2_deg(T.y - y, T.x - x) (T = slot o.26)
    ai_turn_dir(); ai_turn_step(8); o.52 = head; obj_set_velocity_polar(head*16, o.4c)
    if projectile_move_and_hit(3) || ++o.36 > fps_mul[90]: frame = 0; explode; return
    x += vx; y += vy; frame++                       // always 1
    drawlist_add(frame + 8 = 9, MISSILE, x, y, z, size)
```

Enemy-AI helpers reused here and in §1.7.4 (q = qhead/90):

| function | address | rule |
|---|---|---|
| `ai_turn_dir` | 0x16ed8 | d = tgt − head; if d < 0: turn = (d ≤ −180) ? +1 : −1; else turn = (d < 180) ? +1 : −1 |
| `ai_turn_step(r)` | 0x169ac | s = fps_div[r] degrees. If turn < 0: n = head − s; if n ≤ tgt && n − tgt > −180 then n = tgt; else if n < 0 then n += 360. Otherwise: n = head + s; if n ≥ tgt && n − tgt < 180 then n = tgt; else if n > 359 then n −= 360. Then head = n. |
| `ai_turn_dir_shortest` | 0x16e90 | ±1 by the shortest way from head to tgt |
| `ai_lane_center(tol, step)` | 0x19658 | qhead ∈ {0, 180}: centre x; qhead ∈ {90, 270}: centre y. If c%512 < 256−tol: c += step; then if c%512 > 256+tol: c −= step. |
| `obj_lookahead_road(i)` | 0x267ac | obj_set_velocity_polar(o.4a·16, i); **cur_block_id 0x937b0** = map[(x+vx)>>9, (y+vy)>>9] & 0x7f; **cur_road_type 0x937be** = word 0x931c0[id]. This clobbers the player's own values (quirk). |
| `ai_cross_pick` | 0x16844 | r = rand8()%3; if r ≠ 2: tgt = JT[3][q][r]; jflag = 1 |
| `ai_corner_turn` | 0x16e38 | if JT[t][q][0] ≠ −1: st = 5; tgt = that; ai_turn_dir() |
| `ai_tjunction_pick` | 0x168a4 | pick JT[t][q][rand8()%2] (keep tgt if −1); jflag = 1 |
| `ai_set_turn_target(a)` | 0x16260 | tgt = a; st = 5; turn by the ai_turn_dir rule |
| `ai_corner_turn_r12` | 0x16ddc | if JT[t][q][0] ≠ −1: tgt = it; turn = shortest()·12; jflag = 1 |

JT is the s16 table 0x88cd6, [road type − 3][q][2], in degrees (−1 = none):

| type | q0 | q1 | q2 | q3 |
|---|---|---|---|---|
| 3 | (90,270) | (0,180) | (270,90) | (180,0) |
| 4 | (−1,−1) | (−1,−1) | (90,−1) | (0,−1) |
| 5 | (−1,−1) | (0,−1) | (270,−1) | (−1,−1) |
| 6 | (90,−1) | (−1,−1) | (−1,−1) | (180,−1) |
| 7 | (270,−1) | (180,−1) | (−1,−1) | (−1,−1) |
| 8 | (270,−1) | (180,0) | (270,−1) | (−1,−1) |
| 9 | (270,90) | (180,−1) | (−1,−1) | (180,−1) |
| 10 | (90,−1) | (−1,−1) | (90,−1) | (180,0) |
| 11 | (−1,−1) | (0,−1) | (270,90) | (0,−1) |

#### 1.6.3 OBLITERATOR remote bomber (MISSILE3)

Init 0x28558 runs the common init, then:
- o.34 = 4, o.36 = 0, o.38 = 0
- o.3e = 0x20, size = 0x180, o.4a = o.52, z = cam.z
- `obj_add_player_velocity()`; think = 0x282d0

```
obliterator_think 0x282d0:
    if o.34 >= fps_mul[100]: z -= 2; if o.34 >= fps_mul[120]: think = explosion_think; return   // frame not reset
    if tick && --o.40 <= 0: o.34++; if o.36: o.36--; frame = 0; o.40 = fps_mul[1]
    v = DZ2[o.38] (s32 table 0x86458: -4,-6,-8,-10,-10,-8,-6,-4,-2,99)
    if v == 99: { if o.36 == 0: obliterator_find_targets(x, y) }
    else: z += v; o.38++                            // climbs 58 units over the first 9 frames
    if projectile_move_and_hit(3): frame = 0; explode; return
    if v == 99: frame = 4; o.4c = (speed word 0x9381c < 0x1c0) ? 48 : speed >> 3    // keeps pace with the cab
    else:       frame = 2; o.4c = 32
    obj_move_polar(o.52*16, o.4c)
    drawlist_add(6, MISSILE, x, y, 18, size)         // ground shadow at z = 18
    drawlist_add(frame, MISSILE, x, y, z, size)
```

`obliterator_find_targets` 0x2817c checks all 20 street slots with no early exit. For each valid target
with −24 < vx/32 < 24 and −24 < vz/32 < 24 (±768 units) it calls `obliterator_drop_bomb(slot)` and
sets o.36 = fps_mul[3] (re-arm, counted down per tick).

`obliterator_drop_bomb(t)` 0x285e0 spawns think 0x28720 in group 2 with:
- the bomber's x, y, z; o.36 = t; o.34 = 16; size 0x200; o.3e = o.42 = 0x20
- o.52 = atan2_deg(T.y − y, T.x − x); frame 0
- o.4c = trunc(sqrt(dx² + dy²) · (1/7)) (the double at 0x81968 is 0.142857)

```
obliterator_bomb_think 0x28720:
    g = get_ground_height(x, y, z) - 10
    if tick: { if o.34 < fps_mul[12]: o.34++; if ++frame > 5: frame = 0 }
    z += o.34; obj_move_polar(o.52*16, o.4c)
    if projectile_move_and_hit(3): frame = 0; explode; return      // 50 damage
    if z >= g: z = g
    drawlist_add(frame + 7, MISSILE, x, y, z, size)                // frames 7..12
    if z >= g: frame = 0; think = explosion_think
```

### 1.7 Slot 3: mine rack (`weapon3_fire` 0x238b0, jump table 0x238a0)

```
key[Ctrl] = 0; if cooldown != 0: return
L1: if obj_spawn(0x23b10, 2): ammo--; weapon_set_cooldown() (23); sound_play(7)
L2: if obj_spawn(0x24014, 2): ammo--; weapon_set_cooldown() (93); sound_play(6)
L3: s = obj_spawn(0x23d04, 2); if s: { o[s].34 = 0; ammo--; weapon_set_cooldown() (23); sound_play(7) }
    s = obj_spawn(0x23d04, 2); if s: o[s].34 = +16
    s = obj_spawn(0x23d04, 2); if s: o[s].34 = -16                 // 3 mines for 1 ammo
L4: if obj_spawn(0x24934, 2): ammo--; weapon_set_cooldown() (23); sound_play(7)
```

The ammo decremented is `ammo[current_weapon]` (= 3). Mines call `projectile_move_and_hit(4)`.

#### 1.7.1 WIDOWMAKER (MINE1)

Init 0x23b10:
- o.3e = 24, o.42 = 32, o.4c = 90, o.34 = 0, size 0x11c, o.36 = 0
- z = cam.z + 18, o.48 = 0, o.52 = heading>>4, frame 0
- `place_from_cab(0, 30)`; `obj_set_velocity_polar(heading, 90)` (38 u/f)

```
widowmaker_think 0x23a08:
    if projectile_move_and_hit(4) || ++o.36 > 90 /*frames, not fps scaled*/: frame = 0; explode; return
    obj_gravity_to_floor(0); x += vx; y += vy; obj_add_player_velocity()
    if ++frame > 2: frame = 0
    drawlist_add(frame, MINE, x, y, z, size)
```

#### 1.7.2 DEVASTATOR (MINE2)

Init 0x24014:
- size 0x180; o.34 = o.36 = o.48 = o.2a = 0; z = cam.z + 12
- o.3e = 0x100, o.42 = 0x20; byte o.21 = 60 (lifetime); frame 0
- o.52 = heading (a16); `place_from_cab(0, 30)`; o.4c = 80
- `obj_set_velocity_polar(heading, 80)` (34 u/f)
- clears the 12 puff entries 0x8e7a0

```
devastator_think 0x23df0:
    if tick: byte o.21--
    if (s8)o.21 >= 0: obj_gravity_to_floor(-5)          // hovers 5 above the floor
    else: z++; if (s8)o.21 < -10: obj_kill_self(); return  // sinks and vanishes; never explodes
    sweep_ref_z = z; if collide_sweep_block_walls(x, y, vx, vy): frame = 0; explode; return
    puff_spawn_beside_obj(0); x += vx; y += vy           // o.4a is stale (never set) for this object
    if tick && ++frame > 4: frame = 0
    drawlist_add(frame, MINE, x, y, z, size)
    h = obj_find_colliding(self)                         // 512 x 512 x 64 box
    if h != -1:
       if class == 3: byte h.44 = 7; h.46 = 0            // enemy_damage_check: cause 7 = destroy
       elif class == 4: byte h.44 = 2; h.46 = 0          // the mine keeps going (one victim per frame)
```

The lifetime is 71 ticks in total.

#### 1.7.3 BACK JACK spike mines (MINE3), ×3

Init 0x23d04:
- size 0x100, o.3e = 12, o.42 = 32, z = 15, o.48 = 0, o.4c = 24
- o.52 = (heading>>4) + o.34. The spread is ±16°. The wrap test compares with 0x1670 (wrong units); it
  is harmless.
- o.36 = 45; frame 0; o.34 = 0
- `place_from_cab(180, 30)` (30 units behind); think = 0x23bd0

```
spikemine_think 0x23bd0:
    if o.4c: obj_move_polar(o.52*16, o.4c); o.4c--     // slides FORWARD along the cab heading, decelerating
    if tick:
       if ++frame > 4: frame = 0
       if --o.36 == 0: frame = 0; think = explosion_think; return    // self-detonates after 45 ticks
    drawlist_add(frame, MINE, x, y, z, size)
    if projectile_move_and_hit(4): frame = 0; explode; return
    obj_gravity_to_floor(0)
```

#### 1.7.4 GROUND ROUND roller mine (MINE4)

Init 0x24934:
- z = cam.z + 10; `place_from_cab(0, 30)`
- o.4a = o.54 = hq4(heading)>>4; o.52 = heading>>4; o.4c = 80; size 0x100
- o.50 = o.14 = o.34 = o.36 = o.48 = o.40 = 0; o.3e = 24, o.42 = 32; o.28 = 1
- `obj_add_player_velocity()`

```
groundround_think 0x2452c (AI globals as in 1.6.2):
    if obj_gravity_to_floor(0) == 1: frame = 0; explode; return       // hard landing
    load globals
    if turn != 0: ai_turn_step(|turn|); if tgt == head: turn = 0; qhead = hq4(tgt*16)>>4
    elif tgt != head: turn = ai_turn_dir_shortest() << 3
    if st == 1:
       tgt = bearing to slot o.14; turn = ai_turn_dir_shortest() * fps_div[16]   // fps scaling applied twice
    else:
       groundround_seek_target(x, y) 0x24b18   // first valid target with -4 < vx/32 < 4, 1 < vz/32 < 8: st = 1, o.14 = slot
       obj_lookahead_road(0x200)               // reads fps_div[512], OUT OF BOUNDS (= word at obj slot 3 + 0xc). Port: use fps_div[255]? GUESS
       jflag reset on block change; o.2e = cur_block_id
       switch cur_road_type (table 0x24500):
          1,2: nothing
          3:   if !jflag: ai_cross_pick(); if head != tgt: turn = shortest()*fps_div[16]
          4..7: if !jflag: ai_corner_turn_r12()
          8..11: if !jflag: ai_tjunction_pick(); if head != tgt: turn = shortest()*fps_div[12]
    store globals; obj_set_velocity_polar(head*16, o.4c = 80)
    if projectile_move_and_hit(4) || ++o.36 > fps_mul[90]: size <<= 2; frame = 0; explode; return   // 0x400 blast
    x += vx; y += vy
    if --o.40 < 0: { if ++frame > 3: frame = 0; o.40 = fps_mul[1] }
    groundround_draw()
groundround_draw 0x24a20:
    v = (2*wrap360(atan2_deg(cam.x - x, cam.y - y) + o.52 + 101))/45
    flags = 0x81 | ((v & 4) ? 0x40 : 0); d = v & 7; i = d < 4 ? (v & 3) : 8 - d     // 0..4
    part = 0x85d10[i*4 + frame]: MINE4 frame i*4 + frame; dx = +1 for parts 4..7 and 9,
           -1 for parts 14, 16, 19, else 0; dy = 0
```

### 1.8 Slot 4: rear weapons

`weapon_fire` dispatches on the level word 0x915d8 (1 or 2) only while ammo ≠ 0. Slot 4 never uses the
cooldown.

#### 1.8.1 THRASHER circular saw (record 20; OW52 overlay)

```
weapon4_fire_l1 0x2de50 (every frame while Ctrl is held; Ctrl is never cleared):
    if --saw_ammo_ctr(0x938aa) < 0: ammo--; saw_ammo_ctr = 8        // 1 ammo per 9 frames, the first one at once
    saw_active(0x938c6) = 1; 0x938ae = 1 (OW52 HUD animation)
```

`game_key_commands` clears 0x938c6/0x938a0 when Ctrl is released. If the player presses Alt while
holding Ctrl, 0x938c6 stays 1 until Ctrl is released.

`player_ram_objects` 0x2e240 runs as `player_think` step 5. It therefore acts on the previous frame's
flag.

```
if !saw_active: return
place_from_cab_slot(0, 0, 96) applied to SLOT 0; slot0.z = cam.z; slot0.42 = 4; slot0.3e = 40
    // an 80x80x8 probe 96 units ahead. It writes slot 0's x/y, but the cab's real position lives in
    // 0x932f0/0x932f4 and 0x93480, so the cab does not move.
t = obj_find_colliding(0)
class 4 (ped):     saw_contact_ctr(0x938a0) = -3
                   if t.48 == 0xb (boss): t.46-- else t.46 = 0
                   t.3e = 0; byte t.44 = 100; 3 x windscreen_splat_spawn(1, -1)      // blood
class 3 (vehicle): t.46 -= word 0x92652 (record 20 damage = 1, every frame); saw_contact_ctr = 3
```

For map objects with behaviour 7 or 8 (`player_collide_prep` 0x25e30), if 0x938c6 == 1 the code sets
0x938a0 = 5 instead of stopping or bouncing the cab (driving_spec §4.4).

Saw sound and HUD (`cockpit_warning_light_anim` 0x14850, cockpit_hud_spec §3.14):
- Each frame 0x938a0 steps one unit toward 0.
- While it is non-zero: `sound_loopA_stop(); sound_loopB_start(0x29 THRASHIT)`.
- Otherwise: `sound_loopB_stop(); sound_loopA_start(0x28 THRASHER)`.
- Loops A (0x4ad56/0x4ae36) and B (0x4ae7b/0x4af5b) each own one SOS handle (20000 = idle). They play
  with loop count 0xffff, volume 0x4000, pitch = rate·65536/11000.

#### 1.8.2 BACKSTABBER bumper charges (record 21; OW51; 3 tubes)

```
weapon4_fire_l2 0x2dea0 (semi):
    key[Ctrl] = 0; x = word 0x87010[ammo]          // ammo 0..3 -> 0, 214, 158, 101
    if x: if backstabber_armed(0x9388a): armed = 0; mx_blit3_t(OW51 frame 5, x, 129)   // disarm
          else:                          armed = 1; mx_blit3_t(OW51 frame 4, x, 129)   // arm
          sound_play(5)
```

The charge fires only on contact while armed:
- **Vehicle.** `player_hit_vehicle` 0x14a6c, after the state 9/3 checks: if armed == 1 and
  `enemy_side_of_player(t)` == 1 (ahead), then:
  - `weapon5_launch_cover()`, `player_bump_start(0)`, `enemy_destroy(t)` 0x48694
  - t.48 = 3, frame 0
  - No momentum exchange takes place.
- **Boss pedestrian** in state 0xb (`player_hit_knockback` 0x142c8): the same test, then
  `weapon5_launch_cover()`, `player_bump_start(0)`, t.46 = 0. The knockback still applies.

`weapon5_launch_cover` 0x2df1c:
- `mx_blit3_t(OW51 frame C[ammo], X[ammo], 124)`, with X = dword 0x87018 = {0, 198, 143, 81} and
  C = dword 0x87028 = {0, 3, 2, 1}.
- armed = 0; ammo--.
- Spawns `explosion_in_face_think` 0x3e4d8 (group 2, frame 0), §2.4. This blast is purely visual.

### 1.9 Special / Space: front machine gun (weapon_table entry 5)

The type is word 0x915e0 (1..3 → records 25..27) and the count is word 0x915e4 (250 at a new game).

```
special_launch 0x26d40 (every frame while Space is held):
    if count && !special_active(0x938b6):
        if obj_spawn(special_gun_init_think 0x26f28, 2): special_active = 1; sound_play(0xe)
special_gun_init_think 0x26f28: o.34 = rand8()%3 + 4 (sound timer); o.2a = 2 (tracer timer); think = 0x26d88
special_gun_think 0x26d88:
    if hud_mode == 2:
        byte 0x938b8 ^= 1
        if word 0x938b8: { if word 0x9389e <= 0 && ++word 0x938b0 > 5: 0x938b0 = 0; 0x938a4 = 1 }   // left flash
        else:            { if 0x9389e <= 0 && ++word 0x938c0 > 5: 0x938c0 = 0; 0x9389c = 1 }     // right flash
    elif type > 1: word 0x938c4 = 1                    // side-view uzi firing (cockpit_hud_spec §2.3)
    if tick && --word 0x9389e < 0: 0x9389e = 1
    if --o.2a <= 0: special_tracer_spawn(); o.2a = fps_mul[2]
    if --o.34 == 0:
        if key[Space]: o.34 = fps_mul[1]; sound_play(0xe)        // the sound repeats every 2 frames
        else: special_active = 0; obj_kill_self()                 // no return: falls through
    if ++special_shot_ctr(0x93898) > fps_mul[1]:                  // 1 shot per fps_mul[1]+1 = 3 frames
        0x93898 = 0; special_hitscan_shot()
        if --count == 0: special_active = 0; obj_kill_self()
```

The muzzle flashes are OW61 frame 0x938b0 at (32,130) and frame 0x938c0+6 at (259,130)
(cockpit_hud_spec §3.15).

```
special_hitscan_shot 0x26f78 (uses the gun object's own slot):
    pos = cam.xy; z = cam.z; o.42 = 4; o.3e = 16
    a = (type == 1) ? heading : aim_heading + (look_dir > 0 ? -0x80 : look_dir < 0 ? +0x80 : 0)   (wrapped)
    obj_set_velocity_raw(a, 48)                      // 48-unit steps x 20 = 960 units
    repeat 20:
       t = obj_find_colliding(self)
       if t != -1:
          enemy_take_weapon_damage(t, 6)             // damage[25 + type - 1] = 1/2/3
          byte t.44 = 0                              // 0x27067: the cause is cleared at once, so the MG never
                                                     // triggers cause-6 reactions (retaliation, out-of-control death)
          if t.24 == 4: pos += t.vel; t.52 = aim_heading >> 4    else: pos += vel
          impact_fx_spawn(x, y, 0, 1, -1, cam.z); return
       sweep_ref_z = z
       if collide_sweep_block_walls(x, y, -vx, -vy):           // -v: same facing rule as the cab
          impact_fx_spawn(s16(x + (wall_push_dx8 >> 2)), s16(y + (wall_push_dy8 >> 2)), 0, 0, 0, cam.z); return
       pos += vel
```

**`special_tracer_spawn` 0x274ac** (think 0x2771c, group 2, cosmetic).
- Forward view (look_dir == 0 or type < 2): word 0x862c0 alternates between the two guns.
  - When it is ≠ 0: `place_from_cab_slot(s, +28, 44)`.
  - Otherwise: `place_from_cab_slot(s, −28, 64)`.
  - z = cam.z + 8; o.4a = fire_heading>>4.
- Side view (look_dir ≠ 0 and type ≥ 2):
  - z = cam.z; pos = cam − (vx8>>3, vy8>>3)
  - o.4a = (aim_heading>>4) ∓ (10 + rand8()%2), using − when look_dir > 0
  - `obj_offset_polar(s, heading, −5)`
- In both cases: o.3c = 64 + rand8()%32 (unused); o.4a wrapped to 0..359; o.52 = o.4a;
  `obj_move_polar(o.4a·16, 24)`; o.34 = 1; o.3a = 20.

```
special_tracer_think 0x2771c:
    if --o.3a < 0: kill                              // 21 frames
    obj_move_polar(o.4a*16, 128) (54 u/f); obj_add_player_velocity()
    drawlist_add(0, GUN1, x, y, z, 0x80)
```

### 1.10 HUD flags written by the weapons (read by cockpit_hud_spec §3.14/§3.15)

| word | written by | values |
|---|---|---|
| 0x938ac | roof gun | 1 while firing; 99 = rest frame (burst end); 0 at shocker end |
| 0x938bc | shotgun | sequence 0, 1, 2, 3, 99 |
| 0x93888 | shocker | index into 0x8423e (OW13 frame) |
| 0x938be / 0x938ba | belcher / mortar | 1 / 0 (OW21 sequence) or 2 / 0 (OW23 sequence) |
| 0x9388e / 0x9387e | fission | 1 / charge frame 0..2, or 99 on release. 0x9388e is never cleared by the weapon. |
| OW22 | flamethrower | blitted directly by `flamer_think` (frames 0..3 at (276,106)) |
| 0x938a6 / 0x938c2 | every missile | 1 / 0 (OW31 sequence) |
| 0x938ae | saw | 1 while held (OW52) |
| 0x938a0 | saw contact | ±3 or 5, decays toward 0; selects loop B vs A |
| 0x938a4, 0x938b0 / 0x9389c, 0x938c0 | special | left / right muzzle flash flag and frame |
| 0x938c4 | special | side-view uzi firing |
| 0x93892 | `weapon_set_cooldown`, continuous weapons | ammo_flash_ctr |

---------------------------------------------------------------------------------------------------
## 2. Projectiles and effects as objects

### 2.1 Hit testing

`obj_find_colliding(self)` 0x26adc scans the 20 street-pool slots (word 0x930f8[i]). It skips a slot
when it is `self`, when its `+0x48 == 0` or when its `+0x3e == 0`. It returns the **first** slot whose
box overlaps self's (`obj_boxes_overlap` 0x43d70; closed intervals):
- centre (+8, +0xc, +4)
- half-sizes (r, r, h) = (+0x3e, +0x3e, +0x42), for both objects

The player cab (slot 0) is never in the street pool, so **player projectiles can never hit the
player**.

```
projectile_move_and_hit(k) 0x2dd18       // k = weapon slot + 1. It does NOT move the object.
    t = obj_find_colliding(self)
    if t != -1: enemy_take_weapon_damage(t, k); return 1      // the projectile is not killed here
    sweep_ref_z(0x938ee) = o.z
    if collide_sweep_block_walls(x, y, +vx, +vy):             // vx, vy = o.10/o.12, the last velocity set
        x = sweep_hit_x (dword 0x93518); y = sweep_hit_y (dword 0x93514); return 2
    return 0
enemy_take_weapon_damage(t, k) 0x2e1f8:
    byte t.44 = k
    t.46 -= word 0x925b2[8 * ((k-1)*5 + level[k-1] - 1)]     // the PLAYER's current level in slot k-1
```

- `sweep_hit_x/y` is the world intercept (hx + cell x0, hy + cell y0) from driving_spec §4.2.
- **Walls.**
  - The sweep tests only walls whose height range strictly contains the projectile's z (driving_spec
    §4.2). Nothing tests floors or ceilings except where noted per weapon (`get_ground_height`
    0x41594, `obj_gravity_to_floor`).
  - **Facing quirk.** `collide_sweep_block_walls` computes the motion direction as `atan2(−dy, −dx)`.
    The cab and the special MG pass −v; projectiles, the roof hitscan, the mortar and the DEVASTATOR pass
    +v. For them the single-sided "front" test is reversed. A projectile flying into a building
    therefore passes the near (front-facing) wall and stops at the **far wall's back face**, inside the
    building.
  - Only walls whose texture flag has bit 1 (double-sided) stop it at the near face. Almost all walls
    in TEXTURE*.DAT are single-sided.
  - This is derived from the code and not observed in the game (GUESS). For a faithful port, keep the
    +v call.
- **Damage to the target** is only the hp subtraction. Reactions and death are applied by the target's
  own think on its next run (§4).

### 2.2 Impact puffs (`impact_fx_spawn(x, y, type, sub, variant, z)` 0x2d2e0)

- The list is 4 entries of 16 bytes at 0x8e9d0: {x, y, z, byte-sequence ptr}. A free entry has x = −1.
  The first free entry is used; if there is none, the impact is dropped.
- `seq = dword 0x86fd4[(type*2 + sub)*3 + variant]`; variant −1 means rand8()%3.
- Sequences:
  - 0x86fca = {6, 7, 8, 99}
  - 0x86fce = {9, 10, 11, 12, 99}
  - Types 0/1 use the first; (2,0,0) (roof gun out of range) uses the second.
- Every frame, `cockpit_overlay_think` 0x2d114 (at 0x2d1e0) runs, for each live entry:
  `drawlist_add(*seq, EFFECTS, x, y, z, 0x100)`, then seq++. The entry is freed at 99.
- This is not fps-scaled: one EFFECTS frame per rendered frame.

### 2.3 Explosion objects

An explosion is an object whose think is switched to one of the functions below. Spawners set x, y, z,
size, frame byte +0x20 = 0, and optionally byte +0x21.

**Common prologue:**

```
o.3e = 0                                                   // can no longer be hit
if frame == 0 && byte o.21 != 99 && o.3c != 0x291: o.3c = 0x291; sound_play_at_distance(slot)
sound_play_at_distance 0x4aa8b: computes ((cam-obj)>>5)^2 but IGNORES it;
                                sound_play2(0x24 + (rand8() & 1))    // EXPLO1 / EXPLO2, fixed volume
```

Quirk: the 0x291 marker is never cleared, so a reused slot that still holds 0x291 explodes silently.

| think | addr | frames drawn | step | end |
|---|---|---|---|---|
| `explosion_think` | 0x3da4c | BLAMMOG 12..23 via composite table 0x89ee4 | +1 per tick | kill when frame ≥ 12 (tested before the draw) |
| `explosion_think_b` | 0x3dacc | BLAMMOG 0..11 via 0x89f74 (small or ground blast) | per tick | kill when ≥ 12 |
| `explosion_think_release` | 0x3db4c | BLAMMOG 12..23; the prologue skips the +0x21 test | per tick | when frame > 11 after the increment: `obj_despawn_release_cell` (street slot idle, map-cell spawn flag cleared, so the map object respawns later) |
| `explosion_think_c` | 0x3d9b0 | BLAMMOG 12..23; z −= o.36 every frame | **every frame** | kill when ≥ 12 |
| `explosion_in_face_think` | 0x3e4d8 | No prologue and no sound. Every frame `obj_place_from_view(0, 64, slot)`; z = cam.z + 8; size 0x800; o.3e = 0; BLAMMOG 12..23 | every frame | kill when ≥ 12 |

Composite part offsets (dx, dy), scaled by the sprite scale:
- 0x89ee4[i] = BLAMMOG frame 12+i, with (0,0) (2,1) (2,3) (3,1) (3,1) (3,1) (4,1) (2,1) (1,1) (2,1)
  (2,1) (2,0).
- 0x89f74[i] = frame i with the same offsets.
- Both are drawn with `drawlist_add(0x81, &part[frame], x, y, z, size)`. **GUESS**: they go through
  `explosion_draw_frame` 0x3e420 / `explosion_draw_small` 0x3e47c.

A standard explosion lasts 12 ticks, about 0.95 s.

`explosion_spawn_big_at_self` 0x2a63c (mortar burst, boss death) spawns an `explosion_think` object at
the caller's position and z, with size = caller size << 3 and frame 0.

Which explosion each source uses:

| source | think | size |
|---|---|---|
| belcher/fission object or wall hit, missiles, bombs, mines, enemy shots | `explosion_think` | the projectile's size (×2 or ×4 where noted) |
| belcher/mortar-fragment ground hits, player bomber's bombs on landing, enemy bomb on the ground | `explosion_think_b` | size ×2 |
| city objects, walking mines, the boss, flipped vehicles | `explosion_think_release` | |
| `random_explosions_think` | `explosion_think_c` | 0x400 + rand8 |

### 2.4 Vehicle-wreck burn and fire

See §4.1 `enemy_wreck_dispatch`. FIRE is drawn by `fire_draw(dz)` 0x18cac:

```
ph = (slot & 2) ? fire_phA : fire_phB
tbl = (slot & 1) ? 0x85238 : 0x851dc
drawlist_add(0x81, &tbl[ph], x, y, z - dz, size)
```

- 0x851dc = FIRE frames 0..5 at (dx,dy) (0,0) (0,−1) (2,−1) (−2,2) (−1,2) (−1,2).
- 0x85238 = FIRE frames 7..12 at (0,0).
- Live vehicles with **hp ≤ 7** (or behaviour 0xb with +0x64 == 3) also get `fire_draw(2)` every frame
  (0x180cf). That is the "damaged and burning" look.

### 2.5 Debris particles (`particles_think` 0x3e1f8 in a fixed slot; `particles_init_think` 0x3e3e8 frees all)

The array 0x9de70 holds 8 × 24 bytes:

| off | field |
|---|---|
| +0 | x (s32; −1 = free) |
| +4 | y |
| +8 | heading a16 |
| +0xa | z |
| +0xc | vz |
| +0xe | speed index |
| +0x10 | anim |
| +0x12 | base frame |
| +0x14 | no-gravity flag |
| +0x16 | size |

```
particle_spawn 0x3e094 (first free; particle_burst5 0x3e074 = 5 calls; only from enemy-vehicle context):
    x,y   = 0x93434/0x93438 (current enemy's cached position)
    head  = rand8()*16 + heading(0x8ec90)   (wrap once; covers only 0..255 deg around the cab heading)
    z     = obj.z; vz = -(rand8()%20 + 4)          // -4..-23 (up)
    speed = rand8()%32 + 15; anim = 0; base = (rand8()%2)*5 + 21   // 21 or 26
    nograv = rand8()%2; size = (rand8()%4)*256 + 256
particles_think, per live particle, every frame:
    old = anim; anim = (old > 4) ? 0 : old+1
    if !nograv && vz < fps_div[8]: vz++              // terminal 3 u/f at fps 28
    g = get_ground_height(x, y, z); z += vz
    if z > g || z < -60: free
    else: obj_set_velocity_polar(head, speed) on the HOST slot; x += vx; y += vy
          host.x,y,z,size = particle's; host.frame = anim + base
          drawlist_add(anim + base, EFFECTS, x, y, z, size)      // EFFECTS 21..26 or 26..31
```

EFFECTS has only 31 frames (0..30), so **frame 31 is out of range**. This is an original bug: clamp it
or skip the draw.

### 2.6 Puffs (`smoke_puffs_think` 0x2412c in a fixed slot; 12 entries × 16 bytes at 0x8e7a0)

Entry: +0 x (−1 = free), +4 y, +8 frame, +0xa z, +0xc follow-cab flag.

```
every frame, per live entry: drawlist_add(frame + 13, EFFECTS, x, y, z, 0x100)   // EFFECTS 13..19
    if tick: frame++
    if follow: x += vx8>>3; y += vy8>>3
    if frame > 6: free
puff_spawn_beside_obj(follow) 0x24214 (DEVASTATOR):
    z = o.z +/- (rand8() & 7) (sign from rand8()&1); a = o.4a*16 +/- 0x5a0 (sign from rand8()&1)
    d = rand8()%24 + 8; pos = o.pos + (s,c)(a)*d >> 11
puff_spawn_beside_wave(follow) 0x243ac (SHOCKER):
    z = rand8()%12 - 2; k = rand8() & 7
    a = wave_heading + 0x5a0 - 16k  or  wave_heading - 0x5a0 + 16k  (by rand8()&1)
    d = (rand8() & 31) + 4; pos = o.pos + (s,c)(a)*d >> 11
puffs_clear 0x240fc: x = -1 for all 12
```

### 2.7 Screen flash and fog flash

```
screen_flash_white_think 0x354b4: DAC[0..255] = (63,63,63) this frame; think = dac_set_main_palette
dac_set_main_palette 0x3547c:     DAC = palette 0x92dc0; if fog_distance(0x88c58) != 120: think = fog_flash_decay else kill
fog_flash_decay 0x35450:          fog_distance -= 5 per frame; if < 120: fog_distance = 120; kill
```

- Only `random_explosions_think` raises fog to 300. From 300 the decay takes 36 frames. The clamp is
  **120**, not 110. The renderer still resets fog to 110 after every wall (renderer_spec §8.5), so the
  effect shows mainly on floors and objects drawn before the first wall.
- The SHOCKER spawns the white flash but leaves fog alone. So its flash object goes
  white → reload palette → (fog ≠ 120) → decay, which snaps fog from 110 up to 120 and kills.
  The renderer resets fog to 110 after every wall anyway, so this has almost no visible effect.
- **Port** (`effects.cpp`, `Renderer::set_fog_distance`): the three thinks are ported as they are. The
  fog word lives in `ObjectSystem` between frames; the frame's render starts with what the thinks left
  (slot 48 runs after them) and the walls leave 110, which the port applies after every step on the
  assumption that each frame draws at least one wall. With the walls' reset the bomb flash shows as one
  white frame rendered at fog 300 and, two frames later, one frame at 120 (fog_flash_decay takes 110 to 120
  at once), not the 36-frame fade a wall-less view would give. The original's very first frame starts at
  100 (the data value); the port starts at 110.

**`random_explosions_think` 0x46448** is spawned by `random_explosions_start` 0x466c4 when a BOMB-type
mission ends in its target area (0x4627e).

```
start (group 0): x = word 0x93140 * 512; y = word 0x93144 * 512        // mission rect x1, y1 (cells)
                 life o.34 = fps_mul[90]; flash_delay o.36 = fps_mul[50]
each frame:
    e = obj_spawn(explosion_think_c, 2):
        sound_play_at_distance(e)
        e.x = x + rand() % (word 0x9314a * 512); e.y = y + rand() % (word 0x9314c * 512)
        e.z = rand8() & 31; e.size = 0x400 + rand8(); e.frame = 0; e.36 = (rand8() & 7) + 5   // rise speed
    if flash_delay-- == 0:
        obj_spawn(screen_flash_white_think, 0); fog_distance = 300
        rect table 0x8ed50[word 0x937a8] (8 bytes) = {x1, y1, x2-x1, y2-y1}; word 0x937a8++
        every map cell in [x1..x2] x [y1..y2] = 0x7e (0x7f in zone 4)    // permanent rubble block
    if life-- == 0: kill
```

- The spawner and the new object both play an explosion sound in the same frame, so each spawn makes
  two sounds.
- **GUESS**: the meaning of mission fields [5] and [6] here.
- Dead code, do not port: `fog_flash_a/b` 0x3ec30/0x3ed50 and their inits 0x3ed04/0x3ee04. They are
  referenced only from the save-game think table.

### 2.8 Windscreen damage

- `windscreen_splat_spawn(type, variant)` 0x2cff0 is in cockpit_hud_spec §3.15:
  - DAMAGE.SPR sequences;
  - variant −1 means rand%3;
  - type 2 plays 0x14 RICOCHET.
  The EBX value some callers pass is ignored.
- Callers:
  - tracer hit (type 2 or 0);
  - boss plasma (0 or 2);
  - city-gun bullet (0, 0);
  - saw on a pedestrian (1 ×3);
  - pedestrian run over (1 ×3, or 2 per frame in state 2).
- **Player death** (`player_death_bulletholes` 0x3ee34). When hull < 1, `player_state` 0x9393a = 3,
  which sets `overlay_message_id` = 2 (GAME OVER) and 0x93916 = 1. Then each frame from the main loop:
  - A divider at word 0x8a034 has period fps_mul[1]+1.
  - On each zero: if holes (word 0x89fa6) < 10, then holes++ and `sound_play(0)` (44MAG, missing, so
    silent); otherwise word 0x89fa4++.
  - In HUD mode 2, hole i is DAMAGE frame 30 at scale 0x100 and shade 0, at (30,100) (50,80) (90,84)
    (120,90) (140,100) (170,107) (190,120) (210,137) (230,111) (260,90) (words 0x8a004).
  - When 0x89fa4 > 19: state 4; 3 frames later `game_state` = 2.

### 2.9 Draw scale

`actor_draw` scales by s = size·128/z_view, so one texel = size/512 world units. Sizes used:
- 0x80: tracers, GUN1, flame
- 0x100: most projectiles and puffs
- 0x180 / 0x200: missiles, fission charge
- 0x400: airborne wrecks, ground-round blast
- 0x800: explosion in the face

Tint (+0x15) is set only through `drawlist_add_ex` (walking mine: tint 0). Every other weapon draw
leaves it stale (§0).

---------------------------------------------------------------------------------------------------
## 3. Enemy weapons

### 3.1 Per-enemy copies and the relative-position test

`enemy_vehicle_think` 0x17aa0 copies the object to globals on entry and back on exit:

| field | global |
|---|---|
| x, y | 0x93434, 0x93438 |
| state +0x48 | 0x9386c |
| type +0x28 | 0x9386a |
| speed +0x4c | 0x93860 |
| heading +0x52 (degrees) | 0x93854 |
| target heading +0x54 | 0x93872 |
| turn +0x50 | 0x93852 |
| attack behaviour +0x64 | 0x93868 |

Every enemy spawner reads these copies.

**Fire cooldown** is word +0x32. It is decremented once per frame at the end of `enemy_vehicle_think`
and floored at 0. All values are fps_mul[] frames.

```
enemy_rel_to_player 0x214c4 (every frame, every enemy):
    v = enemy_xform_to_view(obj) 0x21440                 // the player's view space
    lat = s16(v.x)/32; dep = s16(v.z)/32                 // -> words 0x93448 / 0x9344a
    enemy_rel_side(0x93826) = -1
    if |lat| < 10: if 0 <= dep < 64: side = 0 /*ahead of the cab*/  elif -64 < dep < 0: side = 1 /*behind*/
    qp = heading_quantize4(heading); qe = heading_quantize4(0x93854*16)
    enemy_rel_heading(0x93834) = qp == qe ? 0 : (qp + 180deg == qe ? 1 : 2)   // same / opposite / crossing
    word 0x9382e = heading_quantize4(bearing enemy->player * 16) != qe
    enemy_rel_lat(0x93878) = |lat|; word 0x9387a = |dep|  // in 32-unit steps; 0x9387a is the LOW word of the view_heading dword
```

`obj_touches_player` 0x2694c: `|ox − cam.x| < 48 && |oy − cam.y| < 48 && oz ≥ −25`. There is no upper
z limit.

### 3.2 Damage to the player

`player_take_damage(d)` 0x31f88 is described in driving_spec §4.7: armour first, then hull.

**Table 0xa9160[10]** is loaded per level from ENEMY.ENC words 195 + 10·L + i. Every reader uses
`dword[A]>>16`, so the real word indices are one higher than text_audio.md states.

| idx | read at | attack | L0 | L1 | L2 | L3 | L4 |
|---|---|---|---|---|---|---|---|
| 0 | 0x4e3b8 | tracer bullet | 9 | 7 | 8 | 10 | 15 |
| 3 | 0x21673, 0x4c6a3, 0x4c8cc, 0x4ccc0 | fireball; cab hitting city objects (driving_spec §4.5) | 40 | 30 | 40 | 50 | 60 |
| 4 | 0x221a2 | missile | 80 | 70 | 75 | 85 | 45 |
| 5 | 0x21f3c | dropped mine | 30 | 15 | 25 | 40 | 45 |
| 7 | 0x4d488 | thrown / dropped object | 40 | 40 | 35 | 50 | 60 |
| 8 | 0x4f17f | bomber bomb | 30 | 30 | 30 | 50 | 50 |
| 9 | 0x22f25 | walking mine | 0 | 0 | 0 | 0 | 0 (it only does a jump) |

- Indices 1, 2 and 6 are never read.
- Fixed damages: lobbed plasma shell 20, boss plasma 3, turret bullet **none** (spin and splat only).
- Hull is 400 at full (HUD % = hull/4).

### 3.3 When enemy vehicles fire

**Weapon types** come from the group record at 0x8ee40 + 16·(word +0x26): word +8 → **+0x5c front**,
word +10 → **+0x5e rear** (0x1778a/0x17798). MISSIL spawn fields f5c/f5e override them
(0x45ce1/0x45ed8).

| source | front | rear |
|---|---|---|
| all shipped data | 0, 1, 3, 6 | 0, 1, 2, 3, 5 |
| L0 | g2 0, 1; g4 1; g1 0 | g2 2, 2; g4 3; g1 5, 1 |
| L1 | g4 1; g5 0 | g4 3; g5 3 |
| L2 | g0 1 | g0 5 |
| L3 | g5 6 | g5 2 |
| L4 | g2 1; g3 3 | g2 5; g3 3 |

**`enemy_attack_dispatch` 0x4690c** switches on +0x64 (jump table 0x468ec). It runs every frame unless
the state is 3 or 0xd, or the type is 0xb or 0xc.

| +0x64 | fn | rule |
|---|---|---|
| 0 | `enemy_attack_select` 0x467e0 | Only in state 2 or 0xe, on road types 1, 2, 0xc, 0xe or 0x11. If +0x70 == 2 → 6. Type 1 → `enemy_rear_gun_trigger` 0x22c20. Types 2, 3, 4, 0xe, 0xf, 0x12 → 2. Type 8 → 7. Otherwise → 3. |
| (0x22c20) | | If cooldown == 0 and one of these holds: (state 0xe, lat < 8, dep < 24), (road 3, lat < 4, dep < 32), or (road 1/2, lat < 2, 3 < dep < 32, side 0, heading 0); then +0x30 = 0, +0x64 = 5. |
| 1 | `enemy_attack_chase` 0x1a7dc | If side 1 and heading 0 (behind the cab, same direction): steer 0x1aa84(180); speed 0x19ea8 (dep < 15 → cab speed/8 − 6; dep > 40 → +12). If 15 ≤ dep ≤ 40 and lat < 8 → `enemy_front_fire`. **No cooldown test.** |
| 2 | `enemy_attack_lead` 0x1a8ec | If side 0 and heading 0: speed 0x19ea8(1000). If dep < 65 and lat < 3 → `enemy_rear_fire`. |
| 3 | `enemy_attack_generic` 0x2259c | Only when cooldown == 0 and state is 2 or 0xe. If ((side 0, heading 1) or (side 1, heading 0)) and 6 ≤ dep ≤ 24 and lat ≤ 2 → front_fire. Then if side 0, heading 0, 3 ≤ dep ≤ 18 and lat ≤ 3 → rear_fire. |
| 4 | `enemy_front_gun_burst` 0x22894 | §3.4 |
| 5 | `enemy_rear_gun_burst` 0x229cc | §3.4 |
| 6 | `enemy_attack_mission_wander` 0x46e48 | Wanders inside the mission rectangle. If cooldown == 0, word +0x72 == 2 and heading == target → front_fire. |
| 7 | `enemy_attack_evade` 0x46f28 | no weapon (evade 0x19a34) |

**Retaliation.** `enemy_damage_check` 0x482c8 handles this. If the cause byte +0x44 is 1 (roof gun) or 6
(front MG), and hp is exactly 6 or 2 after the hit, `enemy_retaliate` 0x22500 runs. It needs cooldown 0,
state ≠ 0xb, 2 ≤ dep ≤ 20, lat ≤ 3, side 0 and heading 0. Then:
- if +0x5e ≠ 0 and rand8()%6 ≠ 0: rear_fire;
- otherwise: evade.

```
enemy_front_fire 0x227d8 (switch +0x5c; no cooldown test inside):
    1: +0x64 = 4; +0x30 = 0                       // twin tracer burst
    2: spawn_fireball(0, 48); cooldown = fps_mul[80]
    3: spawn_missile(0, 0);   cooldown = fps_mul[80]
    6: spawn_missile(0, 1);   cooldown = fps_mul[80]     // homing
enemy_rear_fire 0x2265c (only if cooldown == 0; switch +0x5e):
    1: +0x30 = 0; +0x64 = 5; enemy_attack_done
    2: if state == 2 && road in {1,2}: state = 0x10; +0x2a = heading; +0x2c = 0; cooldown = fps_mul[80]
    3: spawn_fireball(180, 48); cooldown = fps_mul[80]; enemy_attack_done
    4: spawn_missile(180, 0);   cooldown = fps_mul[5];  enemy_attack_done
    5: spawn_walking_mine(1);   cooldown = fps_mul[80]; enemy_attack_done
enemy_attack_done 0x19f24: +0x4e = group speed (word 0x8ee42 + 16*grp); +0x64 = 0
```

### 3.4 Tracers (ETRACERS 0x9337c)

```
spawn_tracer(x, y, z, dir, vz) 0x22b2c: obj_spawn(tracer_think 0x4e370, 2); sound_play(0)  // 44MAG missing: silent
    pos = (x,y); z; o.4a = o.52 = dir (wrapped 0..359); o.2a = vz; o.4c = 64; size 0x80; life o.3a = fps_mul[18]
tracer_think 0x4e370:
    if --life < 0: kill
    z += vz
    if obj_touches_player: player_take_damage(dmg[0]); windscreen_splat_spawn(rand()%2 == 0 ? 2 : 0, -1); kill
    else: obj_move_polar(dir*16, 64) (27 u/f); tracer_draw()     // NO wall or object collision
tracer_draw 0x4dfe4 (also used by the city-gun bullet):
    a = atan2_deg(cam.x - x, cam.y - y) + dir + 101, wrapped twice
    v = ((2a/45) + 8) & 15; mirror = v > 8 ? (v = 16 - v, 0x40) : 0
    drawlist_add(0x81|mirror, 0x8c520[v], x, y, z, size)   // ETRACERS frame (0,1,2,3,3,3,2,1,0)[v], dx = dy = 0
```

Tracer sources:
- **Front burst** 0x22894 (+0x64 = 4), every frame:
  - `v = word 0x85b60[+0x30]` = [99, 99, 0, 99, 99, 99, 0, 99, 999]. So shots fire at steps 2 and 6.
  - v == 999: +0x64 = 0; cooldown = fps_mul[120].
  - Otherwise, when v ≠ 99:
    - dir = v + heading;
    - the mount is `M = 0x85b74 + 16·((step & 1) + 2·type)`, words {+0 angle, +4 dist, +8 dz}. Types
      0..5 have ±20° and dist 20/25/10; types ≥ 6 read past the table.
    - spawn point = enemy + (sin, cos)(M.angle)·M.dist >> 11, at z + dz. **The mount angle is absolute;
      it is not rotated by the vehicle heading.**
    - `spawn_tracer(…, dir, 0)`.
  - Then +0x30++.
- **Rear burst** 0x229cc (+0x64 = 5):
  - `v = word 0x85c34[4·(+0x30)]`; +0x30++. Non-99 values are at steps 0, 5 and 10; 999 is at step 11.
  - v == 999: +0x30 = 0; +0x64 = 0; cooldown = fps_mul[12 + rand%24].
  - Otherwise, when v ≠ 99: spawn 40 units behind (heading + 180) at z − 1, with dir = **(word
    0x9387c>>4) + 180**, i.e. straight back along the player's line of sight. +0x34 = 1.
- **Pedestrians:**
  - 0x1caec fires on animation value 7 (table 0x85842), at the ped position.
  - 0x1d588 fires on value 1 (table 0x85890), at z − 8.
  - Both use dir = (heading>>4) + 180 and vz 0.
- **Hover boss** (`boss_hover_think` 0x13614, state 4 → `boss_tracer_fire` 0x141c0): every 8 frames
  (timer +0x2a), a tracer at the boss with dir = bearing to the player. Frame byte = (+0x34 + 1) & 1.
- **Wall gun** (`wallgun_think` 0x4e0c8, set up by 0x4e2e0; facing 0° or 180° from cell type 0x3a):
  - The timer +0x34 starts at 10 and drops by 1 per frame.
  - When it is < 0: a tracer at (x, y, z = 0) with dir = facing + spread[+0x3a], spread = 0x8c628 =
    {0, 4, 1, −4, −1}°. Then +0x3c = 4 (flash) and +0x34 = 1.
  - After the 5th shot: +0x3a = 0 and +0x34 = 30.
  - None of this is fps-scaled.
  - It is drawn with part lists 0x8c4c0 (1 part) or, while +0x3c is odd, 0x8c400 (MFLASH frame v plus
    CITYGUN). View index = a/23, z − 4.
  - **CITYGUN.SPR has only 1 frame, so views 1..15 read past it.** GUESS: unused or broken in the
    shipped maps.

### 3.5 Fireball (`spawn_fireball(dang, speed)` 0x21968 → `enemy_fireball_think` 0x2161c)

```
obj_spawn(0x2161c, 2); sound_play(7)
pos = enemy; z = 18; size 0x100; dir o.4a = heading + dang (wrap > 359); frame 0; o.4c = speed (48)
shooter +0x38 = 120 (GUESS: muzzle or brake-light timer)
think:
    if tick: if --o.4c <= 0: explode                 // o.4c is both the speed and the lifetime
    if obj_touches_player: player_jump_start(0x2c) (0x31f44); player_take_damage(dmg[3]); explode
    sweep_ref_z = z; if collide_sweep_block_walls(x, y, vx, vy): pos = sweep_hit; explode
    obj_move_polar(dir*16, o.4c)                     // fps_div[s] per frame, decelerating 48 -> 0
    frame = (frame+1) % 3; drawlist_add(5 + frame, EMINES, x, y, z, size)    // EMINES 5..7
```

### 3.6 Missiles (EMISSILE 0x93378; `enemy_missile_think` 0x21ff0)

```
spawn_missile(dang, homing) 0x22258: obj_spawn(0x21ff0, 2); sound_play(7)
    pos = enemy; z = shooter z; o.34 = 0; o.52 = heading + dang (wrapped); size 0x200
    life o.3a = 100; grace o.2a = 5; o.4c = 96; o.70 = homing
    if homing: o.4c = 32; o.38 = 0; o.54 = bearing to player (computed ONCE)
               o.50 = ai_turn_dir_shortest()*16    // side effect: overwrites the shooter's 0x93854/0x93872 copies
enemy_missile_think 0x21ff0:
    if homing && !o.38: if o.54 == o.52: o.38 = 1 else ai_turn_step(|o.50|)    // fps_div[16] deg/frame
    if --life < 0: explode
    if z < 0: z += 4
    if o.34 && o.4c < 32: o.4c += 4                  // o.34 is never set: dead
    if o.2a: o.2a-- elif projectile_move_and_hit(2): explode      // the grace stops it hitting the shooter
    if obj_touches_player:
        player_bump_start(0); player_take_damage(dmg[4])
        think = (hq4(heading) == hq4(o.52*16) + 180deg) ? explosion_in_face_think : explosion_think
    else: missile_draw_rotated(1); obj_move_polar(o.52*16, o.4c)     // 41 u/f (homing: 13 u/f)
```

**Quirk.** `projectile_move_and_hit(2)` (and (4) for walking mines) damages street objects using the
**player's** weapon table. The damage is `GAME.ENC[(k−1)·5 + level[k−1] − 1].damage`, which is record 4
or 14 (0 damage) when the player has no weapon in that slot. It also sets the victim's +0x44 = k, so
an enemy missile hitting another car can trigger that car's mine-hop or gun reactions.

Other missile spawners:
- **Turret vehicle (type 0x11)**: `enemy_turret_vehicle_aim` 0x49c40, every frame.
  - The turret heading is +0x34 and its target +0x36.
  - If lat < 20 and dep < 20: target = bearing to the player, turn = sign·8. When aligned and
    cooldown == 0: `enemy_turret_vehicle_fire` 0x49e58, and cooldown = fps_mul[50].
  - With 1 chance in 32 per frame: target = rand8() (0..255°), turn ±8.
  - 0x49e58 spawns a missile at enemy + (0, +32) with z − 2, dir = turret heading, size 0x200, life 100,
    grace 5, not homing, speed 96. **Bug**: it zeroes the new missile's +0x34 and then uses it as the
    offset angle.
  - It also spawns an `explosion_think` muzzle flash (size 0x200, byte +0x21 = 99 so it is silent,
    z − 2).
- **Map missile launcher**: `missile_launcher_setup` 0x4f3b4 → `missile_launcher_think` 0x4f1fc,
  created by `spawn_trigger_zones`. +0x2a = 2·variant and class 9.
  - When timer +0x34 < 0: entry T = 0x8c688[+0x2a + (byte +0x36 & 1)] {dx, dy, dir}; flip byte +0x36.
  - Missile: pos = launcher + (dx, dy), dir = T.dir, size 0x180, z = −16, speed 64, life 100.
    **+0x70 and +0x2a are not initialised (stale)**; a port should use 0.
  - Muzzle: `explosion_think` at the same point, z −16, size 0x200, byte +0x21 = 99.
  - Timer = fps_mul[45] (fps_mul[90] if +0x2a == 8).

  Table 0x8c688:

  | i | dx | dy | dir |
  |---|---|---|---|
  | 0 | 318 | 10 | 0 |
  | 1 | 10 | 318 | 90 |
  | 2 | 190 | 10 | 0 |
  | 3 | 502 | 318 | 270 |
  | 4 | 318 | 502 | 180 |
  | 5 | 10 | 190 | 90 |
  | 6 | 190 | 502 | 180 |
  | 7 | 502 | 190 | 270 |
  | 8 | 254 | 10 | 0 |
  | 9 | 254 | 10 | 0 |
- **Hover boss**, state 1, level 3 only: when timer +0x2a == 0, `spawn_missile(0, 1)` and +0x2a =
  fps_mul[48].

### 3.7 Mines

```
enemy_mine_drop_state 0x22440 (state 0x10, from rear type 2), every frame:
    +0x2a += 22 (GUESS: spin draw angle); ++(+0x2c)
    == 8:  spawn_dropped_mine(180)
    == 15: +0x64 = 0; +0x4e = group speed; state = 2; cooldown = fps_mul[120]
spawn_dropped_mine(dang) 0x21d8c: obj_spawn(dropped_mine_think 0x21e90, 2); sound_play(7)
    pos = enemy; size 0x100; z = 15; dir = heading + dang + rand8()%8 - 4 (wraps only > 359)
    frame 0; o.2a = 0; o.4c = rand8()%8 + 48; life o.34 = o.4c + 8
dropped_mine_think 0x21e90:
    if o.4c: obj_move_polar(dir*16, o.4c); if --o.2a < 0: { o.4c--; frame = (frame+1)%5; o.2a = fps_mul[1] }
    if obj_touches_player: player_bump_start(0); player_take_damage(dmg[5]); explode
    else: drawlist_add(frame, EMINES, x, y, z, size)          // EMINES 0..4
          if --life == 0: explode                              // about 56..63 frames; no wall test
```

**Walking mine (MINEWALK 0x93384).** `spawn_walking_mine(mode)` 0x22fbc is called with mode 1 by rear
type 5 and mode 0 by the bomber.
- It takes a **street-pool** slot (`street_pool_alloc(0, 18)`), so the player can shoot it.
- Common fields: class 99, +0x48 = 1, pos = parent, +0x34 = +0x3a = +0x2a = +0x2c = 0,
  life +0x38 = fps_mul[100], r = h = 10, size 0x100, arm timer +0x3c = 6.
- Mode 0: z = parent z, dir = (slot & 1)·180, speed 0, vz 0.
- Mode 1: z = parent z − 6, dir = heading + 180, speed 1, vz −2.

```
walking_mine_think 0x22d3c:
    g = get_ground_height(x, y, z) - 10
    if z < g: z += vz; if z < g: { if tick && vz < fps_div[16]: vz++ } else { speed = 8; z = g; vz = 0 }
    else: dir += 16 (wrap)                              // on the ground: circles at 16 deg/frame, speed 8
    if life < 1: speed = 0; if ++(+0x3a) < fps_mul[10]: { size++; z += (size odd ? +1 : -1) }   // pulse
                 else: frame 0; think = explosion_think_release
    elif tick: life--
    if --(+0x3c) < 1:
        if projectile_move_and_hit(4): size *= 2; frame 0; think = explosion_think_release
        elif obj_touches_player: player_jump_start(0x2c); player_take_damage(dmg[9] = 0); size *= 2; think = explosion_think_release
    obj_move_polar(dir*16, speed); if tick: anim(+0x34) = (anim+1) % 3
    walking_mine_draw 0x23138: v from dir (as tracer_draw); drawlist_add_ex(0x81|mirror, 0x85ad0[4v + anim], x, y, z, size, tint 0)
                                                        // MINEWALK frame 4v + anim
```

### 3.8 Boss weapons (state 0x16, `enemy_boss_state` 0x48e8c)

On levels 2 and 3 the boss switches on +0x64 to 0x48ef4, 0x4947c, 0x49158, 0x493d4, 0x49228 or
0x49290. On other levels it runs `boss_mortar_state` 0x49968.

**Mortar (level 4).** The z bob comes from table 0x8b516[+0x34]. If lat < 32 and dep < 32 it aims (turn
sign·4, with no alignment check). If cooldown == 0: `spawn_plasma_shell` 0x49af4, then cooldown =
fps_mul[5]. The shell gets:
- pos = enemy, z = shooter z + 32
- dir = bearing + (rand8()&31) − 15
- o.4c = (rand8()&31) + 4, size 0x100, vz o.34 = −1, o.36 = o.3a = 0, o.38 = 20, frame 2

```
plasma_shell_think 0x21a38:
    if tick: { if o.4c: o.4c--; if vz < 8: vz++ }
    if z >= 16: z = 4; frame 0; size *= 2; drawlist_add(0, BLAMMOG, x, y, z, size); think = explosion_think
       // no return: the rest still runs this frame
    obj_set_velocity_polar(dir*16, o.4c); z += vz
    if obj_touches_player: player_bump_start(0); player_take_damage(20); explode
    elif wall sweep hit: pos = sweep_hit; explode
    else: obj_move_polar(dir*16, o.4c); frame 0; drawlist_add(7, EPLASMA, x, y, z, size)   // EPLASMA 7
```

**Plasma bolt (levels 2 and 3).** `spawn_boss_plasma` 0x4969c creates it with:
- pos = enemy, z = shooter z, size 0x180, o.4a = o.52 = heading, o.34 = 0
- o.4c = trunc(dist(enemy, cab) · (1/7)) (x87 fsqrt, the double 1/7 at 0x83300, `__CHP` 0x53ce2; actors_spec §8.1)

It is fired by:
- **0x48ef4**, sub-state +0x34:
  - 0 = patrol (heading from table 0x8b4f6[+0x38]); go to 1 when lat < 40 and dep < 40.
  - 1 = aim (turn sign·12); go back to 0 if lat > 56 and dep > 56; go to 2 when |target − heading| < 15.
  - 2 = if cooldown == 0: fire, cooldown = fps_mul[8], back to 0.
- **0x49290**: sound 10 (SPINNER) once when lat < 48 and dep < 48 (flag +0x2e). It fires when z > −100,
  cooldown == 0, lat < 32 and dep < 32, then cooldown = fps_mul[8].

```
boss_plasma_think 0x49778:
    g = get_ground_height(x, y, z); z += fps_div[18]
    if obj_touches_player: player_take_damage(3); windscreen_splat_spawn(rand8()&1 ? 0 : 2, -1); kill
    else: obj_move_polar(dir*16, o.4c); if z > g: kill (no explosion)
          else drawlist_add(8, EPLASMA, x, y, z, size)            // EPLASMA 8
```

### 3.9 City gun turret (CITYGUN 0x933dc)

`citygun_spawn(slot, variant)` 0x4d8b0 is called from `spawn_trigger_zones`. It marks the cell and
sets:
- z = −8, class 1, +0x48 = 1, r = h = 0 (cannot be hit), size 0x180
- burst counter +0x3a = (variant == 0) + 1

`citygun_place` 0x4d9ac sets the facing +0x4a and the position in the cell:

| variant | facing | offset in cell |
|---|---|---|
| 0 | 90 | (+32, +256) |
| 1 | 270 | (+480, +256) |
| 2 | 0 | (+256, +32) |
| 3 | 180 | (+256, +480) |
| 4 | 0, tracking (+0x70 = 1) | (+256, +256) |

```
city_gun_turret_think 0x4d4a0:
    despawn if obj_far_from_player; enemy_rel_to_player(); if --(+0x3c) <= 0: +0x3c = 0
    if tracking: 0x93872 = bearing to player, from the STALE enemy copy 0x93434/38
       if (ECX/23) == (+0x52)/23: { if +0x3c == 0: citygun_fire(); +0x3c = fps_mul[3] }
                                    // ECX is an uninitialised register (bug); port: compare 0x93872/23
       else +0x52 += 23 (wrap)
    else: q = facing/90; +0x52 = 23 * sweep[q][step +0x34]       // table 0x8c580, 4 x 17 words
       if burst(+0x36) == 0: if ++(+0x38) >= fps_mul[1]: { +0x38 = 0; step++ }
                             if sweep[q][step] == 99: if --(+0x3a) <= 0: burst = fps_mul[16] else step = 0
                             // GUESS reading: on 99 with bursts left, step = 0; otherwise start a burst and step--
       else: if +0x3c == 0: citygun_fire(); +0x3c = fps_mul[7]
             if --burst == 0: step = 0; +0x3a = 2
    drawlist_add(0, CITYGUN, x, y, z, size)        // +0x52 sweeps but is never drawn and never aims the shots
citygun_fire 0x4d778: only if dep < 20 && lat < 20
    obj_spawn(citygun_bullet_think 0x4db28, 2): size = turret size/2; pos = turret; o.4a = o.52 = turret FACING
    z = turret z - 8; frame 0; o.34 = 3 (frames without the wall test); life o.38 = 30
    obj_set_velocity_polar(facing*16, 16) writes the TURRET's velocity; bullet pos += that
citygun_bullet_think 0x4db28:
    if --life < 0: kill
    if obj_touches_player: player_bump_start(1); pos -= v; s = enemy_side_of_player(slot)
        if s == 2: player_spin_add(8, -1) elif s == 3: player_spin_add(8, +1)
        windscreen_splat_spawn(0, 0); kill                       // NO hull damage
    else: obj_set_velocity_polar(dir*16, 60); if o.34: o.34-- elif wall sweep hit: kill (it still moves and draws this frame)
          pos += v; tracer_draw()
```

Sweep table 0x8c580 (×23°; 99 ends the sweep):

| q | entries |
|---|---|
| 0 | 1 2 3 4 3 2 1 0 15 14 13 12 13 14 15 0 99 |
| 1 | 3 2 1 0 1 2 3 4 5 6 7 8 7 6 5 4 99 |
| 2 | 9 10 11 12 11 10 9 8 7 6 5 4 5 6 7 8 99 |
| 3 | 13 14 15 0 15 14 13 12 11 10 9 8 9 10 11 12 99 |

### 3.10 Thrown and dropped objects (CITYOBJ 0x933d8; `thrown_obj_think` 0x4d2a0)

Spawners:
- **Ped thrower** (`ped_throw_step` 0x1f040, at step 4 of animation 0x8594c):
  - pos = ped, z = ped z − 15, dir = bearing to the player
  - 50/50 between: vz = −4 − rand%2 with speed rand%16 + 48, or vz = −12 − rand%4 with speed
    rand%12 + 32
  - r = h = 16, size 0x11c
- **Rooftop dropper** (0x4cf98, set up by 0x4d0e8 + 0x4d184 on road cells):
  - The emitter sits at z = −60 on the kerb, facing across the road, with vz = −8 − rand%6 and
    speed = 4·(rand%4) + 28.
  - When the cab is in the same 0x600-unit block (0x800 if speed ≥ 100) and timer +0x36 == 0: spawn a
    copy with size 300, and set the timer to fps_mul[20].

```
thrown_obj_think 0x4d2a0:
    frame = (frame+1) & 1; base = |vz| > 4 ? 4 : |vz| > 2 ? 2 : 0
    drawlist_add(base + frame, CITYOBJ, x, y, z, size)            // CITYOBJ 0..5
    if speed: obj_move_polar(dir*16, speed >> 1); speed--
    if --(+0x32) < 1: { +0x32 = fps_mul[1]; if vz < fps_mul[12]: vz++ }
    g = get_ground_height(x, y, z); z += vz
    if z < g: { if obj_touches_player: explode; player_bump_start(0); player_take_damage(dmg[7]) }
    else: z = g; size *= 2; explode
```

### 3.11 Bomber and bombs (`bomber_setup` 0x4edf0 → `bomber_think` 0x4ecdc)

**Setup:**
- Heading is along the road, choosing the direction that faces the cab: 180°/0° on road type 1,
  270°/90° on type 2, otherwise the bearing to the cab.
- pos += (256, 256), size 0x400, z = −80 − rand%20, r = 16
- mode +0x32 = old +0x34 (0 = walking mines, otherwise bombs); +0x34 = 4

**Per frame:**
- Once ++(+0x34) ≥ fps_mul[100]: z −= 4, then if +0x34 > 64 it explodes via `explosion_think_release`
  (in practice on the same frame).
- When the drop timer +0x36 == 0: drop `spawn_walking_mine(0)` or `spawn_bomb` 0x4ef90, then set the
  timer to fps_mul[8].
- `missile_draw_rotated(1)` (EMISSILE, size 0x400); `obj_move_polar(dir·16, 48)`.

**`spawn_bomb`:** class 99, +0x48 = 1, pos/z = bomber, r = h = 10, life fps_mul[100], size 0x138,
speed 0, dir = (slot & 1)·180.

```
bomb_think 0x4f07c:
    if vz < fps_div[16]: vz++; z += vz; dir += fps_mul[4]      // spins and falls straight down
    missile_draw_rotated(1)
    if projectile_move_and_hit(2): explode
    elif obj_touches_player: explode; player_bump_start(0); player_take_damage(dmg[8])
    elif z >= ground: z = ground; frame 0; think = explosion_think_b
```

Dead code: `spawn_rear_blob_unused` 0x218c4 → `rear_blob_think_unused` 0x217b4 (2 damage).

---------------------------------------------------------------------------------------------------
## 4. Destroying vehicles, pedestrians and city objects

### 4.1 Enemy vehicles

**Last-hit cause byte +0x44:**
- slot+1 (1..5) from `enemy_take_weapon_damage`. The special MG passes 6 but clears it again at once
  (0x27067), so cause 6 is never seen;
- 2 from the flamethrower, the mortar zone (peds) and the DEVASTATOR (peds);
- 7 from the DEVASTATOR (vehicles);
- 8 from a cab ram or head-on hit (0x14e79);
- 1 from 0x16121;
- 100 from the saw (peds).

It selects the reaction and is cleared after use.

`enemy_damage_check` 0x482c8 runs every frame from `enemy_vehicle_think` unless the state is 0, 3 or 9.

```
enemy_area_effects 0x1a5e8 first (state != 3, 99): shocker wave (§1.4.5) and mortar zone (§1.5.3 -> enemy_destroy)
if hp > 0:                                             // hit reactions, jump table 0x482a4
   1,6: if (0x93842 || word 0x8e798): 0x1a488 (lane change); enemy_hop_set(slot, 2) (a no-op, see below)
        if hp == 6 || hp == 2: enemy_retaliate 0x22500
   4:   enemy_hop_set(slot, 1, vz = -5); +0x54 = heading; +0x50 = 0     // mine: hop
   3,5: state 8 (skid 0x19a48); byte +0x21 = 15; +0x4e = 0; +0x5a = heading; +0x58 = speed; speed = 0
   7:   enemy_destroy()                                // instant kill, even with hp left
   0,2,8: nothing
   +0x44 = 0
else:                                                  // hp <= 0
   hp = 0; w = +0x44; +0x44 = 0
   if w == 4: enemy_destroy(); byte +0x21 = 1; +0x3a = -4     // launched, flips, blows (wreck case 1)
   elif (w == 1 || w == 6) && speed(+0x4c) >= 16:
       state = 9 (enemy_out_of_control 0x4879c); v = rand8() % 5; +0x2e = v
       0: byte +0x21 = 40; +0x4e = 0; +0x58 = speed; speed = 0; +0x5a = heading; particle_burst5
          -> enemy_destroy when +0x58 < 21
       1: +0x3c = 30; 0x489dc each frame; enemy_destroy when the countdown < 1
       2: +0x54 = h + 45 (h - 315 if > 359); +0x50 = ai_turn_dir_shortest() << 3; +0x3c = 30
          -> turn (0x469b8) until the countdown < 1, then enemy_destroy
       3: 0 and 2 combined, plus particle_burst5 -> enemy_destroy when +0x58 < 21
       4: particle_burst5; enemy_ooc_eject_driver 0x1edb8 (GUESS gag: ped at cam pos, z 0, behaviour 8, state 6)
          then z(+4)++ each frame; enemy_destroy once it exceeds 3
   else: enemy_destroy()
```

`enemy_hop_set(slot, mode, v)` 0x19f64 works only if byte +0x22 == 0 and the behaviour is not 0xb/0xc.
It sets +0x22 = mode; mode 1 also sets +0x3c = v and +0x3a = 0; mode 2 sets +0x3a = 0.
- Mode 2 (`enemy_hop_jolt` 0x1a014) steps the table 0x8528a {99, 2, −2, 1, −1, 1, −1, 99} starting at
  **index 0**, which is 99, so it ends at once. The gun-hit jolt is a no-op (original bug).
- Mode 1 (`enemy_hop_update` 0x1a0d8): z += vz. If z > rest (word 0x8e79a): z = rest and the hop ends.
  Otherwise, per tick, vz += 2 while vz < 14.

```
enemy_destroy 0x48694:
    kill_count_dec(slot) 0x20f44            // if +0x70: word 0x9390c = max(0x9390c - 1, 0); +0x70 = 0
    enemy_vehicle_draw 0x18154; particle_burst5; state = 3; sound_play_at_distance (EXPLO1/2)
    +0x4e = 0; frame = 0; +0x44 = 0
    rest = word 0x8e790 + hover[type] (word 0x936a8 + 10*type) - 25
    if behaviour not 0xb/0xc && z >= rest - 10:
        enemy_wreck_eject_driver 0x1eb64; byte +0x21 = 0              // ground wreck
    else: byte +0x21 = 3                                               // airborne wreck
```

`enemy_wreck_eject_driver` 0x1eb64 runs only when rand8()%4 == 0 and the behaviour ≠ 2. It allocates a
street-pool ped with:
- think `ped_think`, class 4, hp 1, size 0x180, behaviour 2, state 5, not collidable
- z = car z − 10, at the car
- vz = −fps_div[8]; speed = (rand8 & 3) + 16; heading = cab heading° + 180

It arcs out (§4.2 state 5).

**Wreck** (`enemy_wreck_dispatch` 0x3dbdc, state 3; collidable = 0). It dispatches on byte +0x21:

```
0 wreck_on_ground 3df08: (cached speed 0x93860 = 0; +0x58 = 0)
   prologue (sound once)
   if frame == 12: draw_burnt_wreck(); return              // permanent: frame stays at 12
   if frame < 2: enemy_vehicle_draw else draw_burnt_wreck()
   drawlist_add(frame, EXPLO, x, y, z, size + 0x100)        // EXPLO 0..11, one per FRAME
   frame++
  draw_burnt_wreck 3dfe4: drawlist_add(12, EXPLO, x, y, floorZ - 10, size)   // EXPLO 12 = 67x21 burnt hulk
                          fire_draw(8)                      // floorZ = word 0x8e790 (floor under the vehicle)
1 wreck_flip_update 3dd54 (mine kill):
   z += +0x3a; enemy_vehicle_draw; heading(+0x52) += fps_div[8] (wrap 360)
   if tick: +0x3a++
   if +0x3a >= 0: 5 x particle_spawn; frame = 0; size *= 2; think = explosion_think_release
2 wreck_explo_only 3de3c: prologue; drawlist_add(frame, EXPLO, x, y, z, size); frame++ per tick;
   release at 11 (no setter found; GUESS: unused)
3 wreck_air_think 3dca4: if frame > 11: release; prologue;
   drawlist_add(frame + 12, BLAMMOG, x, y, z, 0x400); frame++ every frame
```

There are **no dedicated wreck sprites**. A wreck is the vehicle sprite for 2 frames, then EXPLO frame 12
plus the FIRE composite, permanently. It stays until `enemy_despawn_far` 0x197a4 removes it: when
+0x70 == 0 and the cab is ≥ 4 cells away on either axis (≥ 6 cells for live vehicles).

**Enemies hitting street objects** (`enemy_collide_objects` 0x15658, one hit per frame, by the target's
class):
- 0 pushable:
  - if still: sound 0x10; the object gets heading = enemy·16 and speed = enemy + 8; its hp −= 2; the
    enemy's speed −= 12;
  - otherwise: object hp = 0 and enemy hp −= 5.
- 3: `enemy_vs_enemy` 0x15c34. Bumps are debounced by `vehicle_bump_cooldown` word[50] 0x93494: each
  counter is incremented up to 4 every frame by `vehicle_bump_cooldown_tick` 0x14a30 (misnamed
  `obj_hitflash_decay` before). A pair may bump only when both counters are ≥ 3; the bump zeroes them.
- 4 ped (not behaviour 0xb/0xc): the ped screams, gets behaviour 2, state 3, +0x36 = 0, the enemy's
  heading, z += 5, and speed = enemy speed + 24; the enemy's speed = 0. If the ped is the boss or
  hoverboy, the enemy is destroyed instead.
- 5: the object becomes `explosion_think_release` with size ×4 and state 3; enemy hp −= 5;
  `enemy_hop_set(1, −8)`.
- 6, 10: the object becomes `explosion_think_release`; enemy hp −= 5.

### 4.2 Pedestrians (hp 10; `ped_death_check` 0x1f670 every frame)

The check is skipped for behaviours 1 (corpse), 2 (dying) and 0xb (boss). With hp > 0 it only clears
+0x44; there is no flinch.

```
hp <= 0:
    kill_count_dec (inline); speed = 0; ped_scream 0x4aafd     // sound_play2(1 + rand8()%3) = AARGH1..3
    w = +0x44:
      2:          state = (behaviour == 3) ? 6 : 4; +0x32 = 0
      3 or 100:   state 6; +0x32 = 0
      4 (mine):   state 7; speed 2; vz(+0x34) = -12
      otherwise:  behaviour 3/4 -> state 6 (+0x32 = 0); else state 8, speed 24
    if +0x5c != 0: state 6
    +0x44 = 0; collidable = 0; behaviour = 2; +0x36 = 0
```

Dying states (behaviour 2). P1..P4 are the ped sets 0x933ac, 0x933b0, 0x933b4 and 0x933b8; P4 is the
PEDH4 "melt" in every zone.

| state | fn | sequence | frames | end |
|---|---|---|---|---|
| 2 run over | 0x1d854 | 0x858e8 {0,0,1,2,3,4,99}, +1 per frame; z + 4; speed = (cab_speed>>3) + 12; **2 windscreen splats (type 1) every frame** | 0x85714: P3 12..16, last P1 30 | despawn |
| 3 knocked flying | 0x1da4c | i = 0, 1, then 2/3 alternating; speed −= 2 per frame; z += {2,3,4,−4,−3,−2,0,0}[i&7] (0x8593c); z = 12 once speed < 11 | 0x8572c: P1 18..21 | speed < 5 and z > 0 → corpse (behaviour 1, state 2, timer fps_mul[100]); wall hit → state 6 + kill_count_dec |
| 4 shaking | 0x1d934 | 0x858f8 (stride 4) {1,2,−1,−2}×4, 99; negative = mirrored (0xc1) | 0x85760[\|v\|−1]: P3 24, P3 25 | 99 → behaviour 1, state 3, timer fps_mul[100], z 0 |
| 5, 7 thrown up | 0x1e7e0 | per tick vz++ (≤ 17); z += vz | 0x856a4[vz ≥ 0]: P3 6 / P3 7 | z ≥ ground → corpse (behaviour 1, state 2, timer fps_mul[100]); wall → state 6 |
| 6 melt / squash | 0x1d794 | 0x858d4 {0..8, 99}, one step per fps_mul[1] frames | 0x856f0: P4 0..8, offsets (−7,−5)…(−5,25) | despawn |
| 8 shot down | 0x1d6c4 | 0x858c4 {0,0,0,1,1,2,3,99}, +1 per frame | 0x85748: P1 18..21, P2 1, P2 25 | corpse (behaviour 1, state 2, timer fps_mul[100], z 0) |
| 9 flung | 0x1e9e8 | – | P3 6 | wall → state 6 + kill_count_dec |

**Corpse** (`ped_corpse_think` 0x1f548, behaviour 1):
- not collidable, speed 0
- state 2 draws 0x856ac (P3 28); state 3 alternates P3 26/27 every frame
- after +0x32 frames: z++ per frame; despawn when z > 14 (it sinks out of sight)

**Run over by the cab** (`player_hit_ped` 0x1dcd4, class 4):
- Behaviour 0xb with hp > 0: `player_hit_knockback` only.
- Behaviours 1 and 2: ignored.
- Otherwise:

```
kill_count_dec; ped_scream; player_bump_start(0); +0x36 = 0; heading = cab heading deg; collidable = 0
if +0x5c || behaviour in {3,4,10}: state 2; speed = cab_speed >> 3
elif cab_speed (word 0x9381c) > 180: state 2; speed = (cab_speed < 0) ? -1 : 0
elif (rand8() & 1) == 0: state 3; speed = (cab_speed>>3) + 32; 3 x windscreen_splat_spawn(1, -1)
else: state 7; vz = -fps_mul[3 + (rand8() & 1)]; speed = (cab_speed>>3) + 16 + rand8()%8; 3 splats
cab_speed >>= 1; behaviour = 2
```

### 4.3 City objects (street pool, spawned from cell tags through template 0x85d64)

`map_tag_spawn_actor` sets cell flag 0x80 and +0x6c = the cell pointer. Every "release" clears the flag,
so **destroyed objects come back** when their cell is probed again. Destruction is not persistent,
except for the bomb-mission rubble (§2.7).

| setup / think | class | sprite | hp | z / size / r / h | destroyed by | death |
|---|---|---|---|---|---|---|
| 0x4c784 / `cityobj_think_a` 0x4c6c8 | 5 | CITYOBJ 12 (68×19) | 1 | 14 / 0x100 / 10 / 10 | shot (hp ≤ 0), or rammed (`cityobj_hit` 0x4c65c: size ×4, cab damage dmg[3], bump, jump 0x1e) | `explosion_think_release` |
| 0x4ca38 / `cityobj_pole_think` 0x4c8e0 (0x4c9f4 centres +0x100) | 6 | CITYOBJ 11 (20×133 pole) | 1 | −24 / 0x100 / 10 / 20 | shot, or `cityobj_knocked` 0x4c800 (+0x4a = cab heading, +0x4c = speed>>3, z += 28, size ×2, cab damage dmg[3]) | state 3: `obj_move_polar(+0x4a, +0x4c)`; draws BLAMMOG frames 0..11 raw, one per frame; release at 12 |
| 0x4cb7c / `cityobj_post_think` 0x4cabc | 10 | CITYOBJ 13 (32×134) | 1 | −12 / 0x100 / 10 / 20 | shot, or rammed (0x4cbf0: moves by cab velocity, size ×2, z += 4, cab damage dmg[3]) | `explosion_think_release` |
| 0x4cf18 / `cityobj_pushable_think` 0x4ccd4 | 0 | CITYOBJ 6..10 cycling per tick | 2 | 10 / 0x100 / 10 / 10 | shot, or hitting a wall while pushed (the shocker push sets +0x4c = 180, which is speed index **and** countdown, and heading = word 0x93886; a wall hit sets hp = 0) | `explosion_think_release` |

**Toilets** (class 7, zone 2 only; mission 9):
- `toilet_spawner_think` 0x4f524 adds one per frame up to 15, at (0x4700 + word 0x8c6c4[2i],
  0x2b00 + word 0x8c6c6[2i]). That is a 5×3 grid with a 0x200 step.
- Each toilet: +0x70 = 1, hp 1, z −16, size 0x1c0. `toilet_setup` 0x4e574 then adds +0x100 centring,
  r = h = 10 and think 0x4e430.
- Intact: sprite set [0x8f5d0] frame 0, size 0x200.
- `toilet_hit` 0x4e618 (cab contact): hp = 0, +0x4c = (cab_speed>>3) + 4, sound 0x10.
- hp ≤ 0: `obj_move_polar(cab heading, +0x4c)`; frames 0..7, one per tick; then `kill_count_dec` and
  despawn.
- If it is the last toilet (counter == 1 at frame 0), `toilet_last_flush` 0x1eca0 launches a screaming
  ped: state 5, vz = −fps_mul[7], speed = (cab_speed>>3) + 40, heading cab + 180°.
- A shot toilet loses its hp but has speed 0, so it animates in place.

### 4.4 Rewards and mission kill counters

**No money and no score is awarded for any kill.** Money word 0x93926 is written only by:
- the shop (0x12987);
- the new-game reset from GAME.ENC (0x32a0a, 0x4563e);
- the fare-to-cash transfer (0x50f58/0x50f88), which caps it at 25000.

The only payoff is the mission payment (fare meter 0x938e8 = mission[4]); a failed mission zeroes it.
There is no penalty for killing. Ticker 12 "KILLING IS NOT NICE" is **never set**: every
`hud_ticker_set*` caller passes 3, 5, 6, 8, 10, 11, 13 or 14.

**Kill counter (word 0x9390c).** Any object with the mission-target flag **+0x70 ≠ 0** decrements it
once, floored at 0, and clears the flag. This happens:
- through `kill_count_dec` 0x20f44 (vehicles in `enemy_destroy`, toilets);
- inline (ped death, run-over, wall splat, ped vs ped 0x1bd04, 0x1eaea).

`enemy_vehicle_think` and `ped_think` clear +0x70 whenever mission state 0x9390a == 0.

`mission_active_update` 0x4601c, by mission state word 0x9390a:

| state | mission (setup) | counter init | ticker every frame | complete when |
|---|---|---|---|---|
| 1 | GANG JOB (0x45bc6 spawns up to word 0x9314a cars; +1 each) | count | 10 ENEMIES LEFT = 0x9390c | counter ≤ 0 |
| 4 | HIT CAR (0x45e3e: one target, hp = word 0x9315a, also stored at 0xa91ce; slot in word 0x93912) | 1 | 11 BOSS STRENGTH = hp·100 / word 0xa91ce % | counter ≤ 0 |
| 5 | FLY BOSS (`mission_flyboss_start` 0x13460: hoverboy ped, behaviour 0xb, hp = word 0x9314c → 0xa91ce, slot 0x93912) | 1 | 11 | counter ≤ 0 |
| 6 | MAD MOB (0x20d14), time 50 min | 30 | 10 | counter ≤ 0 |
| 8 | ZOMBIES (0x209e8) | 30 | 10 | counter ≤ 0 |
| 9 | TOILETS (0x4f46c), time 5:00 | 15 | 13 TOILETS LEFT | counter ≤ 0 |
| 10 | FOOTBALL (0x20f98) / ZOO MOB (0x211dc) | 30 / 40 | 10 | counter ≤ 0 |

- **Complete:**
  - `hud_ticker_set(5)` (MISSION COMPLETED); 0x9390a = 99; counter = 0
  - 0x938f4 = 5 s for states 1/4/5, or 2 s for 6..11 (which also clear target_kind)
  - At 99, when the timer reaches 0, the city map opens.
- **Time out:** 0x9390a = 0; counter = 0; ticker 3.
- The numbers are written with `hud_ticker_set_number(id, 14, n)` (cockpit_hud_spec §5.1).

**Boss death** (`boss_hover_think` 0x13614):
- hp ≤ 0 → byte +0x21 = 0, +0x4e = 0, +0x60 = 1000, state 99, frame 0.
- In state 99, each frame: `explosion_spawn_big_at_self` (size<<3) and byte +0x21++.
- At +0x21 == 2: size <<= 2; think = `explosion_think_release`; 0x9390c = 0.

---------------------------------------------------------------------------------------------------
## 5. Sound effects

`sound_play(id)` 0x4a865 and `sound_play2` 0x4a91f behave the same. Each starts a new SOS sample with
volume 0x4000 and pitch = rate·65536/11000; there is no distance attenuation anywhere. The VOC comes
from the pointer table 0x8bf36 (44 entries). Missing files leave the entry empty and silent (0 44MAG,
9, 12, 18, 21, 23, 32).

| id | VOC | used by |
|---|---|---|
| 0 | 44MAG (missing: silent) | every enemy tracer (`spawn_tracer`); player-death bullet holes |
| 1..3 | AARGH1..3 | pedestrian scream (`ped_scream` 0x4aafd, random) |
| 4 | CANMAN | CAN-MAN fire |
| 5 | CLICKER | BACKSTABBER arm/disarm |
| 6 | DEVASTAT | DEVASTATOR fire |
| 7 | FIREBELC | FIRE BELCHER; every player missile; mines L1/L3/L4; every enemy fireball, missile and dropped mine |
| 8 | FLAMTHRO | CHARBROILER start, then every 6 frames |
| 10 | SPINNER | boss 0x49290 / 0x49158 approach |
| 0xb | HAHAHA | shop purchase (0x1298e) |
| 0xe | HOODGUN | special MG start, then every fps_mul[1] = 2 frames while Space is held |
| 0x10 | IMPACT | pushable object knocked, toilet hit, cab wall hit |
| 0x13 | PUNISHER | PUNISHER/BANSHEE start, then every 4 frames while Ctrl is held |
| 0x14 | RICOCHET | windscreen splat type 2 (tracer hits) |
| 0x16 | SHOCKER | SHOCKER fire |
| 0x1d | SHOTGUN | SHOTGUN fire |
| 0x1f | FUSION | FISSION BOY release |
| 0x24 / 0x25 | EXPLO1 / EXPLO2 | every explosion, random 50/50 (`sound_play_at_distance` 0x4aa8b) |
| 0x28 | THRASHER | saw idle, loop A (looped) |
| 0x29 | THRASHIT | saw cutting, loop B (looped) |

---------------------------------------------------------------------------------------------------
## 6. Corrections to other notes

| note | correction |
|---|---|
| cockpit_hud_spec §5.1 and §3.14 | word 0x93934 is `anim_tick`, a 12 Hz divider (0 once per fps_mul[1]+1 frames), not "paused". The ticker advances on tick frames. |
| engine.md §4, names_core | 0x14a30 is the vehicle bump debounce (`vehicle_bump_cooldown_tick`), not a hit flash. |
| names_core | 0x2161c is the enemy **fireball** (not a mine); 0x21e90 the dropped mine; 0x21a38 the level-4 boss's lobbed plasma shell; 0x49778 the boss plasma bolt. |
| text_audio.md (ENEMY.ENC 0xa9160) | The readers use `dword>>16`, so the used word indices are 0, 3, 4, 5, 7, 8, 9 (not 2, 3, 4, 6, 7, 8). |
| renderer_spec §7.3 | The frame and flags share byte +0x14. `drawlist_add` leaves the tint byte +0x15 stale. |
| renderer_spec §8.5 | The fog-flash decay clamps at 120. The `fog_flash_a/b` functions 0x3ec30/0x3ed50 are dead code. |
| cockpit_hud_spec §4 | `sub_297bc → 0x296ac` is the SHOCKER (roof gun L4), not a generic big blast. |
| engine.md §4 | `0x915b8` is 6 entries, not 5; entry 5 is the Space special (front MG). |

**Found while porting (checked against the disassembly):**

| item | finding |
|---|---|
| §2.3 table | The OBLITERATOR's bombs become `explosion_think` on landing (0x28720), as §1.6.3 says; the table's "_b" is wrong. |
| actors_spec §6.3 molotov | Its terminal vz is fps_mul[**12**] (0x8f7a8), as §3.10 says, not fps_mul[10]. |
| §3.3 rear type 1 | `enemy_rear_fire` sets +0x64 = 5 and then calls `enemy_attack_done`, which clears it: rear type 1 never starts the rear burst. Only `enemy_rear_gun_trigger` (type 1 vehicles) does. |
| §3.4 front burst | Mount rows for vehicle types ≥ 6 come from unrelated data (distances like 587588); the port uses type 0's mounts. |
| §3.6 turret vehicle | It turns its turret through the vehicle's working copies, so `actor_turn_toward` also re-quantises the vehicle's lane_dir (+0x4a) when the turret reaches its target. |
| §1.4 SHOTGUN | `weapon_set_cooldown` sets the ammo flash to 14, then the shotgun overwrites it with 1: the red digits show for one frame. |
| §2.6 | `puff_spawn_beside_obj` reads +0x4a as an a16 angle (no ×16). |
| naming | 0x4f3b4/0x4f1fc are the trigger-zone **missile guns** (actors_spec "wallgun"); this spec's "wall gun" 0x4e0c8 (set up by 0x4e2e0) is a different, tracer-firing object with no known creator. |

**Port checklist (GUESS items to decide):**
- the SHOCKER spawn BX bug;
- out-of-map flight for FISSION BOY;
- GROUND ROUND `fps_div[512]`;
- EFFECTS frame 31;
- the projectile wall-facing quirk;
- stale tint, r/h and +0x70 fields on spawned objects (initialise them to: no tint, the documented r/h,
  and 0);
- CITYGUN frames 1..15;
- the uninitialised ECX in the turret.

The port's choices: the SHOCKER tests the spawn result; FISSION BOY bolts end at the map edge; GROUND ROUND
looks ahead fps_div(512) by the table's formula (219); EFFECTS frame 31 is skipped; the +v wall-sweep quirk
is kept; spawned records are zeroed (no tint, the documented r/h, +0x70 = 0; the snake bite children get
r = 20, h = 8), which also rules out the "silent reused slot" 0x291 quirk; CITYGUN is drawn with frame 0
(turrets have one view); the tracking turret (kind 4) is never placed by any city, so it is not ported.
