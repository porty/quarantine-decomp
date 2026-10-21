# Quarantine (1994) save games: SAVE0-4.GAM format and port design

This spec covers the save file format of SKIPIT.EXE, how the original writes and reads it, and how the port
should serialise its own state into the same 7003-byte image. **Owner requirement:** a save written by the
original must load in the port, and a save written by the port must load in the original.

Sources: `out/ghidra/0479b0_save_game.c`, `047a4c_load_game.c`, `047ae4_save_swizzle_object_ptrs.c`,
`047b78_save_unswizzle_object_ptrs.c`, `046fc0_save_load_menu.c`, `0476d8_read_save_descriptions.c`,
`02ad04_options_menu_select.c`, `02b704_level_start.c`, `01015c_game_main.c`, checked against
`out/obj1_annot.asm`. The block table and the think table were decoded from `out/le/obj3.bin` (data at
0x80000; the scratch generators are not in the repo, and `tools/savegame.py out/le` prints the same block list).
New names are in `tools/names_save.txt`. The menu screen itself is in `frontend_spec.md` §3.

Status letters in the tables:

| letter | meaning |
|---|---|
| **M** | mapped: a port field holds the value; convert on save and load |
| **D** | derivable: the port recomputes it; write the computed value, ignore it on load |
| **X** | missing: the original keeps state the port lacks; add the field (named in the row) |
| **R** | raw: no meaning for the port, but the bytes must go back to the original unchanged |

Combined letters (M+R, M+X+R) mean a block holds several fields with different statuses.

---------------------------------------------------------------------------------------------------
## 1. File layout

```
offset  size  contents
0       1     '1' (0x31) = valid save. The shipped placeholders start with '0' (empty slot).
1       40    description (§5.2)
41      6962  104 raw memory blocks, in the order of the table at 0x8afa0, no padding between them
7003          end of file (the original writes nothing more)
```

All multi-byte values are little-endian (§5.1). The original writes each block with
`fwrite(addr, 1, size, f)`, so a block is the memory image of the globals at that address.

### 1.1 The block table (`save_block_table` 0x8afa0)

8-byte entries `{u32 address, s16 size, u16 0}`, 104 entries, then a terminator `{0, 0}` at 0x8b2c0. The
loops in `save_game` and `load_game` stop at the first entry with `size < 1`. The addresses are fixed up by
the DOS/4GW loader, so at run time they point at the relocated globals. Their order in the file is the
table's order, not address order.

The sizes add up to 6962, so a full save is 41 + 6962 = **7003 bytes**. `text_audio.md` and
`fares_missions_spec.md` §6 say 105 blocks; the correct count is 104.

The blocks overlap only once: block 36 (word 0x93508, `fare_selector`) also lies inside block 75 (0x934f8,
28 bytes, at block offset +0x10). Both copies are written from the same memory, so they are equal in an
original save. On load the original reads block 75 last, so **block 75's copy wins**. The port must write the
same value to both copies and read it from block 75.

Block list. "file off" is the byte offset in SAVEn.GAM. Unless a row says otherwise, a 2-byte block is one
s16 and a 4-byte block is one s32.

| # | file off | addr | size | name | meaning | port | status |
|---|---|---|---|---|---|---|---|
| 0 | 41 | 0x9391a | 2 | zone (word of zone_fx 0x93918) | s16 zone 0..4 (5 = SCITY, never saved) | `GameState::zone` | M |
| 1 | 43 | 0x93920 | 2 | hull | s16 hull, 400 = 100 % | `Player::hull_` (add a setter) | M |
| 2 | 45 | 0x915b8 | 48 | weapon_table | 6 x {u16 level, u16 ?, u16 ammo, u16 ?}; entry 5 = Space special (level = type) | `Inventory::level[6]`, `ammo[6]`; words +2/+6 raw | M+R |
| 3 | 93 | 0x92588 | 40 | repair_items | 5 x {u16 type, u16 ?, u16 amount, u16 ?}: 0 ?, 1 battery 0x92590/0x92594, 2 armour 0x92598/0x9259c, 3 ? / nitro_count 0x925a4, 4 ? | `Player::armour_level_`, `armour_`, `nitro_count_`, `battery_type_`, `battery_charge_` (`Player::stock()`/`set_stock()`); rest raw | M+R |
| 4 | 133 | 0x93480 | 12 | cam_pos | s32 x, y, z (z = eye height, down-positive) | `Player::cam_x_/cam_y_/cam_z_` | M |
| 5 | 145 | 0x93474 | 12 | view_cam_pos | s32 x3, per-frame copy of cam_pos made by render_view_cells | write cam_pos | D |
| 6 | 157 | 0x932f4 | 4 | player x8 | s32 x·8 (note: x at f4) | `Player::x8_` | M |
| 7 | 161 | 0x932f0 | 4 | player y8 | s32 y·8 | `Player::y8_` | M |
| 8 | 165 | 0x8ec90 | 2 | heading | s16 1/16 degree 0..0x167f | `Player::heading_` | M |
| 9 | 167 | 0x9387c | 2 | view_heading | s16 heading + look + spin, recomputed every frame | `Player::view_heading_` | M |
| 10 | 169 | 0x9342c | 4 | player_analog_throttle | s32 flag; zeroed by player_physics_init on load | write 0 | D |
| 11 | 173 | 0x9381c | 2 | player_speed | s16 = speed_fx >> 8 | `Player::speed_` | M |
| 12 | 175 | 0x93418 | 4 | player_speed_fx | s32 speed << 8; **zeroed by player_physics_init on load** | `Player::speed_fx_` | M |
| 13 | 179 | 0x93414 | 4 | save_unref_93414 | s32, no code reference | raw | R |
| 14 | 183 | 0x9340c | 4 | player_drift | s32 1/64 deg; zeroed on load; port hard-codes 0 | write 0 | D |
| 15 | 187 | 0x937e2 | 2 | save_unref_937e2 | s16, no code reference | raw | R |
| 16 | 189 | 0x937e8 | 2 | save_unref_937e8 | s16, no code reference | raw | R |
| 17 | 191 | 0x937cc | 2 | clock_seconds | s16 game clock 0..59 (game_clock_update 0x30888, 18 ticks of 19 Hz) | **missing**: add `clock_seconds` | X |
| 18 | 193 | 0x937d6 | 2 | clock_minutes | s16 0..59 | **missing**: add `clock_minutes` | X |
| 19 | 195 | 0x937de | 2 | clock_hours | s16 | **missing**: add `clock_hours` | X |
| 20 | 197 | 0x937ce | 2 | timer_ticks (low word) | s16 19 Hz tick count; game_main sets the high word to 10 after any level start | raw (port has a fixed step) | R |
| 21 | 199 | 0x9390a | 2 | mission_state | s16 | `GameState::mission_state` | M |
| 22 | 201 | 0x93912 | 2 | mission_target_obj | s16 slot, −1 none | `GameState::mission_target_obj` | M |
| 23 | 203 | 0x9390c | 2 | mission_count | s16 | `GameState::mission_count` | M |
| 24 | 205 | 0x93490 | 4 | target_x | s32 local world x of the compass target | `GameState::target_x` | M |
| 25 | 209 | 0x9348c | 4 | target_y | s32 | `GameState::target_y` | M |
| 26 | 213 | 0x93902 | 2 | missil x1 copy | s16 = mp[0] | write `missil.mp[0]` | D |
| 27 | 215 | 0x938fc | 2 | missil x2 copy | s16 = mp[1] | write `missil.mp[1]` | D |
| 28 | 217 | 0x93900 | 2 | missil y1 copy | s16 = mp[2] | write `missil.mp[2]` | D |
| 29 | 219 | 0x938f6 | 2 | missil y2 copy | s16 = mp[3] | write `missil.mp[3]` | D |
| 30 | 221 | 0x9390e | 2 | mission_type | s16 | `GameState::mission_type` | M |
| 31 | 223 | 0x938dc | 2 | missil_time_field | s16 60 / 10 (final) / 0 (fares off); **level_start sets 60 after a load** (§3.4) | `GameState::fares_field` | M |
| 32 | 225 | 0x938d2 | 2 | GAME.ENC word 2 | s16, written by load_game_enc and zeroed by reset_level_state, never read | raw | R |
| 33 | 227 | 0x938e0 | 2 | GAME.ENC word 3 | s16, as above | raw | R |
| 34 | 229 | 0x938d4 | 2 | GAME.ENC word 4 | s16, as above | raw | R |
| 35 | 231 | 0x88c4c | 2 | passenger_aboard | s16 0/1 | `GameState::passenger` (bool) | M |
| 36 | 233 | 0x93508 | 2 | fare_selector | s16; **also inside block 75**, which is read later and wins | `GameState::fare_selector` | M |
| 37 | 235 | 0x938d8 | 2 | mission_progress | s16 bits 0..6 next mission, bit 7 B wording | `GameState::mission_progress` | M |
| 38 | 237 | 0x938ec | 2 | fare_mission_k | s16 | `GameState::fare_mission_k` | M |
| 39 | 239 | 0x938ca | 2 | fare_ped_slot1 | s16 slot + 1 | `GameState::fare_ped_slot1` | M |
| 40 | 241 | 0x938da | 2 | fare_ready_to_board | s16 0/1 | `GameState::ready_to_board` (bool) | M |
| 41 | 243 | 0x938e2 | 2 | missions_completed | s16 | `GameState::missions_completed` | M |
| 42 | 245 | 0x938c8 | 2 | per_second_last | s16 last game second seen by per_second_update | `GameState::per_second_last` | M |
| 43 | 247 | 0x938d0 | 2 | mission_clock_last_sec | s16 | `GameState::clock_last` | M |
| 44 | 249 | 0x93884 | 2 | current_weapon | s16 0..4 or −1 | `Inventory::current` | M |
| 45 | 251 | 0x93894 | 2 | mortar_zone_active | s16 | `WeaponState::mortar_zone` | M |
| 46 | 253 | 0x9344c | 4 | mortar_zone_x | s32 | `WeaponState::zone_x` | M |
| 47 | 257 | 0x93450 | 4 | mortar_zone_y | s32 | `WeaponState::zone_y` | M |
| 48 | 261 | 0x93470 | 4 | shocker_wave_x | s32 | `WeaponState::wave_x` | M |
| 49 | 265 | 0x9346c | 4 | shocker_wave_y | s32 | `WeaponState::wave_y` | M |
| 50 | 269 | 0x93890 | 2 | shocker_wave_active | s16 | `WeaponState::wave_active` | M |
| 51 | 271 | 0x93886 | 2 | shocker_wave_heading | s16 a16 | `WeaponState::wave_heading` | M |
| 52 | 273 | 0x938a4 | 2 | left muzzle flash flag | s16 | `WeaponState::flash_left` | M |
| 53 | 275 | 0x9389c | 2 | right muzzle flash flag | s16 | `WeaponState::flash_right` | M |
| 54 | 277 | 0x938ac | 2 | hud_front_flag | s16 (99 = rest frame) | `WeaponState::front_flag` | M |
| 55 | 279 | 0x937d8 | 2 | nitro_timer | s16 frames | `Player::nitro_timer_` | M |
| 56 | 281 | 0x937dc | 2 | save_unref_937dc | s16, no code reference | raw | R |
| 57 | 283 | 0x9380e | 2 | cam_script_row1 | s16 player_cam_script row + 1 (0 off) | raw until player_cam_script 0x31604 is ported | R |
| 58 | 285 | 0x937f6 | 2 | cam_script_index | s16 | raw (as above) | R |
| 59 | 287 | 0x937ea | 2 | bump_step | s16 | `Player::bump_step_` | M |
| 60 | 289 | 0x937ec | 2 | bump_row | s16 | `Player::bump_row_` | M |
| 61 | 291 | 0x938f8 | 2 | knockback_mag | s16 | `Player::knockback_mag_` | M |
| 62 | 293 | 0x93910 | 2 | knockback_dir | s16 whole degrees | `Player::knockback_dir_` | M |
| 63 | 295 | 0x937e0 | 2 | player_airborne | s16 0/1 | `Player::airborne_` (bool) | M |
| 64 | 297 | 0x937f0 | 2 | jump_bounces | s16 | `Player::jump_bounces_` | M |
| 65 | 299 | 0x937ee | 2 | player_vz | s16 | `Player::vz_` | M |
| 66 | 301 | 0x937f2 | 2 | jump_phase | s16 | `Player::jump_phase_` | M |
| 67 | 303 | 0x9380a | 2 | spin_frames | s16 | `Player::spin_frames_` | M |
| 68 | 305 | 0x937fc | 2 | spin_dir | s16 | `Player::spin_dir_` | M |
| 69 | 307 | 0x937fa | 2 | cam_script_decay | s16, only the uncalled sub_31688 uses it | raw | R |
| 70 | 309 | 0x937e6 | 2 | cam_script_decay_step | s16 | raw | R |
| 71 | 311 | 0x8fc20 | 6200 | obj_table | 50 × 124-byte records, +0 swizzled (§2) | `ObjectSystem::objects_` (§2) | M |
| 72 | 6511 | 0x930f8 | 40 | street_pool_slots | 20 × s16 slot numbers; always 10..29; **not rebuilt on load** | write 10 + i | D |
| 73 | 6551 | 0x93926 | 2 | cash | s16 (wraps above 32767) | `GameState::cash` | M |
| 74 | 6553 | 0x938e8 | 2 | fare_value | s16 | `GameState::fare_value` | M |
| 75 | 6555 | 0x934f8 | 28 | fare block | +0 u32 fare_dest_cell_ptr (heap pointer, §2.4); +4 s16 fare_waiting_flag 0x934fc; +6 s16 fare_elapsed; +8 s16 fare_limit; +0xa s16 unknown; +0xc u32 fare_scan_rec_ptr 0x93504 (write-only); +0x10 s16 fare_selector; +0x12 s16 pad; +0x14 s32 fare_dest_gx; +0x18 s32 fare_dest_gy | `GameState::fare_dest_cell` (converted), `fare_elapsed`, `fare_limit`, `fare_selector`, `fare_dest_gx/gy`; 0x934fc **missing**; +0xa, 0x93504 and pad raw | M+X+R |
| 76 | 6583 | 0x87156 | 2 | target_label_id | s16 HUD label 0..15 | `GameState::target_label` | M |
| 77 | 6585 | 0x937c0 | 2 | target_kind | s16 0 none, 1 repair, 2 job, 3 weapon, 4 exit | `GameState::target_kind` | M |
| 78 | 6587 | 0x93140 | 128 | missil_params | 64 × s16 MISSIL values of the current job | `GameState::missil.mp` | M |
| 79 | 6715 | 0x937a6 | 2 | ticker_pos | s16 | `GameState::ticker.pos` | M |
| 80 | 6717 | 0x937aa | 2 | ticker_msg_id | s16 0 none | `GameState::ticker.id` | M |
| 81 | 6719 | 0x937a2 | 2 | ticker_count | s16 | `GameState::ticker.count` | M |
| 82 | 6721 | 0x870b0 | 2 | gang_target_idx | s16 street-pool index, −1 none | `GameState::gang_target` | M |
| 83 | 6723 | 0x88a6a | 2 | on_lift | s16, recomputed every frame (port: local in player.cpp) | write 0 (or the current value) | D |
| 84 | 6725 | 0x88a6c | 2 | water_state | s16 0 dry, 1 entered, 2 sinking | `Player::water_state_` | M |
| 85 | 6727 | 0x937ae | 2 | target_pickup_ping | s16 0/1 | `GameState::pickup_ping` (bool) | M |
| 86 | 6729 | 0xa91ce | 2 | boss_max_hp | s16 | `GameState::boss_max_hp` | M |
| 87 | 6731 | 0xa91d2 | 2 | mission_vehicle_speed | s16 | `GameState::mission_speed` | M |
| 88 | 6733 | 0xa9158 | 2 | portrait head | s16 | `GameState::look.head` | M |
| 89 | 6735 | 0xa915c | 2 | portrait face | s16 | `GameState::look.face` | M |
| 90 | 6737 | 0xa915a | 2 | portrait hair | s16 −1 none | `GameState::look.hair` | M |
| 91 | 6739 | 0xa9154 | 2 | portrait extra | s16 −1 none | `GameState::look.extra` | M |
| 92 | 6741 | 0xa9152 | 2 | portrait hat | s16 −1 none | `GameState::look.hat` | M |
| 93 | 6743 | 0xa9156 | 2 | portrait top | s16 | `GameState::look.top` | M |
| 94 | 6745 | 0xa915e | 2 | portrait body frame | s16 0..3 | `GameState::look.body` | M |
| 95 | 6747 | 0x8ed50 | 240 | rubble_list | 30 × {s16 x1, y1, w, h} (cells) | `GameState::rubble` (vector; entries ≥ count raw) | M+R |
| 96 | 6987 | 0x937a8 | 2 | rubble_count | s16; **cleared by level_start after a load** | `GameState::rubble.size()` | M |
| 97 | 6989 | 0x864e0 | 2 | passenger_sprite_idx | s16 MONI/PACK/TOSS file index | `GameState::passenger_sprite_idx` | M |
| 98 | 6991 | 0x937ac | 2 | fares_until_mission | s16 | `GameState::fares_until_mission` | M |
| 99 | 6993 | 0x938fa | 2 | mission_clock_min | s16 | `GameState::clock_min` | M |
| 100 | 6995 | 0x938f4 | 2 | mission_clock_sec | s16 | `GameState::clock_sec` | M |
| 101 | 6997 | 0x8e9c8 | 2 | package_tossed | s16 0/1 | `GameState::package_tossed` (bool) | M |
| 102 | 6999 | 0x88c3c | 2 | hazard_damage_ctr | s16 player_hazard_damage frame counter | `Player::hazard_ctr_` (`hazard_counter()`, `set_battery_counters()`) | M |
| 103 | 7001 | 0x88a68 | 2 | battery_flash_ctr | s16 battery flash counter | `Player::battery_flash_ctr_` (`battery_flash_counter()`, `set_battery_counters()`) | M |

Status totals: 76 M, 9 D, 3 X, 12 R, plus 4 mixed blocks (3 M+R, 1 M+X+R). (Blocks 3, 102 and 103 became M with the battery in `Player`.)

### 1.2 Layouts inside the multi-field blocks

**Weapon table, block 2 (0x915b8, 48 bytes)**: 6 entries of 8 bytes. Entries 0..4 are the roof gun, hood
weapon, missile rack, mine rack and rear weapon. Entry 5 is the Space special (level = special type 1..3).

| entry off | width | field | port |
|---|---|---|---|
| +0 | u16 | level: 0 = not owned, 1..4 (shop item + 1) | `Inventory::level[i]` |
| +2 | u16 | never written by the game (0) | raw |
| +4 | u16 | ammo | `Inventory::ammo[i]` |
| +6 | u16 | never written (0) | raw |

`reset_player_inventory` 0x3297c sets entries 0..4 to 0, `level[5] = 1` and `ammo[5] = 250` (word 0x915e4).
The comments in `tools/names_weapons.txt` ("5 x 8") and `weapons.h` ("{word level, word ammo}") get the
entry count or the stride wrong; the layout above is the one the save uses.

**Repair items, block 3 (0x92588, 40 bytes)**: 5 entries of 8 bytes, `{u16 type, u16 ?, u16 amount, u16 ?}`.
`shop_buy_repair_item` 0x12060 writes type = slot + 1 and amount = capacity (`frontend_spec.md`).

| addr | field | port |
|---|---|---|
| 0x92588 / 0x9258c | category 0 type / amount (no reader found) | raw |
| 0x92590 / 0x92594 | `battery_type` (new game 1) / `battery_charge` (new game = word 0x91574) | `Player::battery_type_`, `battery_charge_` (`set_battery(type, charge)`) |
| 0x92598 / 0x9259c | `armour_type` 0..3 / `armour_points` | `Player::armour_level_` / `armour_` |
| 0x925a0 / 0x925a4 | category 3 type (raw) / `nitro_count` 0..3 | raw / `Player::nitro_count_` |
| 0x925a8 / 0x925ac | category 4 type / amount (no reader found) | raw |
| +2 and +6 of each entry | never written | raw |

**cam_pos, block 4 (0x93480)**: s32 x, s32 y, s32 z (eye height, down-positive), in integer world units
(512 per cell). Block 5 (0x93474) has the same layout.

**Fare block, block 75 (0x934f8, 28 bytes)**:

| off | addr | width | field | port |
|---|---|---|---|---|
| +0x00 | 0x934f8 | u32 | `fare_dest_cell_ptr`, a heap pointer into the map (§2.4) | `GameState::fare_dest_cell` (cell index) |
| +0x04 | 0x934fc | s16 | `fare_waiting_flag`: 1 at the hail, 0 at the drop; read only as the low half of dword 0x934fc | **missing**: add `GameState::fare_waiting` |
| +0x06 | 0x934fe | s16 | `fare_elapsed` (game seconds) | `GameState::fare_elapsed` |
| +0x08 | 0x93500 | s16 | `fare_limit` | `GameState::fare_limit` |
| +0x0a | 0x93502 | s16 | no reader found | raw |
| +0x0c | 0x93504 | u32 | `fare_scan_rec_ptr` = &`fare_scan_record` 0xa9c28 or 0. **Write-only**: no code reads it. | raw (write 0 when there is no raw value) |
| +0x10 | 0x93508 | s16 | `fare_selector` (duplicate of block 36) | `GameState::fare_selector` |
| +0x12 | 0x9350a | s16 | no reader found | raw |
| +0x14 | 0x9350c | s32 | `fare_dest_gx` (global = world + district offset·256) | `GameState::fare_dest_gx` |
| +0x18 | 0x93510 | s32 | `fare_dest_gy` | `GameState::fare_dest_gy` |

**Rubble list, block 95 (0x8ed50, 240 bytes)**: 30 entries `{s16 x1, s16 y1, s16 w, s16 h}` in cells. Only
the first `rubble_count` (block 96) are meaningful. The port keeps `std::vector<RubbleRect>`. Entries at or
beyond the count must be kept as raw bytes, because the original never clears them.

**Passenger portrait, blocks 88..94**: these 7 words are not stored in address order in the file. The file
order is 0xa9158 head, 0xa915c face, 0xa915a hair, 0xa9154 extra, 0xa9152 hat, 0xa9156 top, 0xa915e body.

### 1.3 Port state that no block holds

The original does not save these, so a load leaves them at their reset values or at whatever the running
session had. §3.5 lists what the port must do with each.

- `GameState`: `game_seconds` (0x933f4), `fare_distance` 0x938ce, `map_dest_gx/gy` 0x932cc/0x932d0,
  `scity_from_zone` 0x9313e, the fare-scan cursor `scan_*`, `strings`, `drop_result`, `drop_cell_*`,
  `map_dialog_state`, `map_answer`, `screen_request`, `rubble_pending`, `crand`, `fare_rate`, `fare_time_pct`.
- `ObjectSystem`: `hitflash_`, `cell_spawned_`, the spawner state, `rand_`, `frame_count_`, the particle
  and puff data.
- `WeaponState`: everything except the 10 mapped values in blocks 45..54.
- `Player`: steering, slide and velocity, the probes, `look_dir_`, `eye_target_`, `jump_counter_`,
  `bump_counter_`, `drowned_`.

---------------------------------------------------------------------------------------------------
## 2. The object table (block 71) and the pointers in the save

### 2.1 Record layout

`obj_table` 0x8fc20 holds 50 records of 0x7c (124) bytes. Slot s starts at file offset **311 + 124·s**.
Field meanings are in `actors_spec.md` §1.3, §3.11 and §7, and `weapons_spec.md`. The port's
`GameObject` (`objects.h`) keeps every field in an `int`. Where vehicles and peds use the same offset for
different things, the port has two fields: write the ped field when the slot's think is a ped think
(`Ped`, `PedStander`, `PedPavement`, `PedWalker`, or a ped tag init) or `cls == 4`, and the vehicle field
otherwise. On load, set both fields from the same word.

| off | width | meaning | port field (vehicle / ped) |
|---|---|---|---|
| +0x00 | u32 | think, saved as an index (§2.2) | `think` (+ `tag`, + `orig_think` for Opaque) |
| +0x04 | s16 | z, down-positive | `z` |
| +0x06 | s16 | – (read only as the high half of dword +0x04) | raw |
| +0x08 | s32 | x world units | `x` |
| +0x0c | s32 | y | `y` |
| +0x10 / +0x12 | s16 | vx / vy | `vx` / `vy` |
| +0x14 | s16 | lane line; projectile spin | `lane` |
| +0x16 | s16 | draw size | `size` |
| +0x18 / +0x1a | s16 | never accessed | raw |
| +0x1c | u32 | "missile data": cleared by `obj_spawn`; only written from dword 0x933c4, which is always 0 | raw (port writes 0) |
| +0x20 | u8 | frame | `frame` |
| +0x21 | s8 | spin / walk-phase timer; 0x63 = silent explosion | `spin` / `walk_timer` |
| +0x22 | u8 | vertical mode | `vmode` |
| +0x23 | u8 | never accessed | raw |
| +0x24 | s16 | class (−1 before init, 99 = allocated street slot) | `cls` |
| +0x26 | s16 | group record index | `group_index` |
| +0x28 | s16 | vehicle / ped type | `type` |
| +0x2a | s16 | body angle / walk phase | `body_angle` / `walk_phase` |
| +0x2c | s16 | junction latch / pause | `junction_latch` / `pause` |
| +0x2e | s16 | last block | `last_block` |
| +0x30 | s16 | fire step / crossing line | `fire_step` / `cross_line` |
| +0x32 | s16 | cooldown | `cooldown` |
| +0x34 | s16 | tag variant, reused | `variant` |
| +0x36 | s16 | turret target / anim step | `turret_target` / `step` |
| +0x38 | s16 | flyer step / wait | `flyer_step` / `wait` |
| +0x3a | s16 | fall | `fall` |
| +0x3c | s16 | vz; 0x291 = explosion sound played | `vz` |
| +0x3e | s16 | collision half-size (0 = not hittable); MobSpawner kind | `radius` |
| +0x40 | s16 | sequence timer (peds, projectiles) | `seq_timer` |
| +0x42 | s16 | half-height | `half_height` |
| +0x44 | u8 | hit cause | `hit_cause` |
| +0x45 | u8 | never accessed | raw |
| +0x46 | s16 | hp | `hp` |
| +0x48 | s16 | state (street slot free when 0) | `state` |
| +0x4a | s16 | lane_dir | `lane_dir` |
| +0x4c | s16 | speed index | `speed` |
| +0x4e | s16 | target speed | `target_speed` |
| +0x50 | s16 | turn sign | `turn_sign` |
| +0x52 | s16 | heading, degrees | `heading` |
| +0x54 | s16 | target heading | `target_heading` |
| +0x56 | s16 | junction phase / block lock | `junction_phase` / `block_lock` |
| +0x58 | s16 | knock / undo timer | `knock` / `undo_timer` |
| +0x5a | s16 | knock dir / pending turn | `knock_dir` / `pending_turn` |
| +0x5c | s16 | front weapon / special flag | `weapon_front` / `special` |
| +0x5e | s16 | rear weapon | `weapon_rear` |
| +0x60 / +0x62 | s16 | scratch | `scratch60` / `scratch62` |
| +0x64 | s16 | attack mode | `attack_mode` |
| +0x66 | s8 | tint (−1 none) | `tint` |
| +0x67 | u8 | never written (byte writes only to +0x66) | raw |
| +0x68 | s16 | mass | `mass` |
| +0x6a | s16 | never accessed | raw |
| +0x6c | u32 | tag-cell heap pointer, 0 = none (§2.4) | `tag_cell` (cell index, −1 = none) |
| +0x70 | s16 | mission flag | `mission` |
| +0x72 | s16 | goal mode | `goal_mode` |
| +0x74 / +0x78 | s32 | goal x / y | `goal_x` / `goal_y` |

"Never accessed" means that no absolute-indexed access (`0x8fc20+off(,reg,4)`) was found in obj1. The
original zeroes BSS, and these bytes have no writers, so they are 0 in practice. The port writes them from
the raw image (§4.3), or as 0.

The port keeps nothing at offsets it leaves unmodelled. Its `tag` field has no offset in the record, and the
think index is enough to rebuild it (§2.2).

### 2.2 The think table (`save_think_table` 0x8b2e8)

`save_swizzle_object_ptrs` 0x47ae4 runs before the write. For each of the 50 slots:

```
if obj[s].think == 0:  obj[s].think = 0xffffffff               // free slot -> -1
else: i = first index with table[i] == obj[s].think            // table ends at the first 0 (index 125)
      obj[s].think = found ? (s32)i : 0                         // BUG: an unknown think becomes 0 = ped_think
```

`save_unswizzle_object_ptrs` 0x47b78 runs after the write, to restore the live table, and after a load:

```
if dword obj[s].think == 0xffffffff: think = 0
else: think = table[(s16) low word]                             // no bounds check
```

So the on-disk dword is `0xffffffff` for a free slot, or the index 0..124 zero-extended. The port must reject
an index ≥ 125 on load (the original would read past the table), and must never write a value it cannot map.
Every think that the reachable code installs is in the table. The only think outside it is
`dead_explosion_think` 0x3eef0, whose installer 0x3ef48 has no callers.

Table (125 entries). "Opaque" means the port has no `Think` for this function (§4.4).

| idx | entry addr | function | port `Think` |
|---|---|---|---|
| 0 | 0x8b2e8 | 0x1b3ec ped_think | `Ped` |
| 1 | 0x8b2ec | 0x1d1bc ped_dropper_gen_think | `DropperGen` |
| 2 | 0x8b2f0 | 0x1d2b0 ped_dropper_gen_init | `TagInit`/`TagStub` for tag 40 |
| 3 | 0x8b2f4 | 0x1d318 ped_jumper_gen_think | `JumperGen` |
| 4 | 0x8b2f8 | 0x1d474 ped_jumper_gen_init | `TagInit`/`TagStub` for tag 37 |
| 5 | 0x8b2fc | 0x1df04 ped_spawn_corpse | `TagInit`/`TagStub` for tags 31,32 |
| 6 | 0x8b300 | 0x1df98 ped_spawn_manhole | `TagInit`/`TagStub` for tag 41 |
| 7 | 0x8b304 | 0x1e020 ped_spawn_walker | `PedWalker`; `TagInit`/`TagStub` for tags 42,45 |
| 8 | 0x8b308 | 0x1e1a8 ped_spawn_pavement_walker | `PedPavement` |
| 9 | 0x8b30c | 0x1e430 ped_spawn_stander | `PedStander`; `TagInit`/`TagStub` for tag 43 |
| 10 | 0x8b310 | 0x1e4c0 ped_spawn_gunman | `TagInit`/`TagStub` for tag 36 |
| 11 | 0x8b314 | 0x1e540 ped_spawn_gunman_group | — (Opaque) |
| 12 | 0x8b318 | 0x1e62c fare_ped_spawn | `TagInit`/`TagStub` for tags 60,61,62,63 |
| 13 | 0x8b31c | 0x1e6a4 ped_spawn_lurker | `TagInit`/`TagStub` for tag 44 |
| 14 | 0x8b320 | 0x20dd4 madmob_spawner_think | `MobSpawner` (kind mad mob) |
| 15 | 0x8b324 | 0x3ec30 fog_flash_a_unused | — (Opaque) |
| 16 | 0x8b328 | 0x3ed04 fog_flash_a_init_unused | — (Opaque) |
| 17 | 0x8b32c | 0x3ed50 fog_flash_b_unused | — (Opaque) |
| 18 | 0x8b330 | 0x3ee04 fog_flash_b_init_unused | — (Opaque) |
| 19 | 0x8b334 | 0x17aa0 enemy_vehicle_think | `Vehicle` |
| 20 | 0x8b338 | 0x2d114 cockpit_overlay_think | `System` (slot 49) |
| 21 | 0x8b33c | 0x4c640 street_slot_idle | `StreetIdle` |
| 22 | 0x8b340 | 0x4c6c8 cityobj_think_a | — (Opaque) |
| 23 | 0x8b344 | 0x4c758 cityobj_spawn_a | `TagInit`/`TagStub` for tags 1,2,3 |
| 24 | 0x8b348 | 0x4c8e0 cityobj_pole_think | — (Opaque) |
| 25 | 0x8b34c | 0x4c9f4 cityobj_pole_spawn | `TagInit`/`TagStub` for tags 7,8,9 |
| 26 | 0x8b350 | 0x4cabc cityobj_post_think | — (Opaque) |
| 27 | 0x8b354 | 0x4cb54 cityobj_post_spawn | `TagInit`/`TagStub` for tags 10,11,12 |
| 28 | 0x8b358 | 0x4ccd4 cityobj_pushable_think | — (Opaque) |
| 29 | 0x8b35c | 0x4ceec tag_barrel_init | `TagInit`/`TagStub` for tags 4,5,6 |
| 30 | 0x8b360 | 0x4cf98 rooftop_dropper_think | `MolotovThrower` |
| 31 | 0x8b364 | 0x4d0e8 rooftop_dropper_setup | `TagInit`/`TagStub` for tag 39 |
| 32 | 0x8b368 | 0x4d2a0 thrown_obj_think | `ThrownObject` |
| 33 | 0x8b36c | 0x4d4a0 city_gun_turret_think | `CityTurret` |
| 34 | 0x8b370 | 0x4db28 citygun_bullet_think | `CitygunBullet` |
| 35 | 0x8b374 | 0x4dd90 launcher_think | — (Opaque) |
| 36 | 0x8b378 | 0x4df6c tag_launcher_init | `TagInit`/`TagStub` for tags 51,55 |
| 37 | 0x8b37c | 0x4e0c8 wallgun_think | — (Opaque) |
| 38 | 0x8b380 | 0x4e2e0 wallgun_setup | — (Opaque) |
| 39 | 0x8b384 | 0x4e370 tracer_think | `EnemyTracer` |
| 40 | 0x8b388 | 0x4e430 toilet_think | `Toilet` |
| 41 | 0x8b38c | 0x4e574 toilet_setup | `ToiletInit`; `TagInit`/`TagStub` for tag 54 |
| 42 | 0x8b390 | 0x4e6d4 spikes_think | — (Opaque) |
| 43 | 0x8b394 | 0x4e780 tag_spikes_init | `TagInit`/`TagStub` for tags 13,14,15,16,17,18 |
| 44 | 0x8b398 | 0x4e870 tag_spikes2_init | `TagInit`/`TagStub` for tags 21,22 |
| 45 | 0x8b39c | 0x4e8bc tag_spikes3_init | `TagInit`/`TagStub` for tags 27,28 |
| 46 | 0x8b3a0 | 0x4e918 tag_barrels2_init | `TagInit`/`TagStub` for tag 20 |
| 47 | 0x8b3a4 | 0x4e944 tag_discs2_init | `TagInit`/`TagStub` for tag 19 |
| 48 | 0x8b3a8 | 0x4e970 tag_balloons2_init | `TagInit`/`TagStub` for tag 23 |
| 49 | 0x8b3ac | 0x4e99c tag_hangbombs2_init | `TagInit`/`TagStub` for tag 24 |
| 50 | 0x8b3b0 | 0x4e9c8 tag_spikes_disc_init | `TagInit`/`TagStub` for tags 29,30 |
| 51 | 0x8b3b4 | 0x4ea2c tag_disc_spike_disc_init | `TagInit`/`TagStub` for tags 25,26 |
| 52 | 0x8b3b8 | 0x4ea70 tag_combo_unused | — (Opaque) |
| 53 | 0x8b3bc | 0x4ecdc bomber_think | — (Opaque) |
| 54 | 0x8b3c0 | 0x4edf0 bomber_setup | `TagInit`/`TagStub` for tags 50,53 |
| 55 | 0x8b3c4 | 0x4f07c bomb_think | — (Opaque) |
| 56 | 0x8b3c8 | 0x4f1fc missile_launcher_think | `MissileGun` |
| 57 | 0x8b3cc | 0x31210 player_think | `System` (slot 0) |
| 58 | 0x8b3d0 | 0x32324 tossed_package_think | `TossedPackage` |
| 59 | 0x8b3d4 | 0x177ac tagspawn_vehicle_parked | `TagInit`/`TagStub` for tag 34 |
| 60 | 0x8b3d8 | 0x1788c tagspawn_vehicle_wreck | `TagInit`/`TagStub` for tag 33 |
| 61 | 0x8b3dc | 0x17920 tagspawn_vehicle_random | `TagInit`/`TagStub` for tag 35 |
| 62 | 0x8b3e0 | 0x2161c enemy_fireball_think | `Fireball` |
| 63 | 0x8b3e4 | 0x217b4 rear_blob_think_unused | — (Opaque) |
| 64 | 0x8b3e8 | 0x21a38 plasma_shell_think | `PlasmaShell` |
| 65 | 0x8b3ec | 0x21e90 dropped_mine_think | `DroppedMine` |
| 66 | 0x8b3f0 | 0x21ff0 enemy_missile_think | `EnemyMissile` |
| 67 | 0x8b3f4 | 0x22d3c walking_mine_think | `WalkingMine` |
| 68 | 0x8b3f8 | 0x28f08 roofgun_burst_think | `RoofgunBurst` |
| 69 | 0x8b3fc | 0x29468 roofgun_tracer_think | `RoofgunTracer` |
| 70 | 0x8b400 | 0x294f8 shotgun_think | `Shotgun` |
| 71 | 0x8b404 | 0x296ac shocker_wave_think | `ShockerWave` |
| 72 | 0x8b408 | 0x297bc shocker_init_think | `ShockerInit` |
| 73 | 0x8b40c | 0x278b8 reaper_think | `Reaper` |
| 74 | 0x8b410 | 0x27a08 reaper_init_think | `ReaperInit` |
| 75 | 0x8b414 | 0x27a80 homing_missile_think | `HomingMissile` |
| 76 | 0x8b418 | 0x27e60 snakebite_init_think | `SnakeBiteInit` |
| 77 | 0x8b41c | 0x27ee8 hideshriek_init_think | `HideShriekInit` |
| 78 | 0x8b420 | 0x282d0 obliterator_think | `Obliterator` |
| 79 | 0x8b424 | 0x28558 obliterator_init_think | `ObliteratorInit` |
| 80 | 0x8b428 | 0x28720 obliterator_bomb_think | `ObliteratorBomb` |
| 81 | 0x8b42c | 0x28a28 snakebite_child_think | `SnakeChild` |
| 82 | 0x8b430 | 0x26d88 special_gun_think | `SpecialGun` |
| 83 | 0x8b434 | 0x26f28 special_gun_init_think | `SpecialGunInit` |
| 84 | 0x8b438 | 0x2771c special_tracer_think | `SpecialTracer` |
| 85 | 0x8b43c | 0x299b8 belcher_think | `Belcher` |
| 86 | 0x8b440 | 0x29b94 belcher_spawn_think | `BelcherInit` |
| 87 | 0x8b444 | 0x29cc8 mortar_think | `Mortar` |
| 88 | 0x8b448 | 0x29ec4 mortar_spawn_think | `MortarInit` |
| 89 | 0x8b44c | 0x2a0ec mortar_fragment_think | `MortarFragment` |
| 90 | 0x8b450 | 0x2a1e8 flamer_think | `Flamer` |
| 91 | 0x8b454 | 0x2a5a4 flamer_init_think | `FlamerInit` |
| 92 | 0x8b458 | 0x2a6f4 fission_think | `Fission` |
| 93 | 0x8b45c | 0x23a08 widowmaker_think | `Widow` |
| 94 | 0x8b460 | 0x23b10 widowmaker_init_think | `WidowInit` |
| 95 | 0x8b464 | 0x23bd0 spikemine_think | `SpikeMine` |
| 96 | 0x8b468 | 0x23d04 spikemine_init_think | `SpikeInit` |
| 97 | 0x8b46c | 0x23df0 devastator_think | `Devastator` |
| 98 | 0x8b470 | 0x24014 devastator_init_think | `DevastatorInit` |
| 99 | 0x8b474 | 0x2412c smoke_puffs_think | `System` (slot 3) |
| 100 | 0x8b478 | 0x2452c groundround_think | `GroundRound` |
| 101 | 0x8b47c | 0x24934 groundround_init_think | `GroundRoundInit` |
| 102 | 0x8b480 | 0x3da4c explosion_think | `Explosion` |
| 103 | 0x8b484 | 0x3dacc explosion_think_b | `ExplosionB` |
| 104 | 0x8b488 | 0x3db4c explosion_think_release | `ExplosionRelease` |
| 105 | 0x8b48c | 0x3e1f8 particles_think | `System` (slot 1) |
| 106 | 0x8b490 | 0x3e3e8 particles_init_think | `System` (slot 1, first frame only; written back as 105) |
| 107 | 0x8b494 | 0x3e4d8 explosion_in_face_think | `ExplosionInFace` |
| 108 | 0x8b498 | 0x40e0c render_view_cells | `System` (slot 48) |
| 109 | 0x8b49c | 0x315f4 player_spawn_think | `System` (slot 0, first frame only; written back as 57) |
| 110 | 0x8b4a0 | 0x3609c anim_textures_think | `System` (slot 2) |
| 111 | 0x8b4a4 | 0x20640 ped13_gen_init_unused | — (Opaque) |
| 112 | 0x8b4a8 | 0x2106c football_spawner_think | `MobSpawner` (kind football) |
| 113 | 0x8b4ac | 0x212b0 zoo_spawner_think | `MobSpawner` (kind zoo) |
| 114 | 0x8b4b0 | 0x20ac8 zombie_spawner_think | `MobSpawner` (kind zombies) |
| 115 | 0x8b4b4 | 0x3d9b0 explosion_think_c | `ExplosionC` |
| 116 | 0x8b4b8 | 0x4f524 toilet_spawner_think | `ToiletSpawner` |
| 117 | 0x8b4bc | 0x49778 boss_plasma_think | — (Opaque) |
| 118 | 0x8b4c0 | 0x48cd4 tagspawn_hover_flyer | `TagInit`/`TagStub` for tag 48 |
| 119 | 0x8b4c4 | 0x49894 tagspawn_blimp | `TagInit`/`TagStub` for tag 38 |
| 120 | 0x8b4c8 | 0x46448 random_explosions_think | `RandomExplosions` |
| 121 | 0x8b4cc | 0x2053c ped13_gen_think_unused | — (Opaque) |
| 122 | 0x8b4d0 | 0x3547c dac_set_main_palette | — (Opaque) |
| 123 | 0x8b4d4 | 0x354b4 screen_flash_white_think | `ScreenFlash` |
| 124 | 0x8b4d8 | 0x35450 fog_flash_decay | — (Opaque) |
| 125 | 0x8b4dc | 0 (terminator) | |

### 2.3 Converting between port `Think` values and indices

**Writing (port → index):**

| port | index written |
|---|---|
| `Free`, slots 0..9 and 30..49 | −1 (`0xffffffff`) |
| `Free` or `StreetIdle`, slots 10..29 | 21 (`street_slot_idle`). The pool slots must never be free in the original, because a load does not rerun `level_spawn_core_objects` (§3.4). |
| `System`, by slot | 0 → 57 `player_think`; 1 → 105 `particles_think`; 2 → 110 `anim_textures_think`; 3 → 99 `smoke_puffs_think`; 48 → 108 `render_view_cells`; 49 → 20 `cockpit_overlay_think` |
| `TagInit` / `TagStub` | the index of `0x85d64[tag].fn` (12-byte records: u32 fn, u16 variant). Tag → index: 1-3 → 23, 4-6 → 29, 7-9 → 25, 10-12 → 27, 13-18 → 43, 19 → 47, 20 → 46, 21-22 → 44, 23 → 48, 24 → 49, 25-26 → 51, 27-28 → 45, 29-30 → 50, 31-32 → 5, 33 → 60, 34 → 59, 35 → 61, 36 → 10, 37 → 4, 38 → 119, 39 → 31, 40 → 2, 41 → 6, 42 → 7, 43 → 9, 44 → 13, 45 → 7, 48 → 118, 50 → 54, 51 → 36, 53 → 54, 54 → 41, 55 → 36, 60-63 → 12. |
| `MobSpawner` | by kind (+0x3e): mad mob 14, zombies 114, football 112, zoo 113 |
| `Opaque` | `orig_think` unchanged |
| every other `Think` | the single index in the table above |

A `TagStub` record must leave the original's init in a state it can run. Write it the way
`map_tag_spawn_actor` 0x253e8 leaves a fresh tag: x and y = the cell origin, `+0x24 = −1`, `+0x34` = variant,
`+0x48 = 1`, `+0x6c` = the cell pointer. When the original loads it, the init runs on the next frame and
creates the real object.

**Reading (index → port):**

- −1: `Free`. In slots 10..29 this cannot happen in an original save; treat it as `StreetIdle`.
- 0..124 with a port `Think`: that think. Use the slot for `System`, +0x3e for `MobSpawner`, and the
  cell's tag for `TagInit`. If the record has no tag cell, take the first tag in the list above.
- 106 `particles_init_think` in slot 1, or 109 `player_spawn_think` in slot 0: `System`. These are the
  first-frame thinks; a save can only hold them if it was made before the first frame ran.
- An index whose function is a tag init that the port does not run: `TagStub` with that tag.
- Any other index the port lacks: `Opaque`, with `orig_think = index` (§4.4).

### 2.4 Pointers in the save

Only four places in the save hold pointers:

| where | points into | conversion |
|---|---|---|
| obj +0x00 | code | swizzled to an index (§2.2) |
| obj +0x6c `tag_cell` | the map grid (heap) | `ptr = B + 2·idx`, 0 ↔ −1 |
| block 75 +0 `fare_dest_cell_ptr` | the map grid (heap) | `ptr = B + 2·idx` |
| block 75 +0xc `fare_scan_rec_ptr` | the data object (static 0xa9c28) | write-only, keep raw |
| obj +0x1c | always 0 | keep raw |

**The map grid.** `alloc_map_buffers` 0x2b47c mallocs it once at start-up (26000 bytes) and keeps the result
in dword `map_grid_ptr` 0x932f8. Cells are u16, row-major: `map_cell_ptr(x, y)` 0x44b20 returns
`[0x932f8] + 2·((x>>9) + W·(y>>9))`, where `W` = word `map_width` 0x937bc. The port's cell index is
`cy·W + cx`, so:

```
ptr = B + 2 * idx            idx = (ptr - B) / 2            (B = the original's value of [0x932f8])
```

`B` is a DOS/4GW heap address. It does not change within one run of the original, since the buffer is reused
by every zone, but it depends on everything malloc'ed before it. That includes `load_game_enc` and
`sound_load_vocs`, whose size depends on the sound configuration, and the DPMI host's memory layout. **No
static value of B can be derived from the executable.** This is a fragility of the original too: one of its
saves only works in an original run that has the same heap layout.

**Recovering B from an original save.** The fare destination gives an exact value when
`passenger_aboard != 0` and `mission_type` is 0, 2, 4 or 7. For those types, `fare_dest_gx/gy` is a cell
corner or centre plus the district offset, and

```
cx = (fare_dest_gx - ox*256) >> 9      cy = (fare_dest_gy - oy*256) >> 9     (ox, oy = word 0x8c710/0x8c712 + 4*zone)
B  = fare_dest_cell_ptr - 2*(cy*W + cx)
```

This holds for both the random spots (gx = cell·512 + ox·256) and PACKAGE (gx = x1·512 + 256 + ox·256).

Otherwise, use the objects. For each record with `+0x6c != 0` whose think is a static tag object (generators,
turrets, city objects, parked or wrecked vehicles, toilets), each candidate is
`B_c = ptr - 2*((y>>9)*W + (x>>9))`. Score each distinct even `B_c` by how many of the save's pointers land,
as `(ptr - B_c)/2`, inside `[0, W·H)` on a cell whose tag bits (`cell >> 10`) are non-zero in the freshly
loaded map of the saved zone. Take the best. If no pointer is non-zero, B does not matter for this save.

**Writing for the original.** The port keeps `orig_map_base {uint32 value; bool learned}` in its settings,
updated whenever it loads an original save from which B can be recovered. When it writes:

- `fare_dest_cell_ptr` = B + 2·idx, using the default `kDefaultMapBase` if B was never learned.
  `kDefaultMapBase` is **unknown**. Measure it once in DOSBox: take a fare in the original, save, and apply
  the formula above (TODO, §6).
- obj +0x6c: if B was learned, B + 2·idx. **If B was not learned, write 0.** A wrong pointer would make
  `map_cell_clear_flag80` (via `obj_despawn_release_cell` 0x19e58) set a bit in a random heap byte in the
  original. With 0, the cost is that a waiting fare ped cannot be boarded, because the fare ped's boarding test (0x1f9ea) compares
  `cab_cell_ptr` 0x93310 with +0x6c, and that a tag can spawn a second copy. The second cost already happens
  after any original load (§3.4).
- An index of −1 (no cell) is written as 0. On load, any pointer outside `[B, B + 2·W·H)` becomes −1.

---------------------------------------------------------------------------------------------------
## 3. The original's save and load code

### 3.1 Where saving is possible

The in-game options menu opens only when Esc is pressed in drive mode (`game_key_commands` 0x2cd06) and
all of these hold:

- word 0x93918 is 0 (no cockpit redraw pending);
- `zone` is not 5 (SCITY);
- `mission_state` is not 99 (DONE).

The menu (`options_menu_select` 0x2ad04) offers New, Resume, Load, Save and Quit. From the start menu, only
Load is available. A saved game is therefore always in zones 0..4, in the driving loop,
and outside the map, bay and terminal screens (`screen_request` 0).

### 3.2 File names and I/O

`make_save_filename(n)` 0x46fa0 does `sprintf(0xa91e0, "%s\\save%d.gam", install_dir 0x8e6b0, n)`, with
n = word `save_menu_slot` 0xa924e (0..4). The modes are `"rb"` (0x832d4) and `"wb"` (0x832d8). **No fopen
result is checked**: a missing file crashes the original (frontend B3).

**Menu entry** (`save_load_menu(mode)` 0x46fc0): `clear_save_descriptions(-1)`, then
`read_save_descriptions(-1)` 0x476d8 reads each of the five files. It reads 1 byte and then 40 bytes into
the same 44-byte buffer (`save_desc_ptrs` 0x8ae44 → 0x82ee0 + 0x2c·i), so the 40-byte description overwrites
the flag byte. It then turns every character outside 0x20..0x5a into a space.

**Save** (mode 0). Enter on a slot runs `text_input_clear` 0x13344, which sets 40 spaces, then byte 39 = 0,
then cursor = 0. The player types; Enter sets `save_countdown` 0xa9254 = 1. On the next frame
`save_game` 0x479b0 runs:

```
save_swizzle_object_ptrs()
f = fopen(name, "wb")
fwrite("1", 1, 1, f)
fwrite(text_input_buf 0x8e710, 1, 40, f)
for each table entry while size >= 1: fwrite(addr, 1, size, f)
fclose(f)
save_unswizzle_object_ptrs()
```

After 30 more frames the menu returns to the options menu. Saving does not change any game state.

**Load** (mode 1). Enter on a slot runs `save_slot_first_byte` 0x478e8. If the byte is `'0'`, the menu shows
"SORRY THERE IS NO GAME SAVED HERE" (message 7). Otherwise it asks Y/N, and Y sets `load_confirmed` 0xa9248.
The menu loop then calls `load_game` 0x47a4c:

```
reset_level_state()          // 0x326a8: clears flags, timers, clock, ticker id, passenger, mission state, ...
reset_player_inventory()     // 0x3297c: weapons, repair items, hull 400, cash = start_cash
f = fopen(name, "rb")
fread(stack, 1, 41, f)       // the header is read and ignored
for each table entry while size >= 1: fread(addr, 1, size, f)
fclose(f)
save_unswizzle_object_ptrs()
rubble_list_reapply()        // 0x4672c: write 0x7f into the map for each rubble rectangle (undone below)
```

Then `game_state = 3`, a palette fade, and `save_load_menu` returns 1. `options_menu_select` sets
`load_start_paused` 0x864e2 = 1 and `game_state = 3`, and leaves the menu.

**Validation: none.** Any first byte other than `'0'` loads. The file length is not checked; a short file
leaves the remaining blocks holding the values that `reset_*` set or that the running session had. Out-of-range
think indices are not checked either.

### 3.3 Why the reset calls matter

`reset_level_state` and `reset_player_inventory` run before the read, so every global they touch that is
**not** in the save is left at its reset value. These include `game_seconds` 0x933f4 = 0, the 0x933f8/0x93408
frame accumulators, `pause_flag`, `player_state` = 0, `overlay_message_id`, `look_dir`, `hud_redraw`,
`screen_request`, many weapon HUD words, the cd track and `progression_reset`. Everything both reset and
saved is then overwritten by the save.

### 3.4 What happens after the load (`game_main` 0x102d5, `game_state` 3)

```
load_ldoor35_screen; show_wait_screen
level_load()                  // the zone's actors, weapon sprites, walls, MAP (overwrites the map grid:
                              //   all cell 0x80 "spawned" bits are clear, rubble gone), BLK/BSP, floor,
                              //   shade tables, radar icons, COLLDAT/TRIGDAT, sky
level_start():
    pal_fade_out
    (obj_clear_all skipped: load_start_paused)
    level_start_reset_pos 0x2c0ac:
        player_place_zone_start(zone)   // places the cab only if cam_pos.x == -1, which a save never has
        rubble_list_clear               // rubble_count = 0  -> BUG: bombed buildings come back
        wall_probes_reset; 0x871a4/0x974e0 = 0x933fc; 0x974e0[0..11] = 0
    hud_reset_caches; hud_reset_target_caches
    splat_lists_reset 0x2d3a8
    fare-scan cursor = map start; missil_time_field 0x938dc = 60   -> BUG (below)
    (level_spawn_core_objects skipped: load_start_paused)
    player_physics_init            // speed_fx, drift, drift rate, analog = 0; physics constants
    ModeX_ReenableSplitHUD; load_cab_screen_level; build_shade_tables
init_animated_blocks              // fare_rate 0x88c4e and fare_time_pct 0x937a0 from the zone
load_start_paused: pause_flag = 1, player_state = 2   (no "press a key" start message)
load KEMOMAP palette; if passenger_aboard: build_passenger_portrait(...) from the saved parts
load_passenger_sprites (uses passenger_sprite_idx); cockpit_draw_porthole; ldoor_restore_from_mirror
set_view_angle(heading); timer_ticks.hi = 10; render_three_frames; fade in; game_state = 1
main loop: pause_flag -> pause_loop 0x133b0 draws "GAME PAUSED" and waits for any key
```

So a loaded game starts **paused, in drive mode, with the cab stopped** (`speed_fx` = 0). `player_speed`
0x9381c keeps its saved value until the first physics step recomputes it.

What the reload derives or overwrites, in addition to §3.3:

| global | after a load |
|---|---|
| the map grid | reloaded from the .MAP: no rubble, no "spawned" bits |
| rubble_count 0x937a8 | 0 (the list itself stays in memory and in the next save) |
| missil_time_field 0x938dc | 60 |
| speed_fx, drift, drift rate, analog throttle | 0 |
| view_cam_pos, view_heading, cab_cell_ptr, on_lift | recomputed on the first frame |
| fare_rate, fare_time_pct | from the zone |
| splat lists, wall probes, HUD caches | reset |
| fare_strings 0xa9be0 | not reloaded; the next map visit with a passenger aboard calls `load_fare_strings(fare_selector)` |

**BUG (rubble).** The rubble list is restored and applied by `rubble_list_reapply`, but `level_load` then
reloads the map and `level_start` clears the count. Bombed buildings come back after a load.

**BUG (missil_time_field).** `level_start` sets it to 60. Loading during a zone's final (password) mission
(value 10) or after it (0, fares disabled) turns fares back on and forgets that the mission is final. The
password reward and the "fares off" state are lost.

**BUG (duplicates).** All "spawned" cell bits are clear after the reload, but the tag objects saved in the
table still exist. The probe can spawn a second copy of a live tag object. The live object's later
`map_cell_clear_flag80` is harmless.

### 3.5 Loading across zones, and state the save does not cover

`level_load` uses the saved zone, so the map, sprites, enemy and shop data, the GAME.ENC slice and the fare
files all follow the save, whichever zone the running game was in. Objects, the cab, the rubble list and the
fare destination are all in the coordinates of the saved zone. Nothing in the save depends on the zone the
player loaded from.

State from the running session that **survives** a load in the original, because it is neither saved nor
reset: `scity_from_zone` 0x9313e (harmless, since SCITY cannot be saved), `map_dest_gx/gy` (the compass
target of a selected bay; **BUG**, it can point at a spot in another zone), the spawner phase and probe index,
`group_rr` 0x842ac, the particle and puff buffers, `hitflash` 0x93494, `drop_result`/`drop_cell`, and the Watcom
`rand()` seed. The port resets all of these to their level-start values on load (§4.5), except `crand`, which
keeps running. These are deliberate, harmless deviations.

---------------------------------------------------------------------------------------------------
## 4. Port design

### 4.1 Module

`port/src/game/save_game.h/.cpp` (namespace `q::save`), with no SDL and no file system access. This is the file
named in `frontend_spec.md`. The front end and the platform layer own the files (§5.3).

```cpp
namespace q::save {

inline constexpr size_t kHeaderSize = 41, kDescLen = 40, kImageSize = 7003;
inline constexpr int kSlots = 5, kObjSlots = 50, kObjSize = 0x7c, kThinkCount = 125;

struct BlockDef { uint32_t addr; uint16_t size; uint16_t file_off; };
extern const std::array<BlockDef, 104> kBlocks;   // table 0x8afa0 in file order (small numeric table, embedded)
extern const std::array<uint32_t, 125> kThinks;   // table 0x8b2e8 (function addresses, documentation/tests)
bool block_table_matches(const ExeImage& exe);    // test helper: compare with the player's SKIPIT.EXE

// The 7003-byte image, addressed by ORIGINAL address. Every accessor asserts that
// [addr, addr+width) lies inside one block, and resolves the 0x93508 duplicate by
// writing both copies and reading block 75's.
class SaveImage {
public:
    std::array<uint8_t, kImageSize> bytes{};
    bool valid() const;                                  // bytes[0] == '1'
    std::string description() const;                    // 40 chars, outside 0x20..0x5a -> ' '
    void set_description(std::string_view text);         // §5.2
    int  s8(uint32_t a) const;  int s16(uint32_t a) const;  int32_t s32(uint32_t a) const;
    uint32_t u32(uint32_t a) const;
    void put8(uint32_t a, int v); void put16(uint32_t a, int v); void put32(uint32_t a, int64_t v);
    std::span<uint8_t, kObjSize> object(int slot);      // file offset 311 + 124*slot
};

enum class SlotState { Missing, Empty, Valid, Corrupt };
SlotState classify(std::span<const uint8_t> file);       // §4.6
std::optional<SaveImage> parse(std::span<const uint8_t> file);
std::array<uint8_t, kImageSize> serialise(const SaveImage& img);
std::array<uint8_t, 16> empty_slot_file();                // "0NO GAME SAVED\r\n"

struct MapBase { uint32_t value = 0; bool learned = false; };

// Everything a save touches, by reference. DriveScene builds it.
struct Session {
    GameState& game; Player& player; ObjectSystem& objects; Inventory& inventory; WeaponState& weapons;
    const Level& level;           // map width/height and cell tags (pointer conversion and B inference)
};

// port -> image. `base` is the image last loaded into this session (or new_game_base()); every R byte and
// every byte of an object slot that has not been respawned since that load is taken from it.
SaveImage capture(const Session& s, const SaveImage& base, const MapBase& b);
SaveImage new_game_base();        // zeros + the reset_player_inventory/new-game defaults of the R bytes

// image -> port, in two steps around the level reload (§4.5):
int  saved_zone(const SaveImage& img);
void apply(const SaveImage& img, Session& s, MapBase& b);   // after the zone's Level is loaded
}
```

Serialise explicitly, with shifts and masks. Never `memcpy` a struct: the port's fields are `int` and its
structs have their own layout. Narrow on write with `static_cast<uint16_t>` (wrapping, like the original),
and sign-extend s16 on read. bools are 0/1 s16.

### 4.2 State to add to the port (the X rows, and what makes the M rows reachable)

| what | where | why |
|---|---|---|
| `battery_type`, `battery_charge` (0x92590/0x92594), `battery_flash_ctr` (0x88a68) | `Player` | blocks 3 and 103; also needed for the repair shop and the battery gauge |
| `hazard_ctr` (0x88c3c) | `Player` (now a function-static in player.cpp:170) | block 102 |
| `clock_seconds`, `clock_minutes`, `clock_hours` (0x937cc/0x937d6/0x937de) | `GameState` (driven by `ObjectSystem`'s frame counter, or replacing it) | blocks 17..19; `reset_level_state` copies `clock_seconds` into the hazard counter |
| `fare_waiting` (0x934fc) | `GameState` | block 75 +4 |
| `Think::Opaque` + `GameObject::orig_think` | `objects.h` | §4.4 |
| a per-slot "respawned since load" flag | `ObjectSystem`, set in its spawn and release helpers | lets `capture` choose between raw bytes and zeros |
| `Player::SaveState save_state() const; void load_state(const SaveState&)` | `Player` | the M fields are private and only have getters |
| `ObjectSystem::slot(int)` (mutable), `clear_spawned_cells()`, `reset_for_load()` | `ObjectSystem` | apply and the load-time resets |
| `MapBase orig_map_base` | settings (front end) | §2.4 |

The R rows need no port fields; their bytes live in the base image.

### 4.3 capture (port → image)

1. Copy `base`. Set byte 0 to '1' and the description (§5.2).
2. Write every M field at its address, with the widths in §1. For the D rows, write: view_cam_pos = cam_pos;
   analog = drift = 0; the MISSIL rectangle copies = `missil.mp[0..3]`; `street_pool_slots[i]` = 10 + i;
   on_lift = 0.
3. Rubble: write count = `min(size, 30)` and the first `count` entries. Keep the base bytes after them.
4. Objects. For each slot, if the slot was respawned or freed since the base was loaded, zero its 124 bytes
   first. Then write every modelled field (§2.1), choosing the ped or vehicle field. Write the think index
   (§2.3). Write +0x6c from `tag_cell` (§2.4).
5. `fare_dest_cell_ptr` from `fare_dest_cell` (§2.4). If `fare_dest_cell == -1`, keep the base value: the
   original does not read it for that job type.

### 4.4 Opaque objects

An index the port cannot run (22 entries in §2.2: city objects, pushables, launchers, wall guns, spikes,
bombers, bombs, the boss plasma, the gunman group, the fog flashes, the palette think and the unused entries) is loaded as `Think::Opaque` with
`orig_think` set. Its raw bytes stay in the base image. While the port has not stepped, `capture` writes the
record back unchanged.

Behaviour: in a street-pool slot (10..29), use `tag_stub_think`, which releases the slot when it is more than
5 cells from the cab. In any other slot, free it on its first think. Do not draw it. When the port later
implements one of these functions, give it a real `Think` and remove it from the Opaque set.

### 4.5 Load procedure in the port (mirrors §3.2-§3.4)

1. Read the file and `parse`. Refuse Missing, Empty and Corrupt slots (the original's behaviour for '0').
2. Do the equivalents of `reset_level_state` and `reset_player_inventory`.
3. Load the level of `saved_zone(img)` (zones 0..4; reject anything else).
4. `apply`:
   - set every M field; derive `rubble`, `missil.final_field = fares_field`, and `fare_dest_cell`;
   - infer or keep B (§2.4);
   - convert the objects (§2.3) and set `cell_spawned_` all clear (the reloaded map);
   - set `game_seconds = 0`.
5. Do what `level_start` does on load:
   - no `obj_clear_all` and no core spawn;
   - the cab is not re-placed;
   - `player_physics_init`: speed_fx = 0, drift = 0, steer = 0;
   - reset the HUD caches, splats, wall probes and the fare-scan cursor;
   - reset the session-only state listed in §3.5 to level-start values;
   - `fare_rate`/`fare_time_pct` from the zone;
   - rebuild the passenger portrait and sprites from `look`/`passenger_sprite_idx`.
6. Start paused (`pause_flag` = 1, `player_state` = 2): "GAME PAUSED" until a key is pressed.

The three BUGs of §3.4 are decisions for the owner. The proposed defaults below keep both directions of
compatibility, because the original applies its own reload rules to anything the port writes:

| bug | port default | effect on compatibility |
|---|---|---|
| rubble lost | **fix**: keep `rubble` and re-apply it after the map loads | none: the original ignores the count on load anyway |
| missil_time_field = 60 | **fix**: keep the saved value | none: the original still resets it when it loads a port save |
| duplicate tag objects | **keep** (clear `cell_spawned_`), as the original | none |

### 4.6 Slot classification and validation

| state | rule |
|---|---|
| Missing | no file |
| Empty | first byte `'0'` (the shipped placeholders), or an empty file |
| Valid | first byte `'1'`, length ≥ 7003 (extra bytes are ignored), zone 0..4, every think dword is −1 or 0..124 |
| Corrupt | anything else. The original would load these anyway; the port refuses them and lists the slot as "CORRUPT SAVE" |

The description is shown for Valid and Empty slots, mapped as the original maps it.

### 4.7 Round-trip tests (`tests/test_save_game.cpp`)

**Real saves:** none exist. All five `extracted/Q/SAVE*.GAM` are the 16-byte `"0NO GAME SAVED\r\n"`
placeholders (dated 1996-12-24), and the CD image contains the same five placeholders. The tests below build images from the
port and from synthetic data. One test is ready for real saves.

1. **Block table:** 104 entries; the offsets start at 41 and add up to 7003. Only the 0x93508 overlap exists.
   With `QUARANTINE_DATA`, the table equals the one in SKIPIT.EXE (0x8afa0), and `kThinks` equals 0x8b2e8.
2. **Placeholders:** every shipped `SAVEn.GAM` classifies as Empty, with the description "NO GAME SAVED" mapped
   as the original maps it (`\r` and `\n` → space).
3. **Addressing:** spot offsets: zone at 41, hull at 43, cash at 6551, `fare_selector` at 233 and 6571 (both
   written, 6571 read), slot s think at 311 + 124·s, MISSIL at 6587, rubble at 6747.
4. **Description:** encoding round trip; 17-character limit; byte 40 of the file is 0x00; lower case is
   upper-cased; other characters are dropped.
5. **Think mapping:**
   - every port `Think` maps to an index and back (System per slot, MobSpawner per kind, TagInit/TagStub per
     tag);
   - every index 0..124 maps to some port value (Opaque included);
   - 125 and above are rejected.
6. **port → bytes → port:** run the existing headless fare, PACKAGE, GANG JOB and bomb-job sessions to
   mid-job. `capture`, then `apply` into a fresh session on the same zone, and compare every M field of
   `GameState`, `Player`, `Inventory`, `WeaponState` and all 50 objects.
7. **bytes → port → bytes:** take the image from test 6, load it, and `capture` again with no step in between.
   The two images must be byte-identical. Repeat after filling every R byte (and every unmodelled object
   byte) with random values: they must survive.
8. **Pointers:**
   - with a learned B, `fare_dest_cell` and `tag_cell` round-trip;
   - B is recovered exactly from a synthetic original image with a passenger aboard (types 0 and 7);
   - B is recovered by object scoring when there is no passenger;
   - with no B learned, +0x6c is written as 0.
9. **Load semantics:** after the §4.5 sequence, `speed_fx == 0`, the game is paused, `game_seconds == 0`,
   the pool slots are `StreetIdle` or live, and the fare and mission continue, ending with a drop-off at the
   right cell. Rubble and `fares_field` follow the §4.5 decisions.
10. **Real-save hook:** if `QUARANTINE_SAVES` names a directory, every Valid file in it must load, and
    `capture` right after the load must reproduce it exactly, except for the D rows. The test is skipped when
    the variable is not set. The owner should create a few saves in DOSBox (a free drive, a fare, a GANG JOB,
    a bomb job with rubble) and point the variable at them. They also give `kDefaultMapBase`.

---------------------------------------------------------------------------------------------------
## 5. Encoding details

### 5.1 Endianness and widths

The original is 32-bit little-endian x86 (Watcom, flat model). Blocks are raw memory, so s16 = 2 bytes LE,
s32/u32/pointers = 4 bytes LE, and there is no padding between blocks. The only padding is inside blocks
(the u16 gaps in the weapon and repair entries, the fare block's +0x0a and +0x12), and §1.2 marks it as raw.
WebAssembly and x86-64 are little-endian, but the serialiser uses explicit byte order anyway.

### 5.2 The description (file bytes 1..40)

As written by the original: the player types into `text_input_buf` 0x8e710 after `text_input_clear` has set it
to 39 spaces and byte 39 to **0x00**. `text_input_edit(0, 15)` 0x13250 accepts only the scancode characters
of table 0x84150: `A-Z`, `0-9` and space (Backspace writes spaces). The cursor stops at index 16, so a
description is at most **17 characters**; at the limit, each new key overwrites character 16. So the original
always writes up to 17 characters from `[A-Z0-9 ]`, then spaces up to byte 39, then 0x00.

The port writes the same: upper-case the text, drop other characters, truncate to 17, pad with spaces to 39
bytes, and write 0x00 as the 40th byte. On read it accepts anything and shows `c < 0x20 || c > 0x5a` as a
space, as `read_save_descriptions` does. (`frontend_spec.md` §3 says "40 spaces"; the 40th byte is 0.)

### 5.3 Slot files and names

- **Name:** the original builds `<install dir>\save%d.gam` in lower case. The shipped files are upper case
  (`SAVE0.GAM`). DOS ignores case; Linux, macOS (sometimes) and the browser's virtual file system do not.
- **Reading:** the port lists the save directory and matches `save[0-4].gam` case-insensitively. If both
  cases exist, it takes the newest file.
- **Writing:** reuse the existing file's name if there is one, otherwise `SAVE%d.GAM` (upper case, like the
  shipped files). Write to a temporary file, then rename it.
- **Location:** `frontend_spec.md` §8.5 has the port write to its preference directory (the game files are
  read-only and are never modified). Moving saves between DOS and the port is a file copy in either direction.
  The port offers to import `SAVEn.GAM` from the game directory for slots it has no save for.
- **Missing files:** when the port exports a set of saves for the original, it must also create
  `empty_slot_file()` placeholders for the other slots. The original opens all five files without checking
  for errors and crashes on a missing one.
- **Size:** files are exactly 7003 bytes; placeholders are exactly 16 bytes.

---------------------------------------------------------------------------------------------------
## 6. Risks to byte compatibility

1. **Map heap base B (§2.4).** This is the only value in a save that the port cannot know statically. Until
   `kDefaultMapBase` is measured, the port's saves carry a fare destination the original may never detect
   ("arrival" fails, so the passenger can never be dropped off), and its +0x6c pointers are written as 0.
   Mitigation: learn B from any original save, measure the default in DOSBox, and note that the original has
   the same fragility between machines.
2. **No real original saves to test against.** Everything here comes from code reading. The first DOSBox save
   should be split with `tools/savegame.py` and checked field by field against §1.
3. **Opaque objects.** Objects the port cannot run survive only a load followed directly by a save. Once the
   port steps, they despawn or are freed, and a later save no longer contains them.
4. **Unmodelled object bytes.** The raw bytes of an object slot are trusted only until the port respawns it.
   If the "respawned since load" flag is missed in any spawn path, stale bytes from an old occupant are
   written back. The original would keep stale bytes too, but the values would differ.
5. **Ped and vehicle aliases (§2.1).** Choosing the wrong field for a shared offset writes a value the
   original's think does not expect. Test 6 must cover peds, vehicles, projectiles, generators and mission
   actors.
6. **Narrowing.** The port uses `int` everywhere; the save is s16 or s32. Values that overflowed in the
   original (cash above 32767) must wrap the same way on write. A port-only value outside s16 (for example a
   larger timer) would be silently truncated. Assert in debug builds.
7. **First-frame thinks and init thinks.** A port that saves at a different point in the frame from the
   original (between `spawn_dispatch` and `obj_run_all`) could write init thinks that the original then runs
   twice. Save only between frames, from the menu, like the original.
8. **Load-order differences.** The port's level start and the original's must agree on what a load
   overwrites (§3.4). Otherwise a port save loads differently in the two programs: for example the cab's
   speed, or `fares_field` if the owner chooses the fix.

---------------------------------------------------------------------------------------------------
## 7. Corrections to other notes

- `text_audio.md` "Save games" and `fares_missions_spec.md` §6 say 105 blocks; the table has **104** plus a
  terminator. `text_audio.md` lists the block at file offset 157 as starting at 0x932f4; that is block 6,
  `player x8`.
- `text_audio.md`: "0x88c4c passenger/mission active" is right. "0x938dc time limit" is `missil_time_field`
  (§3.2 of the fares spec).
- `tools/names_weapons.txt` `weapon_table` "5 x 8 bytes" and `weapons.h` `Inventory` "{word level, word ammo}":
  there are 6 entries of 8 bytes, `{u16 level, u16 0, u16 ammo, u16 0}` (§1.2).
- `frontend_spec.md` §3: `text_input_clear` sets 39 spaces and a 0 byte, not 40 spaces.
- `fares_missions_spec.md` §6: `fare_dest_cell_ptr` can be converted exactly (§2.4); dword 0x93504 is the
  write-only `fare_scan_rec_ptr`; word 0x934fc is `fare_waiting_flag`.
- The think table has 125 entries. Indices 111 (0x20640) and 121 (0x2053c) are an unused type-13 ped
  generator that nothing else references. 0x3eef0 is the only think outside the table, and it is dead code.

---------------------------------------------------------------------------------------------------
## 8. As implemented in the port (2026-10-21), and corrections to this spec

Code: `port/src/game/save_game.h/.cpp` (`q::save`), `port/src/frontend/save_slots.*` (files),
`port/src/frontend/save_menu.*` (the screen), `GameFlow` (wiring), `DriveScene::load_game` (§4.5).
Tests: `port/tests/test_save_game.cpp` (all ten points of §4.7; point 10 runs when `QUARANTINE_SAVES` is set).

**Corrections to the sections above**

| where | was | correct |
|---|---|---|
| §2.1, §2.3 "+0x3e for MobSpawner" | the spawner kind is read from +0x3e | The original tells the four spawners apart by their think function (indices 14, 114, 112, 113); nothing reads +0x3e for that. The port keeps the kind in its `GameObject::tag` bookkeeping and maps it to the index. |
| §1.2 fare block +0x04 | `fare_waiting_flag`: 1 at the hail, 0 at the drop | Writers: 1 at the fare ped's hail (0x1fa32; 0x454c6 is in the dead `fare_ped_ready_unused` path), 0 in `finish` (0x510fe, 0x5118a), when the offer is declined (0x51248) and when a PACKAGE is thrown away (0x32542). Still never read. |
| §3.4 | `render_three_frames` draws the paused screen | `render_three_frames` 0x133e4 calls `obj_run_all` and `hud_update` three times, so in the original the world advances three frames after a load (and at every level start) before the pause. The port runs nothing and redraws the vehicles only (`draw_for_viewer`), so the loaded state stays exactly the saved one until the player resumes. |
| §2.1 "On load, set both fields from the same word" | both meanings of a shared offset are set | The port reads only the meaning the record uses (`is_ped_record`: a ped think or class 4) and leaves the other at 0; `capture` uses the same rule, so the round trip is exact. |
| §4.7 test 7 | `apply` then `capture` is byte-identical | True for `apply` + `capture`. Through the full load (`DriveScene::load_game`) only block 12 (`speed_fx`, file bytes 175..178) differs, because `player_physics_init` zeroes it. |

**Decisions and port choices**

- **Map base B.** `save::kDefaultMapBase` is a placeholder (**0**, `kDefaultMapBaseMeasured = false`) until it is measured
  in DOSBox (TODO in `save_game.h`). `quarantine.ini [game] map_base = 0x...` overrides it and counts as measured.
  A save that reveals B (§2.4: a passenger of type 0/2/4/7, else the object vote) teaches it to the session; a recovered
  value equal to the unmeasured placeholder is not counted as learned (the port's own saves carry it). The vote
  generates a candidate from every record with a non-zero +0x6c and the cell under its position, scores by pointers
  that land on tagged cells, and breaks ties by records whose pointer is their own cell. Without a learned B the
  port writes 0 for every +0x6c and `B + 2·idx` with the placeholder for the fare destination; reading uses the
  save's own B, else the learned one, else the placeholder.
- **Think indices.** 106 and 109 (first-frame thinks) and any System index are written back as loaded while the
  slot is not reset. A System index in a foreign slot is kept as `Opaque`. Index 41 loads as `ToiletInit`; 7 and 9
  load as the tag init (`TagInit`) when the record's cell holds tag 42/45 or 43, otherwise as the ambient
  `PedWalker`/`PedStander`. Every other tag-init index loads as `TagInit` with the cell's tag (or the first tag that
  uses it); the port's `run_tag_init` then turns unported ones into `TagStub` on the first frame, like a fresh tag.
- **Respawned slots.** `ObjectSystem` marks a slot in `obj_spawn`, `street_pool_alloc`, the map-tag spawner, the
  ambient vehicle and ped spawners, `ped_init`, `kill` and `release`; `level_start` marks all, `load_reset` clears all.
- **Load bugs.** Fixed, as proposed in §4.5 (neither changes a file): the saved `fares_field` is kept, and the rubble
  list is kept and written back into the map (block 0x7e in zone 4 like `random_explosions_think`; the original's
  `rubble_list_reapply` uses 0x7f everywhere). Kept: the "spawned" bits are clear, so a live tag object can spawn twice.
- **State added** (§4.2): `GameState::clock_seconds/minutes/hours` (the day clock moved out of `ObjectSystem`'s frame
  counter; `reset_level_state` clears it), `GameState::fare_waiting`, `Think::Opaque` + `GameObject::orig_think`,
  `ObjectSystem::respawned()/load_reset()`, `Player::SaveState`. The battery fields were already in `Player`.
- **Files** (§5.3): the preference directory by default; `quarantine.ini [game] save_dir` points anywhere, e.g. at the
  original's game directory to share saves both ways. Lookup is case-insensitive (newest wins), writes reuse the
  existing name or `SAVE%d.GAM` through a temporary file, and every slot without a file gets the 16-byte placeholder.
  The web build keeps them in IDBFS (`/persist/saves`). The "import from the game directory" option is not
  implemented; `save_dir` covers it.
- **Validation** (§4.6): Missing slots list as "NO GAME SAVED" and act as empty; Corrupt ones list as "CORRUPT SAVE"
  and act as empty.

**What an original DOSBox save needs to contain** to pin B and validate compatibility: a save made **with a regular
passenger aboard** (accepted fare, mission type 0, `passenger_aboard` 1) or during a **PACKAGE** job gives B exactly
(`recover_map_base`, or `B = fare_dest_cell_ptr − 2·(cy·W + cx)` with §2.4's formula). One more save in the same
DOSBox session without a passenger but near map-tag objects (parked cars, wrecks, generators) checks the object vote
and that B is constant within a run; a save from a second DOSBox run (same configuration) shows whether B is stable
across runs. For the field-by-field check (`QUARANTINE_SAVES`): a free drive with traffic, a fare, a GANG JOB with
live gang cars, and a bomb job after the rubble appeared.
