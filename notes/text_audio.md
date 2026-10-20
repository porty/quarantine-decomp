# Quarantine: text, mission data, audio, config and save formats

Covers the `.ENC` files, the `MISSIL%d.IMG` mission scripts, VOC audio, the config/`*.DAT` files, the CD audio, save games and the UI strings.
Code addresses are linear addresses in SKIPIT.EXE obj1 (code base 0x10000, data base 0x80000).
Function names are in `tools/names_txt.txt`; the annotated listing is `out/obj1_annot_txt.asm`.
Runtime and HMI SOS names (fopen, fread, sosDIGIStartSample, ...) come from `names_core.txt`.

Tools:

| tool | purpose |
|---|---|
| `tools/decode_enc.py GAME_DIR out/text` | Decodes every .ENC file and MISSIL*.IMG to JSON and readable text. |
| `tools/voc2wav.py out/audio *.VOC` | Converts VOC to WAV and prints a one-line summary per file (`out/audio/voc_summary.txt`). |
| `tools/extract_strings.py out/le > out/text/strings.txt` | Extracts the UI strings, grouped by purpose. |
| `tools/savegame.py out/le [SAVEn.GAM]` | Prints the save-game layout, or parses a save file. |

Outputs in `out/text/`:

| file | contents |
|---|---|
| `fares_readable.txt` | All dialogue, one block per passenger or mission, with the role of each line. |
| `fare.txt`, `fare0..4.txt` | Raw XOR-decoded text. |
| `fare*.json` | Structured fares and missions, with their mission parameters linked in. |
| `missil.json` | Parsed mission scripts. |
| `game.json` | Prices and weapon stats. |
| `enemy.json` | Enemy stats. |
| `bstock.json` | Shop stock per level. |
| `pw.json`, `pw.txt` | Copy-protection table. |
| `strings.txt` | UI strings. |

## Levels

The level index is the word at 0x9391a (some code reads it as `0x93918>>16`).
It selects `fare%d.enc`, `missil%d.img`, and the per-level slices of BSTOCK, ENEMY and GAME.

| index | district | missions (byte 0x8ae3d+lvl) |
|---|---|---|
| 0 | OLD KEMO | 7 |
| 1 | DOWNTOWN CORE | 7 |
| 2 | THE PARKLANDS | 9 |
| 3 | THE PROJECTS | 11 |
| 4 | THE WHARF | 8 |

Completing a level's missions gives the password for the EXIT bay. The five passwords are a pointer table at 0x8413c:

1. THE MEEK SHALL INHERIT ZILCH
2. OMNICORP IS ALL KNOWING
3. KEEP THE OPRESSOR OPRESSING
4. HAVE YOU HAD YOUR HYDERGINE TODAY
5. KEMO CITY A NICE PLACE TO VISIT

## The "obfuscation"

There is only one scheme: XOR with 0x55 (bytes) or 0x5555 (words). Only FARE*.ENC and PW.ENC are XORed.
GAME/ENEMY/BSTOCK.ENC are plain little-endian int16 arrays despite the extension.

### FARE.ENC and FARE0-4.ENC (dialogue) — `load_fare_strings` 0x4ff10

`load_fare_strings(dest, idx)`:

- `idx >= 0`: opens `fare.enc` (regular passengers).
- `idx < 0`: opens `fare%d.enc` for the current level (missions) and sets `k = -idx`.

The file is plain text XORed byte-wise with 0x55. In the encoded file, `/`=0x7a, `"`=0x77, space=0x75, CRLF=58 5f.

Layout:
```
 / NAME-COMMENT\r\n "string0",\r\n "string1", ... "string5",\r\n / NEXT ...
```

The game does not parse records. It skips `k` raw 0x7a bytes, then takes the next six 0x77-delimited strings, wherever they are.
Each string is XORed back, NUL-terminated, and its pointer stored in 0xa9be0[0..5]. The text after `/` is only a comment.
So selector `k` loads the record with 0-based index `k-1`.
`decode_enc.py` copies this exact behaviour and flags records with the wrong number of quotes.

There is one data bug: FARE1 "UNMARKED PACKAGE B" has only 5 strings, so its failure line becomes the next record's offer line.
"DELIVER CD'S A" has 7 strings; the 7th is ignored.

Regular fares (FARE.ENC) have 80 records, each a passenger personality (PROFESSIONAL, BAKKER, LARABEAN, GROUCH, BUB, VIOLENT, ...).
The selector is `rand()%80+1` (0x1fa52).
The six strings are, roles inferred from content:

1. request
2. response if declined
3. response if accepted
4. nagging while running late
5. thanks on time
6. angry when late

Mission records (FARE0-4.ENC) come in A/B pairs per mission.
- Selector `-k` with `k = 2m+1` gives the A wording; `k = 2m+2` gives the B wording, which is used after a failure.
- String 0 starts with two hex-like code characters (`c>='A' ? c-0x37 : c-0x30`). They are skipped for display (0x52574: `+2`).
- The six strings are: offer, declined, briefing, info/"CONTENTS:", success, failure.

The two code characters:

- **char 0** is the mission type, stored at 0x9390e. It selects the setup routine and the HUD label from table 0x87114:

  | type | label | setup |
  |---|---|---|
  | 1 | HIT CAR | 0x45e3e spawns one target |
  | 3 | GANG JOB | spawner 0x45bc6, "ENEMIES LEFT" |
  | 5 | BOMB JOB | eject bomb with E |
  | 6 | MAD MOB! | sub_20d14 |
  | 7 | PACKAGE | 0x45f96 |
  | 8 | FLY BOSS | hoverboy, sub_13460 |
  | 9 | TOILETS! | sub_4f46c |
  | A | FOOTBALL | sub_20f98 |
  | B | PACKAGE | variant 0x45d92 |
  | C | ZOMBIES! | sub_209e8 |
  | D | ZOO MOB! | sub_211dc |

  Types 2 and 4 are unused; type 2 would fall to "DROP OFF".
- **char 1** is the record number in `missil<level>.img` (see below).

Sample (FARE0, `TANKER A`, code `31` = gang job, missil0 record 1):
```
offer:    HEY MAN, OMNICORP IS OPEN FOR ATTACK,  ARE YOU INTERESTED IN DOING A HIT?
briefing: GOOD!  FIVE RED TANKERS ARE FILLING UP ON THE ACTIVATOR CHEMICAL FOR HYDERGINE 344.  BLOW THEM UP.
success:  AWESOME!  A BLOW STRUCK AGAINST THE MIGHTY OMNICORP.  VIVA LA DIFFERENCE!
```

The text printer is `fare_text_typewriter_step` 0x4fdd8. It wraps words at 28 columns, `#` is a line break, and glyphs are drawn with `mx_blit640_t`.

### Mission progression (0x45a84 .. 0x45b58)

State variables:

| address | meaning |
|---|---|
| 0x937ac | Fares to go before the next mission is offered. Set to 2 at a new game, so the first mission comes on the 4th pickup. |
| 0x938d8 | Low 7 bits: next mission number `m`. Bit 7: use the B text. |

Rules:

- `progression_next_mission` (0x45aa4): if `m < missions[level]` and the countdown is below 0, it reloads the countdown from byte 0x8ae38+level (1 for every level) and returns `2m+1` (A) or `2m+2` (B). Otherwise it returns 0, which means a random regular fare.
- `progression_fare_done` (0x45b18): decrements the countdown. After a mission, it sets `m = m+1` and clears bit 7.
- `progression_mission_failed` (0x45b58): sets bit 7, so the same mission comes back with its B text.

The fare meter at 0x938e8 is moved into cash (0x93926) in $5 steps when the fare ends (0x50f2a).

### MISSIL0-4.IMG — mission scripts, not images (`load_missil_script` 0x454e8)

These are ASCII files with CRLF line endings.

Parsing:

1. Skip `n+1` `:` characters, where `n` is code char 1.
2. Read 400 bytes.
3. The first integer after `,` is the time limit, stored at 0x938dc. Regular fares use 60; the code compares it against 20.
4. The remaining integers up to the next `:` go to int16 0x93140[0..63].

Meaning of the 0x93140 values:

| index | meaning |
|---|---|
| [0..3] | Target rectangle x1, x2, y1, y2 in map cells, copied to 0x93902, 0x938fc, 0x93900, 0x938f6. |
| [4] (0x93148) | Payment, copied to the fare meter 0x938e8. Values are 500 or 1000. |
| [5] (0x9314a) | Count: enemies to spawn for gang/hit jobs; other types use it differently. |
| [6+9i ..] | Spawn entries, nine values each (below). |

Spawn entry fields: x, y, group (only entry 0's group is used, via 0x93150), b66 (obj+0x66), angle (90 or 270), f5c, f5e, hp, speed.
They are written into the actor table 0x8fc20.

Example from missil1.img:
```
:
,60            time limit
,87,90,33,35   target rect
,1000          payment
,3             count
,88,33,1,2,270,0,0,60,20   x,y,group,b66,angle,f5c,f5e,hp,speed (x3)
```

### PW.ENC — copy protection (`copy_protection_check` 0x47c44)

The file has 468 records of 4×u16, and every u16 is XORed with 0x5555. The game picks record `rand()%468`.

| field | meaning |
|---|---|
| group | Block of the manual chart, 1..7. |
| speed_mph | 55..90. Printed at row 15, col 0 into "...TRAVELLING AT 000MPH". |
| ped_weight | 120..132. Printed at row 14, col 9 into "PEDESTRIAN WEIGHING 000". |
| answer | 000..999. The player must type it as the "FLESH RATIO FACTOR". |

Background is copy.img, font is copyfont.spr, and the player gets 3 attempts.
Sample records: `1 55 120 123`, `1 56 120 345`.

### GAME.ENC — economy tables (`load_game_enc` 0x455fc, 366 bytes = 183 int16)

| words | destination | meaning |
|---|---|---|
| 0 | 0x93926 (and 0x8ed4a, the new-game value) | Starting cash = **10**. Cash is capped at 25000 (0x50f9d). |
| 1 | — | Unused (32). |
| 2..4 | 0x938d2, 0x938e0, 0x938d4 | Overwritten with 0 at a new game (0x327bc). 0x938e0 is the wrap count for 0x938f0. |
| 5..124 | 0x925b0 | 30 weapon records of 4 int16; index = category*5 + slot. |
| 125..172 | 0x91558 | 12 repair-bay records of 4 int16; index = category*3 + slot. |
| 173..177 | 0xa9174[lvl] → 0x88c4e | Per-level values, unknown: 20 15 15 30 40. |
| 178..182 | 0xa917e[lvl] → 0x937a0 | Per-level values, unknown: 70 140 55 90 100. |

**Weapon record: (price, damage, max_ammo, ammo_price).**
- damage is subtracted from enemy HP by `enemy_take_weapon_damage` 0x2e1f8.
- Buying a weapon fills ammo to max_ammo (0x12034).
- For category 5 (front machine guns) the last field is rounds per $1, not price per round (0x116bc).
- Categories: roof gun, hood weapon, missile rack, mine rack, rear/bumper, front MG.

Examples:

| weapon | price | damage | max ammo | ammo price |
|---|---|---|---|---|
| PUNISHER rail gun | 549 | 3 | 300 | 1 |
| CAN-MAN mortar | 2599 | 0 | 5 | 500 |
| REAPER missile | 349 | 20 | 10 | 18 |
| 22 cal MG | 199 | 1 | 250 | 10 rounds per $ |

**Repair-bay record: (price, unused, capacity, unit_price).** Category 0 is general repairs at $5 per point. The other items:

| item | price | capacity |
|---|---|---|
| dry cells | 249 | 30 |
| alkaline batteries | 799 | 60 |
| hover-grid charger | 2099 | 90 |
| steel armor | 349 | 100 |
| titanium armor | 899 | 200 |
| plastisteel armor | 1099 | 400 |
| argon cells (nitro) | 100 | max 3, at 100 each |

The shop price logic is `shop_compute_price` 0x1166c. Shop type is 0x83c34 (3 = weapon bay, 1 = repair bay), category 0x8e76e, slot 0x8e75e, buy-ammo mode 0x8e766.

### BSTOCK.ENC — shop stock (`load_bstock_enc` 0x12bb4, 500 bytes = 250 int16)

There are 50 words per level:
- 6×5 weapon-bay availability flags go to 0x83c40 (1 = sold here).
- 4×5 repair-bay flags go to 0x83c7c (only 3 slots per category are used).

### ENEMY.ENC — enemy tables (`load_enemy_enc` 0x45748, 2730 bytes = 1365 int16)

| words | destination | layout |
|---|---|---|
| 0..34 | 0x93660 | [5 levels][7 groups]: vehicle type per enemy group. 99 means the group is unused. |
| 35..69 | 0xa9188 | [5][7]: spawn condition (0x17a53). 3 = always, 1 = only while 1 <= 0x937be <= 11, 2 = otherwise. |
| 70..194 | 0x936a6 | 25 vehicle-type records × 5 (21 used); see below. |
| 195..244 | 0xa9160 | [5 levels][10] (current level only): damage dealt to the player by different attack handlers through `player_take_damage` 0x31f88. Indices 2, 3, 4, 6, 7, 8 are used, at 0x21673, 0x221a2, 0x21f3c, 0x4d488, 0x4f17f, 0x22f25. Level 0: 9 0 0 40 80 30 0 40 30 0. |
| 245..1364 | 0x8ee40 | [5 levels][28 = 7 groups × 4 variants] × 8 words (current level only); see below. |

Vehicle-type record fields:
- f0 goes to obj+0x3e.
- The hover-height field: values above 100 mean negative (`-(v-100)`, 0x45954). The game sets obj z = floor + v - 25.
- f2 goes to obj+0x68, f3 to obj+0x16 (512 or 640), f4 to obj+0x42.

Group record fields: **(hp, speed, accel, decel, f4, f5, w6, w7)**.
- hp goes to obj+0x46; weapon damage is subtracted from it.
- speed goes to obj+0x4e, plus `rand%8`.
- accel and decel are used by the speed controller at 0x1904c and 0x19089.
- f4 and f5 go to obj+0x5c and obj+0x5e (probably weapon type and fire rate).

The actor table is 0x8fc20, 50 entries of 124 bytes.

## Audio

### VOC files — converted to `out/audio/*.wav`

All 38 files are the same kind of file:
- "Creative Voice File", header size 0x1a, version 0x010A.
- One block of type 1 (sound data), codec 0 (8-bit unsigned PCM, mono), then a type-0 terminator.
- No other block types (repeat, silence, extended) appear.

Sample rates come from the time constant (`1000000/(256-tc)`):

| rate | files |
|---|---|
| 8000 Hz | AARGH1, AARGH2, HAHAHA, NITRO, TAXI4 |
| 10989 Hz | AARGH3, SHOCKER, TAXI1, TAXI3, TAXI8, UPYERS |
| 22222 Hz | FUSION, HYPNO, SHOTGUN, STAMP |
| 11111 Hz | all others |

Durations range from 0.10 s to 5.3 s (QTITLE).

### How sounds are played (HMI Sound Operating System, linked into SKIPIT)

- **`sound_init` 0x4a41c** reads `<normal_dir>\sound.dat`, a u16 HMI device ID. 0 means no sound. It then:
  - calls `sosTIMERInitSystem` and `sosDIGIDetectInit` (loads HMIDET.386);
  - calls `sosDIGIDetectFindHardware(id)` and `sosDIGIDetectGetSettings` (port, IRQ, DMA);
  - calls `sosDIGIInitSystem` and `sosDIGIInitDriver(id, hw, init@0x8c048)` (loads the driver from HMIDRV.386; the mixer runs at 11000 Hz, 0x2af8);
  - registers a timer event with `sosTIMERRegisterEvent`.
  - Failures are printed as "\nError : %s" using the HMI error strings at 0x837d0.
- **`sound_load_vocs` 0x4a63a** loads the 44 in-game effects listed in pointer table 0x8bf36:
  - It reads the 32-byte VOC header plus block header, refusing a file whose header byte 24 is '3' ("%s IS WEIRD!!!").
  - rate = `1000000/(256-tc)`; length = low 16 bits of the block size − 3.
  - The PCM goes into DOS memory (DPMI 0100h) because the DMA needs it there. Entries of 12 bytes (rate, len−30, ptr) are stored at 0xa9280.
  - A missing file leaves an empty entry. Files referenced but not shipped: 44mag, gateopen, hellofe, oof, scrape, taxd, thanks.
  - Index → file: 0 44mag, 1-3 aargh1-3, 4 canman, 5 clicker, 6 devastat, 7 firebelc, 8 flamthro, 9 gateopen, 10 spinner, 11 hahaha, 12 hellofe, 13 stamp, 14 hoodgun, 15 horn, 16 impact, 17 bayarm, 18 oof, 19 punisher, 20 ricochet, 21 scrape, 22 shocker, 23 taxd, 24-27 taxi1-4, 28 cardoor, 29 shotgun, 30 nitro, 31 fusion, 32 thanks, 33 ting, 34 upyers, 35 hoodgun, 36 explo1, 37 explo2, 38 eject3, 39 offgrid, 40 thrasher, 41 thrashit, 42 taxi8, 43 eng7.
- **`sound_play(idx)` 0x4a865** fills the SOS sample struct at 0x8bfea and calls `sosDIGIStartSample`. pitch = `rate*65536/11000`, volume 0x4000.
- **`sound_engine_loop` 0x4abc4** loops sample 43 (eng7) unless the command line contains `noengine`.
- **Long sounds** (qtitle with title.fli, hypno, explo1) are streamed by `voc_play_stream` 0x4b010 and `fli_play_with_voc`.
- **SOUND.DRV** is a Miles AIL "a32sbdg" 32-bit Sound Blaster driver. Nothing references it; it is a leftover.

**HMIDRV.386** is a driver library. Each entry has a name (`*.com`) and a u32 ID at name+0x20. IDs include:

| ID | card |
|---|---|
| 0xe000 | SB 8 mono |
| 0xe001 | SB 8 stereo |
| 0xe002 | Sound Master |
| 0xe003-6 | Pro Audio Spectrum |
| 0xe007-a | Adlib Gold |
| 0xe00b-e | Microsoft Sound System |
| 0xe015-e018 | SB16 (8M, 8S, 16M, 16S) |
| 0xe019-c | ESS |
| 0xe01d-20 | Soundscape |
| 0xe021-2 | RAP-10 |
| 0xe023-a | Gravis UltraSound / MAX |
| 0xe107 | internal speaker |

### Config files

| file | content here | reader | meaning |
|---|---|---|---|
| CDTYPE.DAT | `01 00` | `load_install_config` 0x10010 → 0x8e700 | Install type written by the CD's INSTALL.EXE. 1 = complete install (data on hard disk). 0 = basic install: the game runs from the CD by executing `system("D:")` and `system("cd D:\")` using CD.DAT, waits for the disc in `fopen_wait_cd`, and stops CD audio before loading. |
| CD.DAT | `D:\` CRLF | same → 0x8e660 | CD path, read up to the first space, CR or LF. |
| NORMAL.DAT | `c:\q ` | same → 0x8e6b0 | Hard-disk install dir. Used as `%s` in `%s\sound.dat`, `%s\input.dat`, `%s\save%d.gam` and `%s\wait.gif`. The game changes back to it on exit (0x107f0). |
| SOUND.DAT | `15 e0` = 0xe015 | `sound_init` | HMI digital device ID = SB16 8-bit mono. The CD copy has 0000 (no sound). Written by SETUP.EXE. |
| INPUT.DAT | `K\n` | `load_input_dat` 0x30420 | 2-byte tag then 20 bytes of calibration read into 0x8ec40. Tags: "TM" = ThrustMaster wheel, "J2" = 2-button joystick, "J3" = gamepad, anything else (e.g. "K") = keyboard. The calibration matches SETUP.EXE's prompts (centre/left/right/up/down or gas/brake, fire buttons). |
| CONFIG.DAT | `05` | none | Not read by SKIPIT or SETUP. INSTALL.EXE copies it to the hard disk in a basic install. |

Command-line switches (game_main 0x1015c):
- argv[1..2] = `sassy version` sets 0xa9150, which changes how `passenger_random_appearance` 0x44d40 picks portrait parts (an alternate "sassy" passenger look).
- The last argument `noengine` turns off the engine loop.

### CD audio (Redbook)

The .cue lists track 1 as MODE1 data (6:37) and tracks 2-12 as 11 AUDIO tracks:

| track | length |
|---|---|
| 2 | 2:38 |
| 3 | 3:40 |
| 4 | 2:58 |
| 5 | 3:13 |
| 6 | 3:27 |
| 7 | 2:48 |
| 8 | 3:49 |
| 9 | 5:27 |
| 10 | 4:18 |
| 11 | 4:59 |
| 12 | 4:51 |

The game plays them as music through MSCDEX:
- `mscdex_init` 0x4bd7c uses int 2Fh AX=1500h to get the number of drives and the first drive.
- `mscdex_request` 0x4c40c uses DPMI 0300h to simulate int 2Fh AX=1510h with a device-driver request header. Commands used: 84h PLAY AUDIO, 85h STOP, 88h RESUME, and 03h IOCTL input with sub-commands 06 (device status), 09 (media changed) and 0A (audio disc info).
- `cd_music_next_track` 0x4c02c is triggered by key flag 0x91486. The install notes say "C = change CD music track"; with a full install you can put in your own CD.
- The CD data track holds the same files as the install, plus INSTALL.EXE, README.TXT, DUKDOS/DUKDOSNA.EXE and BQUAR1DK/BQUAR2DK.AVI (intro and outro videos played by QVIDAUD.BAT / QVIDEO.BAT).

## Save games — SAVE0-4.GAM

- **Filename:** `make_save_filename` 0x46fa0 builds `<normal_dir>\save%d.gam`.
- **Shipped files:** 16-byte placeholders, `0NO GAME SAVED\r\n`.
- **Menu:** `save_load_menu` 0x46fc0. `read_save_descriptions` 0x476d8 reads byte 0 plus 40 bytes of description and maps characters outside 0x20..0x5A to spaces. `save_slot_first_byte` 0x478e8 treats '0' as empty ("SORRY THERE IS NO GAME SAVED HERE").
- **Save:** `save_game` 0x479b0 writes:
  - byte 0: '1' (0x31) for a valid save;
  - bytes 1..40: the description at 0x8e710, uppercase and space-padded;
  - bytes 41..7002: a raw memory dump driven by the table at 0x8afa0, made of `{u32 address, i16 size}` entries ending at size <= 0.
- **Pointers:** before writing, `save_swizzle_object_ptrs` 0x47ae4 replaces the first dword of each of the 50 actor records (0x8fc20, 124 bytes each) with an index into table 0x8b2e8, or −1 for NULL. `save_unswizzle_object_ptrs` 0x47b78 reverses this.
- **Load:** `load_game` 0x47a4c reads the 41-byte header and the same blocks, then calls 0x4672c to rebuild state.
- **Size:** a full save is **7003 bytes**.

Block list in file order. Offsets are file offsets; blocks of 2 bytes are int16.

| off | addr | size | meaning (where known) |
|---|---|---|---|
| 41 | 0x9391a | 2 | level (0..4) |
| 43 | 0x93920 | 2 | |
| 45 | 0x915b8 | 48 | Weapon slots, 6 categories × {item+1, ?, ammo, ?}. |
| 93 | 0x92588 | 40 | Repair-bay slots, 5 × {item+1, ?, current/capacity, ?} (armor current = 0x9259c). |
| 133 | 0x93480 | 12 | player position (x,y,z?) |
| 145 | 0x93474 | 12 | |
| 157.. | 0x932f4 ... 0x937e6 | 154 | Assorted int16/int32 state: timers, 0x9390a mission stage, 0x93902/0x938fc/0x93900/0x938f6 target rectangle, 0x9390e mission type, 0x938dc time limit, 0x88c4c passenger/mission active, 0x93508 current fare selector, 0x938d8 mission progress, 0x938ca, 0x938da, 0x938e2, ... |
| 311 | 0x8fc20 | 6200 | Actor table, 50 × 124 bytes. |
| 6511 | 0x930f8 | 40 | |
| 6551 | 0x93926 | 2 | cash |
| 6553 | 0x938e8 | 2 | fare meter |
| 6555 | 0x934f8 | 28 | |
| 6583 | 0x87156 | 2 | HUD label index |
| 6585 | 0x937c0 | 2 | |
| 6587 | 0x93140 | 128 | Current mission parameters (MISSIL record). |
| 6715.. | 0x937a6 ... 0xa915e | 32 | Includes the passenger portrait parts 0xa9152..0xa915e. |
| 6747 | 0x8ed50 | 240 | |
| 6987.. | 0x937a8, 0x864e0, 0x937ac (fares until mission), 0x938fa, 0x938f4, 0x8e9c8, 0x88c3c, 0x88a68 | 16 | |

`python3 -I tools/savegame.py out/le` prints the full block list (105 blocks) from the table at 0x8afa0.
`python3 -I tools/savegame.py out/le SAVEn.GAM` splits a real save into its blocks. No real saves were available; all five shipped files are empty placeholders.

## SETUP.EXE and INSTALL.EXE (strings level)

**SETUP.EXE** is a 16-bit Borland C++ 1991 program titled "QUARANTINE CONFIGURATION". It:
- shows the current sound card and controller;
- menu 1 picks the sound card from: PC speaker, Adlib Gold, Cardinal, Ensoniq Soundscape, ESS 488/688, GUS, GUS MAX, MSS, PAS+, PAS16, RAP-10, SB, SB Pro, SB ASP/16, AWE32, Sound Master II, Thunderboard. It writes the HMI ID to `sound.dat`.
- menu 2 picks the input device: keyboard, ThrustMaster wheel, 2-button joystick or gamepad. It runs a calibration ("TURN STEERING WHEEL TO LEFT...", "PRESS GAS PEDAL...") and writes `input.dat`.

**INSTALL.EXE** is on the CD and uses the PKWARE DCL.
- Basic install (1 MB) or complete install (15 MB).
- It writes CDTYPE/CD/NORMAL.DAT and Q.BAT/QVIDAUD.BAT/QVIDEO.BAT.
- In a basic install it copies only skipit, setup, dos4gw, config.dat, sound.dat, input.dat and save*.gam.

## UI strings — `out/text/strings.txt`

Strings are found from fixup targets in obj3 (exact starts). Watcom pads between literals with garbage bytes, so a naive `strings` scan gives wrong leading characters.

Groups:

| group | address range / location |
|---|---|
| Weapon-bay descriptions (`#` = newline) | 0x8016c.. |
| Repair-bay descriptions | 0x810b0.. |
| Exit-bay password prompts and the 5 passwords | 0x81604.. |
| HUD labels and in-game messages | 0x828e8.. ("MISSION COMMENCING", "TIME UP...MISSION FAILURE", "ENEMIES LEFT =...", "BOSS STRENGTH=...%", "KILLING IS NOT NICE", "TOILETS LEFT =...") |
| Welcome, pause and game-over texts | 0x82bf4.. |
| Save/load screen | 0x82fe2.. ("FILE SAVE UNSUCCESSFUL...TRY DOOM!!") |
| Copy-protection prompt | 0x83165 |
| Map screen | 0x83570.. (bay names, PICKUP ZONE 1-5, district names, "PARCEL DELIVERY.", "RELATIVE DISTANCE: %d.%d") |
| Intro story scroller (2022-2047 AD backstory of Kemo City / Omnicorp / Hydergine 344) | 0x8b540 |
| Ending text ("DRAKE EDGEWATER ... THE CAB DRIVER") | 0x8bd35 |
| HMI error strings | |
| Filenames | |
| Debug strings | "MAKEBSP: Should not be here", "VERTS: %d WALLS: %d ..." |
