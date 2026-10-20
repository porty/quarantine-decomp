# Quarantine (1994) – world / level data

Tools: `tools/qmap.py` (parsers), `tools/map2png.py` (renderer and JSON dump).
Run `python3 -I tools/map2png.py extracted/Q out/maps`. It writes these files to `out/maps/`:

| file | content |
|---|---|
| `<city>_textured.png` | Top-down view of the real level geometry at 32 px per map cell (1 px = 16 world units). Floor polygons use the city's floor tiles with rotation and scale applied. Each wall segment uses the mean colour of its wall texture. Objects show as dots. Geometry above ground is brightened. |
| `<city>_logic.png` | Schematic at 24 px per cell. Colour = COLLDAT road type: grey = road, olive = junction or corner, purple = type 12 open paved area, blue = type 14, dark = no road. White lines show the traffic connectivity. A green square in the top-left corner means TRIGDAT bit 0; a blue square in the top-right means bit 1. The number on a cell is its tag: red = actor spawner, yellow = gate, green = fare spot. A dark-red grid line is drawn every 8 cells. |
| `<city>_blocks.png` | Atlas of the 128 block definitions (variant 0) at 128 px per block, labelled with map id and BLK index. |
| `<city>.json` | All decoded structures (see the end of this file). |
| `kemomap.png`, `kemomap_districts.png` | The 640x400 overview map. The second file also shows each district's map rectangle. |

The map was checked visually: roads join up across cells, and the road network drawn from COLLDAT matches the road geometry.

## City / level index

`0x93918` holds the current city as 16.16 fixed point. Its integer part (the word at `0x9391a`) indexes every per-level table and fills the `%d` in the per-level `.dat` names.

| idx | name | map size (w x h) | wall sets | floor img | notes |
|---|---|---|---|---|---|
| 0 | CITY | 73x63 | WALL1-15, OBJECTS | FLOOR.IMG | |
| 1 | KCITY | 199x63 | KWALL1-15, KOBJECTS | KFLOOR.IMG | multi-storey |
| 2 | PCITY | 100x100 | PWALL1-6, POBJECT1-9 (+9 again) | PFLOOR.IMG | park; objects choose their page |
| 3 | JCITY | 100x77 | JWALL1-15, JOBJECTS | JFLOOR.IMG | |
| 4 | WCITY | 197x58 | WWALL1-15, WOBJECTS | WFLOOR.IMG | |
| 5 | SCITY | 120x46 | SWALL1-15, SOBJECTS | SFLOOR.IMG | underground tunnels between districts. You enter from district c at cell `0x86d78[c]`: (3,1) (58,7) (85,4) (90,2) (118,3). `enter_scity` = `0x2c750`, `leave_scity` = `0x2c854`. |

Filename tables in the data object:

- `0x866b0`: `.map` names.
- `0x8adac`: `.blk` names.
- `0x8adc4`: `.bsp` names.
- `0x864e8`: 6 x 16 sprite-set names (sets 0-14 = wall textures, set 15 = objects).
- `0x86668` / `0x86680`: floor `.img` names.
- `0x86698`: sky `.img` names.

### Level load sequence (`load_level` 0x2b69c)

1. `load_city_spritesets_and_dats` (0x2bd40) loads, in order:
   - the 16 sprite sets, into the pointer array at `0x8f598`;
   - `floor%d.dat`;
   - `texture%d.dat`, then builds the animated-texture table;
   - `sub_36060`;
   - `anim%d.dat` (0x35ed0);
   - `obj%d.dat` (0x2bc70);
   - `data%d.dat` (0x33ee0);
   - `sub_3b970`.
2. `load_city_map` (0x2c0f8) reads the `.MAP`.
3. `load_city_blk_build_bsp` (0x4289c) reads the `.BLK`, builds a BSP tree per block, and **writes** the `.BSP` file.
4. The floor `.IMG` is loaded, and `cut_floor_tiles` (0x33ce0) cuts it into tiles at `0x933e8`.
5. `build_shade_tables` (0x2b854) builds the depth-shade tables from the palette and the DATA fog colour.
6. `load_colldat_trigdat` (0x2c5f8) is called separately.

Fixed-point note: the game stores most globals as 16.16 values, so `mov X,%eax; sar $16` reads the word at X+2.

## .MAP (`load_city_map` 0x2c0f8)

```
u16 width            -> 0x937bc (read as 0x937ba >> 16)
u16 height           -> 0x937c6
u16 cell[width*height]  row major, index = y*width + x   (buffer 0x932f8)
```

Each cell is 512x512 world units, so the cell for a position is `(wx>>9, wy>>9)` (`map_lookup_cell` 0x26744, `map_cell_ptr` 0x44b20).

Cell word layout:

| bits | meaning |
|---|---|
| 0-6 | **block id** (0..127). Id 0 = empty or void. Id *n* uses BLK record *n-1*: the pointer table `0x8aba8[n]` = `0xa7270 + 40*(n-1)`. |
| 7 | Runtime flag, always 0 in the files. `map_cell_set_flag80` 0x44b4c sets it once a tag spawner has fired; gate scripts also test it. |
| 8-9 | **style variant** 0..3. Selects which of the block's 4 texture lists is used (`render_block` 0x4043c, `collide_sweep_block_walls` 0x435c4). |
| 10-15 | **tag** 0..63, described below. |

The game can also write block ids 0x7e/0x7f into rectangles at run time (0x46588 / 0x4672c; 0x7e in WCITY), for example to block off areas.

Tags (`cell >> 10`):

- **1..55 – actor spawners.** `map_tag_spawn_actor` (0x253e8) runs when a cell near the player is checked. If the tag is non-zero and bit 7 is clear, it takes a free actor slot and calls the init function from the 12-byte table at `0x85d64 + tag*12` (`qmap.SPAWN_TABLE`: function, u16 variant). It then sets bit 7.
- **56..59 – gate / door keys.** Gate id = tag-56. They are used by the geometry-animation handler `blockanim_gate_by_tag` (0x3f7e8): a wall rises when the gate condition for the current city is met.
- **60..63 – fare / passenger locations.** `map_scan_fare_tags` (0x52fec) scans the map round-robin for cells with tag >= 60. It returns a record at `0xa9c28` with type = tag-55 (5..8), city, world x/y (cell*512 plus a district offset), and a random 1..19. Tag 60 is by far the most common.

## .BLK (`load_city_blk_build_bsp` 0x4289c)

The .BLK holds the library of 128 "blocks". Each block is the full 3D geometry of one 512x512 map cell: floor and roof polygons, walls, and decorative objects. Coordinates are local to the block (0..512).

```
u16 version  (must be 1)
u16 nblocks  (always 128)
nblocks x { u16 nFloors; u16 nWalls; u16 nStyleField; u16 nObjects }   (header table)
then, for each block in order:
    nFloors  x FLOOR  (18 bytes)
    nWalls   x WALL   (18 bytes)
    4 tables x (nStyleField/4) x STYLE (2 bytes)   -- only table 0 is kept, 3 are fseek'd over
    nObjects x OBJECT (12 bytes)
```

`nStyleField` = 16 x the number of styles per variant. Table 0 holds 4 variants back to back, each `nStyleField/16` entries long. After loading, the game stores `nStyleField>>4` in block+0x20. Tables 1-3 look like leftover editor data and the game never uses them; the JSON includes them as `unused_style_tables`. In every variant, the style list holds floors first (style i = floor i), then walls in order: one style per wall, or one per segment for walls with per-segment styles. `qmap.parse_blk` checks this count against every block in all 6 files.

Runtime block record (40 bytes at `0xa7270 + 40*i`):

| offset | field |
|---|---|
| +0 | s16 nWalls |
| +4 | walls ptr (20-byte records) |
| +8 | u16 wallStyleIdx[] |
| +0xc | s16 nFloors |
| +0x10 | floors ptr |
| +0x14 | s16 nObjects |
| +0x18 | objects ptr |
| +0x1c | BSP root |
| +0x20 | styles per variant |
| +0x24 | styles ptr |

### FLOOR (18 bytes)

| off | type | meaning |
|---|---|---|
| 0 | s8 | texture scale: the texture shift is 9 + n, so 0 means one 64-texel tile per 64 world units and 1 means per 128 (`floor_texture_mapper` 0x44184, last argument) |
| 1 | u8 | floor tile (copy of style byte 1) |
| 2 | u8 | texture rotation 0..3 (`&3`, switch through the jump table at 0x44174) |
| 3 | s8 | height: **z = h*4 + 20**. Ground is z = 20 and z decreases upwards, so -16 gives z = -44, one storey up. |
| 4 | u8 | vertex count (always 4) |
| 5 | u8 | 0 |
| 6.. | 4 x {s8 x, s8 y, u8 flag(=1)} | vertices in units of 32 world units (0..16 spans the block) |

The renderer only uses byte 1 of the floor's style (the tile). That byte indexes `0x9393e` (FLOOR%d.DAT flags) and the texture at `0x933e8 + tile*4096`. Tiles come from the `<x>FLOOR.IMG` 320x200 picture as a 5x3 grid of 64x64 tiles, numbered row-major. Byte 0 of a floor style (e.g. 0x06, 0x08) is not used by the renderer.

### WALL (18 bytes in the file; 20 in memory, where file byte 0 goes to +0 and file bytes 1..17 go to +3..+19)

| file off | type | meaning |
|---|---|---|
| 0 | u8 | segment count `len` |
| 1 | u8 | copy of len. In memory, +2..3 is overwritten after load with the wall angle `atan(dx,-dy)` (sub_30980). |
| 2 | s16 | dx – per-segment step (usually ±64 or 0) |
| 4 | s16 | dy |
| 6 | s16 | height |
| 8 | s16 | x of the start point |
| 10 | s16 | y of the start point |
| 12 | s16 | z of the wall bottom (20 = ground); top = z - height |
| 14 | s16 | **<0**: per-segment styles; the value is -(style index of the first segment). **>=0**: one style for the whole wall; the value is the default texture set (editor info). |
| 16 | s16 | default sprite (editor info) |

The wall runs from (x,y) to (x+dx*len, y+dy*len). Segment k uses style `styles[variant][wallStyleIdx + k]`. MAKEBSP computes the normal as (dy,-dx) normalised and scaled by 256.

### STYLE (2 bytes)

`u8 set, u8 sprite`.

- **Walls:** set 0..14 is the city's WALLn.SPR (12 sprites of 64x64, format `u8 n; n widths; n heights; raw pixels`) and sprite is 0..11. Sets of 16 or more print "Set %d Sprite %d".
- **Animated textures:** if `texture%d.dat` marks a (set,sprite) as animated (bit 2), the loader replaces the set byte with `0xff - k`, where k is the index of that pair in the animation list `0x995a8`.
- **Floors:** byte 1 is the floor tile.

### OBJECT (12 bytes)

| off | type | meaning |
|---|---|---|
| 0 | s16 | x |
| 2 | s16 | y |
| 4 | s16 | z (20 = ground) |
| 6 | s16 | sprite page. Only PCITY uses it: set = `0x8f5b0[page]`, i.e. POBJECT1..9. Other cities always use set 15 (`0x8f5d4`). |
| 8 | u8 | sprite index in the object sheet |
| 9 | u8 | 0 |
| 10 | s16 | size / scale passed to the sprite drawer `sub_42730` |

At load time each object becomes a 16-byte node `{rec*, x, y, z-1, next}`, and `bsp_insert_objects` (0x3f1f0) drops it into a BSP leaf.

### BSP

MAKEBSP is at `makebsp` 0x3f2b0, and the node layout is 36 bytes:

| offset | field |
|---|---|
| +0 | type: 0 = wall, 1 = leaf/objects, 2 = floor |
| +4 | source record (wall/floor) or object list |
| +8 | floor style ptr |
| +0xc / +0x10 | nx, ny |
| +0x14 | x |
| +0x18 | y or floor z |
| +0x1c | back |
| +0x20 | front |

How the tree is built:

- The polygon list starts at the last polygon: floors in reverse order, then walls in reverse order.
- The splitter is the first polygon that splits no other polygon (`seg_intersect_test` 0x3f074). If none exists, the list becomes a leaf and the game prints "I'm truncating this object".
- Walls are classified against a wall splitter by the side of their endpoints. Floors against a floor splitter go by height, using a ±0.1 tolerance.
- The renderer `render_block_bsp` (0x4012c) walks the tree back to front from the camera.

## .BSP – not an input

`bsp_log_open` (0x3ef9c) opens the file with mode `"wb"`. During MAKEBSP the game writes a construction trace (`fputc` = sub_54beb). For each node it writes:

```
u8   index of the chosen splitter in the current list
     (or the list length when the node had to be truncated – then nothing else follows)
wall splitter : 4 x s32 BIG-endian  x, y, nx*256, ny*256       (bsp_log_put_be32 0x3f008)
floor splitter: 1 x s32 BIG-endian  z
then one s8 per other polygon in list order: +1 front / -1 back  (lists are re-linked by prepending)
recursion: back subtree, then front subtree; empty lists produce nothing
```

`qmap.parse_bsp_log` replays this trace against the BLK file. KCITY, PCITY and SCITY match byte for byte. The shipped CITY.BSP stops matching at block 55, JCITY.BSP at block 126, and WCITY.BSP has 356 leftover bytes. So the shipped .BSP files are stale debug output from older BLK versions, and the game regenerates them on every level load. (On a read-only CD the `fopen` would fail.)

## COLLDAT.DAT / TRIGDAT.DAT (`load_colldat_trigdat` 0x2c5f8, parser `parse_csv_numbers` 0x2c6a8)

Both are text files. Each `,` is followed by a decimal number, and `:` ends the file. All numbers are concatenated; city c uses entries `[c*128 .. c*128+127]`, indexed by **map block id**. The files have 5 sections only, so SCITY reads uninitialised stack. COLLDAT fills `0x931c0[128]` and TRIGDAT fills `0x8e8b0[128]`.

**COLLDAT – road type per block.** This is the traffic and AI road topology, not wall collision (walls collide through their own geometry in `collide_sweep_block_walls` 0x435c4).

| value | meaning |
|---|---|
| 1 | straight road N-S |
| 2 | straight road E-W |
| 3 | 4-way junction |
| 4 / 5 / 6 / 7 | corner E+S / W+S / E+N / W+N |
| 8 / 9 / 10 / 11 | T-junction W-N-S / E-W-N / E-N-S / E-W-S |
| 12 | open paved area (plazas, car parks) |
| 13 | no road (buildings) |
| 14, 17 | other drivable areas |
| 15, 16 | not drivable |

`road_type_is_drivable` (0x268d0) returns 0 for types 0, 13, 15 and 16. The junction table at `0x88cd6` (types 3..11, 4 headings x 2 s16) gives the turn options per entry heading; going straight is implicit when that side is open. It is used by `traffic_junction_turn` 0x165ec / 0x16678. Heading convention: 0 = +y, 90 = +x, 180 = -y, 270 = -x. This was confirmed by checking the junction table against the floor geometry of blocks 1..23.

**TRIGDAT – ambient spawn class per block (bit mask).**

- Bit 1 (values 2, 3): a random spawn position in such a block can spawn a traffic actor (0x258d1).
- Bit 0 (values 1, 3): spawns the other ambient actor type (0x17113).

Straight roads are 3, junctions 1, and side streets 2.

## Per-level text .dat files

All are loaded by `load_city_spritesets_and_dats`; `%d` is the city index.

- **`texture%d.dat`** (0x2be10): 15 lines of 12 hex digits plus CRLF (14-byte stride), read into `0x8f5f8[set*14 + sprite]`. They hold the flags of each wall sprite: bit 0 transparent, bit 1 double-sided, bit 2 animated, bit 3 non-solid. The legend text after the table is ignored.
- **`floor%d.dat`** (0x2bd9e): 15 digits, one per floor tile, read into `0x9393e`. Bit 0 = flowing X and bit 1 = flowing Y (scrolling water / lava). The floor drawer adds the animation counter `0x937b4` to u or v.
- **`anim%d.dat`** (`load_anim_dat` 0x35ed0): up to 30 lines of the form `sDD:SS,FF:SS,FF:...`.
  - DD = frame delay, stored at `0x995e4[i]`.
  - Then 10 frames of (set, sprite), stored at `0x99350[i*20]`.
  - A set of 99 ends the frame list.
  - These are the animated wall textures.
- **`obj%d.dat`** (`load_obj_dat` 0x2bc70): one line of digits per object sprite page, read into `0x8f000` with line pointers at `0x8f120`. It stops at `EOF` (a line starting with 'O' or 'E'). Each digit is the collision behaviour of that object sprite: 0 none, 1 weak jump, 2 jump, 3 big jump, 4 subtle slide, 5 slide, 6 big slide, 7 stop no bounce, 8 stop & bounce, 9 tree. PCITY has 9 pages.
- **`data%d.dat`** (`load_data_dat` 0x33ee0): `:r:g:b Depth Shade RGB` (floats x 63 give the VGA fog colour at `0x93951/52/55`, used by the shade tables) and `:r:g:b Poly man RGB` (the nearest palette index goes to `0x93950`).

## Geometry animation (moving walls)

`init_animated_blocks` (0x45340) copies the per-city list at `0x8ae20[city]` (entries of s16 BLK index, u8 script) into the byte table `0x8a4ec[city*128 + map_id]`. These blocks are listed in `qmap.ANIMATED_BLOCKS`; for example, CITY BLK 23/24 use script 4.

Script k is a byte list at `0x8a940[k]` with one command per wall. Commands index the handler table `0x8a990`. Handlers move the wall z (+0xe) up or down by 4 or 6 per tick, using a phase counter `0xa1570[block]`. Handler 4 = `blockanim_gate_by_tag` (0x3f7e8) uses map tags 56..63.

## KEMOMAP1-4.ZZZ – overview map picture

`load_zzz` (0x44a30) reads each file as:

```
768 bytes VGA palette (6-bit)
LZSS stream (lzss_decompress 0x44a90: flag byte MSB first, 1 = match {b0,b1}: dist = ((b0|(b1&7)<<8)-1 & 0x7ff)+1, len = (b1>>3)+3)
  -> 64000 bytes = 320x200 linear
```

`overview_map_screen` (0x50260) copies the four pictures into the four quadrants of a 640x400 Mode-X screen: 1 = top-left (0xa0000), 2 = top-right (+80), 3 = bottom-left (0xa7d00), 4 = bottom-right (sub_34da8/db0/db8/dc0). The district outlines are part of the art.

On this map the player icon is drawn at `world/256 + 0x8c710[city]`, so 2 px = 1 map cell. District origins: CITY (253,85), K (98,205), P (396,30), J (57,90), W (96,282). The current district is highlighted by recolouring the palette range `0x8c730[city]` (CITY 230-236, K 224-230, P 236-242, J 242-248, W 248-254). The same district offsets turn fare-scan coordinates (0x52fec) into global positions.

## Other files

| file | content |
|---|---|
| `CONFIG.DAT` (1 byte) | config value |
| `INPUT.DAT` (`K\n`) | input device letter, read as `%s\input.dat` |
| `SOUND.DAT` (2 bytes) | sound settings, read as `%s\sound.dat` |
| `CD.DAT` | CD drive path (`D:\`) |
| `NORMAL.DAT` | install path (`c:\q `) |
| `CDTYPE.DAT` | u16 |

All of these are configuration, not level data.

`BAY%d.DAT` (`bay%d.dat`, 0x4f656 / 0x51a0c) holds the repair / weapon bay screens and is not part of the city geometry. Its records look like 40-byte entries: u32 id, u32 count, then (x,y)-like fields.

## Renaming list

`tools/names_map.txt`. The annotated listing with these names is `out/obj1_annot_map.asm`.

| addr | name |
|---|---|
| 0x2b69c | load_level |
| 0x2bd40 | load_city_spritesets_and_dats |
| 0x2bc70 | load_obj_dat |
| 0x2c0f8 | load_city_map |
| 0x4289c | load_city_blk_build_bsp |
| 0x3f2b0 | makebsp |
| 0x3f1f0 | bsp_insert_objects |
| 0x3f10c | bsp_debug_print |
| 0x3ef9c | bsp_log_open |
| 0x3f008 | bsp_log_put_be32 |
| 0x3f064 | bsp_log_close |
| 0x3f074 | seg_intersect_test |
| 0x42860 | arena_alloc |
| 0x2c5f8 | load_colldat_trigdat |
| 0x2c6a8 | parse_csv_numbers |
| 0x33ee0 | load_data_dat |
| 0x35ed0 | load_anim_dat |
| 0x33ce0 | cut_floor_tiles |
| 0x2b854 | build_shade_tables |
| 0x2b81c | load_floor_img |
| 0x40e0c | render_view_cells |
| 0x4043c | render_block |
| 0x4012c | render_block_bsp |
| 0x3ff70 | render_bsp_objects |
| 0x417b0 | draw_floor_poly |
| 0x44184 | floor_texture_mapper |
| 0x44b20 | map_cell_ptr |
| 0x44b4c | map_cell_set_flag80 |
| 0x44b54 | map_cell_clear_flag80 |
| 0x26744 | map_lookup_cell |
| 0x266e0 | map_lookup_actor_cell |
| 0x268d0 | road_type_is_drivable |
| 0x253e8 | map_tag_spawn_actor |
| 0x52fec | map_scan_fare_tags |
| 0x2c750 | enter_scity |
| 0x2c854 | leave_scity |
| 0x45340 | init_animated_blocks |
| 0x3f7e8 | blockanim_gate_by_tag |
| 0x165ec | traffic_junction_turn |
| 0x16678 | traffic_junction_turn2 |
| 0x44a30 | load_zzz |
| 0x44a90 | lzss_decompress |
| 0x50260 | overview_map_screen |
| 0x435c4 | collide_sweep_block_walls |

## Minimap

No routine was found that draws the .MAP grid as a minimap raster. The in-game "map" is the KEMOMAP overview screen (0x50260) with icons from `mapicons.spr`. Inside the same function, 0x50985..0x50ab8 pick a target from the fare scan (0x52fec) that is between 7 and 50 cells away. The HUD radar sprite `radar2.spr` is loaded at 0x2c3d1; its draw routine was not traced (that belongs to the HUD analysis).

## JSON layout (`out/maps/<city>.json`)

| key | content |
|---|---|
| `map` | width, height, raw `rows`, `block_ids`, `variants`, `tags[]` (x, y, tag, kind, actor_init / fare_type / gate_id) |
| `road_types` | the COLLDAT row |
| `spawn_classes` | the TRIGDAT row |
| `bsp_log` | result of the replay check |
| `dat` | texture_flags, floor_flags, object_behaviour_pages, texture_anims, depth_shade |
| `blocks[]` | everything parsed from each BLK record plus `road_type`, `road_type_name`, `spawn_class`, `geometry_anim_script` |
