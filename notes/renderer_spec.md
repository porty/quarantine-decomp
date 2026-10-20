# Quarantine renderer: implementation spec

Derived from SKIPIT.EXE disassembly (code object at 0x10000, data object at 0x80000). Each claim gives an
address. **GUESS** marks anything that was not verified instruction by instruction. Pseudocode is C-like:
`>>` on signed values is an arithmetic shift (floor), `/` is C division (truncates toward 0), and `s16()` means
a value is stored as or truncated to 16 bits.

Read this with `notes/engine.md` §6 and `notes/maps.md`. Where those notes disagree with this spec, this spec
is the corrected version. The corrections are listed at the end.

---------------------------------------------------------------------------------------------------
## 1. Camera

### 1.1 Globals

| addr | type | meaning |
|---|---|---|
| 0x93480 `cam_pos.x` | s32 | camera / player x in world units (512 per map cell) |
| 0x93484 `cam_pos.y` | s32 | camera y |
| 0x93488 `cam_pos.z` | s32 | camera (eye) z. **Up is negative z.** |
| 0x93474/78/7c `view_cam_pos` | s32 x3 | per-frame copy of cam_pos made by `render_view_cells` 40e0c |
| 0x932f4 | s32 | player **x**·8 (sub-unit position). Note the order: x is at f4 and y at f0 |
| 0x932f0 | s32 | player **y**·8 |
| 0x8ec90 (word) | s16 | car heading, 1/16 degree (0..0x167f) |
| 0x9387c `view_heading` (word) | s16 | heading used for rendering = car heading + look offset |
| 0x8ed28 | s32 | cos(view_heading), 1.11 fixed point (0x800 = 1.0) |
| 0x8ed2c | s32 | −sin(view_heading), 1.11 |

- `player_drive_physics` 1ad98 at 1b2ef..1b331: `x8 += vx; y8 += vy; cam_pos.x = x8>>3; cam_pos.y = y8>>3`.
- Velocity is computed at 1b28d..1b2da:
  - `vy = (cos·speed/fps)>>7`
  - `vx = (sin·speed/fps)>>7`, computed as `-((−sin)·speed/fps)>>7`.
- `player_update_view_heading` 1b340:
  - `view_heading = wrap(word[0x8ec90] + (s32[0x9340c]>>2) + 16·word[0x93930])`, where 0x9340c is the look offset and 0x93930 a spin/extra term.
  - The wrap rule is: if the result > 0x1670, subtract 0x1680; if it is < 0, add 0x1680.
  - It then calls `set_view_angle(view_heading)` 30bd8, which sets 0x8ed28 = cos and 0x8ed2c = −sin.
- `sincos16(a, &s, &c)` 30ae4 reduces `a` mod 0x1680 into [0,0x1680). It reads the 1441-entry quarter-wave table at 0x871a8 (`sin` for 0..0x5a0 in 1/16 degree; table[0] = 0, table[0x5a0] = 0x800) and applies the quadrant signs.

### 1.2 Heading convention

Angle 0 faces +y and angle 90° (0x5a0) faces +x. Forward = (sin h, cos h): the physics moves x by sin and y by cos. This matches maps.md's road-heading convention (0 = +y, 90 = +x).

### 1.3 Eye height

`player_block_triggers` 316c0 (3188b..31b01):
- It probes the floor height (`sub_41484`) at the car centre and at 4 points 100 units away. The probe radius is `(sin·100)>>11`, written in the code as `((s·25)<<2)>>11`, at heading offsets −25°, +25°, +155° and +205° (−0x190, +0x190, +0x9b0, +0xcd0).
- It stores `min(probe) − 20` in word 0x93928. That is the highest surface minus 20.
- When the camera is at or below that target, `cam_pos.z = target`. Otherwise it falls by `s32[0x937ec]>>22` per tick until it reaches it.

So the eye is **20 units above the surface**: on the ground (z = 20) the camera is at **z = 0**, and on a −16 floor (z = −44) it is at −64. `player_bump_update` 31eac then adds a bump offset from table 0x88b8e. Special lifts in JCITY/PCITY raise z to −92/−200 (31809..3187d).

### 1.4 World -> view transform (exact)

`xform_points_to_view(n, pts, out, centre, offset)` 30cc8. `pts` are s32 (x,y) pairs. `out` receives s16 (vx, vz) pairs. render_view_cells always passes centre = view_cam_pos and offset = cam_pos, which are equal at that point.

```
C = s32[0x8ed28];  S = sin(view_heading) = -s32[0x8ed2c]
dx = px - camx;    dy = py - camy
vx = -((dx*C - dy*S) >> 11)        // computed as (cx - ((dx*C + dy*(-S))>>11)) - cx
vz =  (dy*C + dx*S) >> 11          // depth along the heading
```

- **vz is depth** (forward = (S, C)).
- **vx is the lateral coordinate**, with right vector R = (−C, +S). Positive vx is drawn to the **right** of the screen centre (§1.5).
- Check, facing +y (h = 0): a point with dx > 0 (east, which is screen-right on a y-down top-down map) gets vx < 0 and appears on the left. Facing south on a north-up/y-down map, east is on your left, so **the 3D view is not mirrored** relative to the top-down map image with y increasing downward.
- Facing +x (h = 90°): R = (0, +1), so south (+y) is on the right.

**Block vertices use grid tables instead.** `build_rot_grid_tables` 30e90 runs once per frame; it recomputes only when (cos, −sin) changed. The tables hold s16 pairs for k = 0..16, where k is in units of 32 world units:

```
tabY[k] @0x8eca0 = ( (k*S)>>6 ,  (k*C)>>6 )     // offset of local +y by 32k
tabX[k] @0x8ece4 = ( (-k*C)>>6 , (k*S)>>6 )     // offset of local +x by 32k
```

Note (k·C)>>6 = 32k·C/2048.

**Cell origin in view space.** For the cell at camera-cell + (dx, dy), computed in 40f8d..40ff9:

```
// camera-cell origin (cx0 = camx & ~511, cy0 = camy & ~511) through xform_points_to_view:
O  = xform((cx0, cy0))                       // s16 (O.x, O.z)
// rotate_vec_by_view 30fb0 on the cell offset (16-bit arithmetic, result truncated to s16):
R.x = dx*tabX[16].x + dy*tabY[16].x          // = dx*((-C)>>2) + dy*(S>>2)
R.z = dx*tabX[16].y + dy*tabY[16].y          // = dx*(S>>2)   + dy*(C>>2)
V0  = (s16(R.x + O.x), s16(R.z + O.z))       // view position of the cell's (0,0) corner
```

`xform_block_verts(n, pts, out, off)` 30f38 transforms local points (s32 x, y in 0..512). The draw-list entry stores `off = (−V0.x, −V0.z)` (§3.4).

```
i = x>>5; j = y>>5;                          // must be 0..16 (tables have 17 entries)
vx = s16(tabX[i].x + tabY[j].x - off.x)      // = tabX[i].x + tabY[j].x + V0.x
vz = s16(tabX[i].y + tabY[j].y - off.y)
```

A port should reproduce this rounding to be pixel exact: each table entry is floored by itself, and V0 is built as above. Block geometry coordinates that are not multiples of 32 are silently snapped down by `>>5`.

### 1.5 Projection

`project_points_h(pts, h, out, n, cam)` 30dc8 and `project_points_y` 30e3c (y only):

```
z  = max(vz, 12)                       // signed 16-bit compare against 12
sx = (vx << 8) / z + 160               // C division, truncates toward 0
sy = ((h - cam.z) << 8) / z + 100
```

- The focal length is 256 for both axes, and the projection centre is always (160, 100). See §9 for the viewport.
- Larger z is lower in the world, so it gives a larger sy (lower on screen).
- The horizon (z → ∞) is row 100 whatever the camera height.

---------------------------------------------------------------------------------------------------
## 2. Visible cells (`render_view_cells` 40e0c)

### 2.1 Cell list

The list is 49 entries of `{s16 dx, s16 dy}` at **0x8a9ba**. The word at 0x8a9b8 is a separate counter, the block-animation frame divider: it is decremented each frame and reloaded from 0x8f792. Order, read in rows of 12:

```
(-3,-3) ( 3,-3) ( 3, 3) (-3, 3) (-2,-3) ( 2,-3) ( 3,-2) ( 3, 2) ( 2, 3) (-2, 3) (-3, 2) (-3,-2)
(-1,-3) ( 1,-3) ( 3,-1) ( 3, 1) ( 1, 3) (-1, 3) (-3, 1) (-3,-1) ( 0,-3) ( 3, 0) ( 0, 3) (-3, 0)
(-2,-2) ( 2,-2) ( 2, 2) (-2, 2) (-1,-2) ( 1,-2) ( 2,-1) ( 2, 1) ( 1, 2) (-1, 2) (-2, 1) (-2,-1)
( 0,-2) ( 2, 0) ( 0, 2) (-2, 0) (-1,-1) ( 1,-1) ( 1, 1) (-1, 1) ( 0,-1) ( 1, 0) ( 0, 1) (-1, 0)
( 0, 0)
```

The order is fixed and does not depend on heading. It is Chebyshev ring 3, then 2, then 1, then 0. Inside each ring it runs corners first, then ±2 or ±1 off-axis, then on-axis. Cells are drawn in this order with no sorting. The painter's order between cells is only "outer ring before inner ring", so a port must keep this exact order to reproduce the original overdraw.

### 2.2 Per-cell processing (loop 40ea3..410fb)

```
mapW   = word[0x937bc]
camcell= (u16*)map + (camx>>9) + mapW*(camy>>9)         // no bounds check
cx0 = (camx>>9)<<9;  cy0 = (camy>>9)<<9
draw_count = 0                                          // 0xa1660
ncells     = 0                                          // word 0xa1668
for i in 0..48:
    (dx,dy) = list[i]
    cell = (s16) camcell[dx + mapW*dy]
    id   = cell & 0x7f
    if block_ptr_table[id] == 0: continue               // 0x8aba8; entry 0 is NULL
    x0 = cx0 + dx*512;  y0 = cy0 + dy*512
    c  = xform((x0+256, y0+256))                        // cell centre, s16
    zc = c.z + 0x101
    // V0 computed as in §1.4. cam_pos.x/y are overwritten with -V0 here and restored after the cell.
    if zc <= 0: reject
    a  = abs(c.x) - 256;  if a < 0: a = 0
    if (a<<8)/zc >= 160: reject                         // 90° horizontal FOV with a 256 margin
    render_block(cell, -V0.x, -V0.z, &camcell[...],
                 camLX = (view_cam.x & 511) - dx*512,   // camera in this cell's local coordinates
                 camLY = (view_cam.y & 511) - dy*512,
                 camz  = view_cam.z, id)
    if animtab[zone*128 + id] (0x8a4ec): word[0x9e590 + 2*id] = cell
    word[0xa15fc + 2*ncells++] = draw_count             // draw-list index after each accepted cell
```

After the loop, `render_draw_list` 40964 runs. Before it, every `word[0x8f792]` frames, `block_animate` 3fdb4 runs for all 128 ids that have an animation script.

### 2.3 Local to world coordinates and variants

- Block-local coordinates are **world = cell·512 + local**. The block is never rotated or mirrored: `xform_block_verts` feeds local x>>5 and y>>5 straight into the grid tables, and the camera is passed in cell-local coordinates.
- **Cell bits 8-9 select a texture list only** (maps.md is correct; the "rotation variants" wording in engine.md is wrong):
  - `render_block` 4043c computes `styles = block+0x24 → ptr + 2*variant*word[block+0x20]` for walls (40480..404a3).
  - `render_block_bsp` computes `style = node.floorStylePtr + 2*variant*word[block+0x20]` for floors (40373..403b7) and uses byte +1 (the tile).
- **Quirk (floors only):** the floor variant comes from word 0xa1666, the "current cell word". `render_block` updates it only if `word[0x9e590+2*id] == 0`. For a block id with a geometry-animation script, the first cell drawn in a frame sets 0x9e590[id] (410c6). A second cell with the same animated block id in the same frame therefore draws its floors with the variant of whichever cell last set 0xa1666. 0x9e590 is cleared at the start of `render_draw_list` (40996..409ac) and by `block_animate`. A port can ignore this unless it wants bug-compatibility.

---------------------------------------------------------------------------------------------------
## 3. BSP: build and traversal

### 3.1 Node layout (36 bytes, arena at [0x9df40])

| off | field |
|---|---|
| +0 | u8 type: 0 = wall, 1 = leaf, 2 = floor |
| +4 | wall: wall record (20-byte) ptr; floor: floor record (18-byte) ptr; leaf: static object list |
| +8 | floor: style ptr into variant-0 styles (= &styles[floorIndex]); leaf: dynamic object list (rebuilt each frame) |
| +0xc, +0x10 | s32 nx, ny (wall), a normal scaled by 256 |
| +0x14 | s32 x (wall start, truncated) |
| +0x18 | s32 y (wall), or s32 z (floor plane) |
| +0x1c | child "A": the positive side for walls (n·(p−P) > 0), or "above" (smaller z) for floors |
| +0x20 | child "B": the other side, including "on the plane" |

### 3.2 makebsp 3f2b0 (built at level load by `load_city_blk_build_bsp` 4289c)

**Polygon records.** These are 92-byte (0x5c) records in a static array at 0xa1670, slot i. The array is **reused for every block and never cleared**. Fields are doubles:

- **Wall i** (slot i, type 0):
  - +4 = x1 (`wall.x`), +0xc = y1, +0x14 = x2 = x + dx·len, +0x1c = y2 = y + dy·len;
  - +0x44 = top = z − height, +0x4c = bottom = z;
  - +0x54 = wall record ptr.
- **Floor j** (slot nWalls+j, type 2):
  - +4/+0xc, +0x14/+0x1c, +0x24/+0x2c, +0x34/+0x3c = the 4 vertices × 32.0;
  - +0x44 = h·4.0 + 20.0;
  - +0x4c = **style pointer** (not a z);
  - +0x54 = floor record ptr.
- +0x58 = next. Slot k links to slot k−1, so the list head is the last floor. The order is floors reversed, then walls reversed.

**Splitter choice.** Walk the candidates c in list order and keep a count of rejected candidates; the count is written to the .BSP log. c is rejected if it conflicts with any other p in the list:

```
c wall,  p wall : conflict if seg_cross(c.seg, p.seg)
c wall,  p floor: conflict if seg_cross(E_k, p.v0->p.v1) for any k = 0..3, where
                  E_k = (P_k, P_(k+1)&3) and P_k = the doubles at c+4+16k / c+0xc+16k
                  -- a BUG: it uses the candidate WALL's own slot as if it were a quad. P0/P1 are the wall
                  ends, P2/P3 are stale data left in that slot by an earlier block's floor (or 0.0).
                  Test only against p's FIRST edge.
c floor, p wall : conflict if p.top + 0.1 < c.z  &&  p.bottom - 0.1 > c.z
c floor, p floor: never
seg_cross(a,b) (3f074): den = (b.y2-b.y1)*(a.x2-a.x1) - (b.x2-b.x1)*(a.y2-a.y1)
                        if -0.1 < den < 0.1: return false
                        t = ((a.x2-a.x1)*(a.y1-b.y1) - (a.y2-a.y1)*(a.x1-b.x1)) / den
                        return 0.1 < t < 0.9     // line through a cuts segment b inside its interior
```

The first candidate with no conflict is the splitter. If none exists, the node becomes an **empty leaf (type 1, +4 = 0), and every polygon in that list is dropped and never drawn**; the game prints "I'm truncating this object". An empty list also produces an empty leaf, so every child pointer is non-NULL.

**Splitter node.** Truncation (`sub_53ce2` = frndint with chop) is used before every `fistp`.

```
wall:  node.x = trunc(x1); node.y = trunc(y1); len = sqrt((x2-x1)^2 + (y1-y2)^2)
       node.nx = trunc((y1-y2)/len*256);  node.ny = trunc((x2-x1)/len*256)   // n = (-dy, dx): RIGHT of the
                                                       // walking direction on a y-down map
                                                       // (maps.md's "(dy,-dx)" has the wrong sign)
floor: node.z = trunc(c.z); node+8 = c.style_ptr
```

**Classification.** Each other p gets side s:

```
wall splitter,  p wall : s = trunc((x1s - p.x1)*nx + (y1s - p.y1)*ny)
                         if s == 0: s = trunc((x1s - p.x2)*nx + (y1s - p.y2)*ny)
wall splitter,  p floor: s = first non-zero trunc((y1s - p.vk.y)*ny + (x1s - p.vk.x)*nx), k = 0..3
                         (x1s,y1s are the splitter's double endpoint, nx,ny the integer normals)
floor splitter, p wall : s = trunc(p.top - c.z); if s == 0: s = trunc(p.bottom - c.z)
floor splitter, p floor: s = trunc(p.z - c.z)
s < 0 -> child +0x1c (log byte -1);  s >= 0 -> child +0x20 (log +1)
```

Both child lists are built by prepending, so their order is reversed. The +0x1c subtree is built (and logged) first, then +0x20. For walls, s < 0 means `(p − P1)·n > 0`, the positive side of n. For floors, s < 0 means p is above the plane (smaller z).

**Static objects.** Each OBJECT becomes `{rec*, s16 x, s16 y, s16 z−1, next}` (43397..4345e) and is pushed down with `bsp_insert_objects(list, root, 0)`.

### 3.3 bsp_insert_objects 3f1f0 (objects into leaves)

```
leaf : flag==0 ? node+4 = list : node+8 = list        // replaces the list; does not append
wall : side = nx*(o.x - node.x) + ny*(o.y - node.y);  side > 0 -> +0x1c else +0x20
floor: o.z < node.z -> +0x1c else +0x20
```

Each partition reverses the list order.

**Dynamic objects.** `render_block` 40499..40530 rebuilds the dynamic list every frame:
- For each `render_obj_table` entry (0x8f160, 24-byte stride, count word 0xa166a) whose `+0 == &mapcell`, it creates a node at 0x9df50 (16-byte stride, counter 0xa15f0 reset per block): `{entry*, x = word[e+4] & 0x1ff, y = word[e+8] & 0x1ff, z = word[e+0xc] − 2}`.
- The list is in reverse table order.
- It is inserted with flag 1.

### 3.4 render_block_bsp 4012c (traversal)

Arguments: block, offX = −V0.x, offZ = −V0.z, then on the stack camLX, camLY, camz, variant style list, walls ptr, wallStyleIdx ptr, block id. The traversal is iterative with explicit stacks. It is equivalent to:

```
visit(n):
  switch n.type:
   case 0 (wall):  side = n.nx*(camLX - n.x) + n.ny*(camLY - n.y)
                   if side < 0: visit(n.A /*+1c*/); emit_wall(n); visit(n.B /*+20*/)
                   else       : visit(n.B);        emit_wall(n); visit(n.A)
   case 2 (floor): if camz > n.z /*eye below plane*/: visit(n.A); emit_floor(n); visit(n.B)
                   else                             : visit(n.B); emit_floor(n); visit(n.A)
   case 1 (leaf):  render_bsp_objects(n.static, n.dynamic, offX, offZ, camLX, camLY, camz)
```

This is far side first. On a tie (side == 0, or camz == z) the B child is drawn first. A leaf has no children. Nothing is culled here: back-face and height culling happen in the drawers.

The code at 40153..40169 computes heading ±0x78 and then discards it (dead code).

**Draw-list entry** (20 bytes at 0x9e690 + 20·i; count s32 0xa1660; `render_block` skips a whole block if the count is already ≥ 600, but a block in progress may go past 600):

| off | wall (emit_wall 40297) | floor (emit_floor 40373) | object (render_bsp_objects) |
|---|---|---|---|
| +0 | wall record ptr (node+4) | floor record ptr | OBJECT ptr (kind 0) or render_obj_table entry ptr (kind 1) |
| +4 | ptr to the style of the wall's first segment: `varStyles + 2*wallStyleIdx[(rec-walls)/20]` (≥ 0x32 because it is a pointer) | kind = `styles[variant][floorIdx].byte1 + 3` (tile + 3) | 0 = static map object, 1 = dynamic |
| +8 | u8 block id | u8 block id | (not written) |
| +0xa | s16 offX (= −V0.x) | same | same |
| +0xc | s16 offZ (= −V0.z) | same | same |
| +0xe | s16 camLX | same | same |
| +0x10 | s16 camLY | same | same |

### 3.5 Leaf objects: render_bsp_objects 3ff70 and the comparator 3ff60

```
for o in static list: key = (camLX-o.x)^2 + (camLY-o.y)^2 + (camz-o.z)^2; kind = 0
for o in dynamic list: same key;                                            kind = 1
qsort(ptrs, n, 4, cmp)        // cmp(a,b) = (*b)->key - (*a)->key  -> descending: farthest first
emit each in sorted order: {+0 = rec/entry ptr, +4 = kind, +0xa..+0x10 as above}
```

- Static object z is OBJECT.z − 1, and dynamic object z is actor z − 2.
- Watcom `qsort` is not stable, so equal keys may come out in either order (**GUESS**: harmless).
- Objects are ordered only within one leaf. Across leaves, the BSP order applies, and across cells, the ring order of §2.1.

### 3.6 Draw-list execution

`render_draw_list` 40964 draws the entries in insertion order (index 0 first), so the farthest cell and BSP-far geometry are drawn first. At entry it also adds 8 to byte 0x937b5, the high byte of the flowing-floor counter word 0x937b4 (so the word goes up by 0x800 each frame), and clears 0x9e590[0..127].

### 3.7 Checking makebsp against the shipped .BSP logs

`tools/makebsp_sim.py` is a bit-exact Python version of §3.2. It emulates the x87 80-bit arithmetic, including the
"integer indefinite" 0x80000000 that `fistp` stores for the NaN normal of a zero-length wall. It writes the
same construction trace the game writes and compares it with the shipped `.BSP` files.

| city | result |
|---|---|
| KCITY | matches the whole file |
| SCITY | matches the whole file **only if WCITY was loaded first** in the same session (`makebsp_sim.py extracted/Q wcity scity --carry`) |
| PCITY | matches up to block 113 when built after WCITY and SCITY. Blocks 114+ list their floors in a different order than the current BLK, so they are stale. |
| CITY, JCITY, WCITY | match up to blocks 55 / 126 / 126, which are where the shipped .BSP files are known to be stale (maps.md) |

This confirms the splitter rule, the classification and the normal formula. It also confirms the stale-slot bug:
the polygon slot array at 0xa1670 survives across level loads, so **a block's tree can depend on the cities loaded
earlier in the session**.

For a port:
- Bug-compatible: keep one persistent slot array, zeroed at program start, and build every level's blocks in BLK order.
- Simpler: zero it per level. The trees then differ only in rare splitter choices, which only changes the painter's order.

---------------------------------------------------------------------------------------------------
## 4. Walls

In this section, `tabX` = 0x8ece4 and `tabY` = 0x8eca0 (§1.4).

### 4.0 Data

**In-memory wall record** (20 bytes, at block+4):

| off | type | field |
|---|---|---|
| +0 | u8 | `len` (segments) |
| +2 | s16 | `angle` = `atan2_deg(dx, -dy)` (set at load, 0x434f5) |
| +4, +6 | s16 | `dx`, `dy` |
| +8 | s16 | `height` |
| +0xa, +0xc | s16 | `x`, `y` (block-local) |
| +0xe | s16 | `zbot` |
| +0x10 | s16 | `stylefield` (<0 means per-segment styles) |
| +0x12 | s16 | default sprite |

`ztop = zbot - height`. In all 6 cities every wall vertex `(x+i*dx, y+i*dy)` is a multiple of 32 in 0..512, so walls go through `xform_block_verts` (grid tables) like floors do.

**`atan2_deg(x,y)` 0x30980** = whole degrees of atan2(y,x), in 0..359 with 0 = +x and 90 = +y. It uses the 257-entry table at 0x88866, indexed by min·256/max. The resulting `angle` is used only by the fog tweak (§4.1).

**Texture flags** are `texflags[set*14 + sprite]` at 0x8f5f8:
- bit 0: transparent (`&1`);
- bit 1: double-sided (`test 2` at 0x41fa5 / 0x4247c);
- bit 2: animated (load time only).

**Sprite set in memory.** `spr_load_colmajor_into` 0x3305c stores the set at `set_ptr = *(0x8f598 + 4*set)`:

```
u8 n; n x { u8 H; u8 W; u16 off; }       // header for sprite s at set_ptr+1+4*s
texel(u, v) = set_ptr[off + u*H + v]      // COLUMN-major; v = 0 is the top row, u = 0 the left column
```

The file stores (W,H) with row-major pixels. The loader transposes the pixels and swaps the two header bytes. Wall textures are 64×64.

**Animated styles.** When the style's set byte is ≥ 0x80:

```
k = 0xff - set
f = (s8)byte[0x99602 + k]                       // current frame, advanced by anim_textures_think 0x3609c
set = byte[0x99350 + k*20 + 2*f]
sprite = byte[0x99351 + k*20 + 2*f]
```

### 4.1 Dispatch (`render_draw_list` 0x40964)

```
kind = entry.+4: 0 -> obj_draw_world, 1 -> actor_draw, 2 -> skip, 3..0x31 -> floor, >= 0x32 -> wall (pointer to style)
cam_pos.x = entry.offX; cam_pos.y = entry.offZ        // the "minus offset" used by xform_block_verts; restored after the list
// fog-by-angle tweak (0x40cb4..0x40d2f), WALLS ONLY:
hdeg = word[0x9387c] >> 4                              // whole degrees
d = (s16)(wall.angle - hdeg); if (d < 0) d = hdeg - wall.angle
if (d > 180) d = 360 - d
if (d > 120) d = 180 - d
fog_distance(word 0x88c58) = 110 - (d >> 1); if (fog_distance == 0) fog_distance = 1
stylefield < 0 ? wall_draw_slices(len,dx,dy,height,x,y,ztop,buf,style*)
               : wall_draw_segment(len,dx,dy,height,x,y,ztop,buf,set=style[0],sprite=style[1])
fog_distance = 110                                     // constant, not the previous value
```

- When the wall is seen square-on (d = 0 or 180), fog is 110. It is 65 at d = 90, reaches its minimum of 50 at d = 120, and jumps back to 59 at d = 121.
- Walls seen at a glancing angle therefore fog in sooner, which gives a cheap directional shading.

### 4.2 `wall_draw_segment` 0x41d9c (one style for the whole wall)

```
// 1. vertices in REVERSE order: P[k] = (x + (len-k)*dx, y + (len-k)*dy), k = 0..len; n = len+1
//    P[0] = wall END, P[len] = wall START
V[k] = xform_block_verts(P[k])
if (V[0].z < 10 && V[n-1].z < 10) return;            // wall_draw_slices uses < 12

// 2. near clip at z = 12 (only one end is ever clipped)
b = first k with V[k].z >= 12
if (b != 0) {                       // start side: only point b-1 moves; points 0..b-2 keep z < 12
    p = b-1; dz = V[b].z - V[p].z
    if (dz) V[p].x = (V[b].x - V[p].x) * (12 - V[p].z) / dz + V[p].x    // C division
    V[p].z = 12
} else {
    e = last k with V[k].z >= 12
    if (e != n-1) { dz = V[e].z - V[e+1].z
                    if (dz) V[e+1].x = (V[e].x - V[e+1].x) * (12 - V[e+1].z) / dz + V[e+1].x
                    V[e+1].z = 12; n = e + 2 }
}
// GUESS/quirk: if every point has 10 <= z < 12, then b == n and the code reads past the list.

// 3. project (§1.5; z clamped to >= 12 for each point; s16 results)
sx[k]   = (V[k].x << 8) / max(V[k].z,12) + 160
ytop[k] = ((ztop          - camz) << 8) / max(V[k].z,12) + 100
ybot[k] = ((ztop + height - camz) << 8) / max(V[k].z,12) + 100

// 4. back face
if (sx[0] > sx[n-1]) {                               // END vertex projects right of the START vertex
    if (!(texflags[set*14+sprite] & 2)) return;      // raw set byte: for an animated set (>= 0x80) this reads past the table (quirk)
    reverse sx/ytop/ybot; swap(V[0], V[n-1])
}

// 5. end shades, taken from the full list before compaction
s0 = (V[0].z << 8) / fog_distance;  s1 = (V[n-1].z << 8) / fog_distance

// 6. horizontal range, L = word 0x88cc2, R = word 0x88cc4
a = first k with L <= sx[k] <= R; if none: return; if (a == 0) a = 1
b = a; while (b < n && L <= sx[b] <= R) b++; if (b >= n) b = n-1
keep points a-1 .. b (m = b-a+2)                     // wall_draw_slices keeps a-1 .. n-1

// 7. resolve the animated set (4.0), then
wall_draw_span(tex = set_ptr + off(sprite), buf, m, H, W, texflags & 1)
```

**Visible side.** The front face is the one where the END vertex appears on screen-left. In world terms, the visible side is the one that (dy, −dx) points to. On a y-down map that is the **left** side when walking start→end, which is the opposite side to makebsp's normal (−dy, dx).

### 4.3 `wall_draw_span` 0x3c0bc / `wall_draw_multi` 0x3c514

```
Wt = sx[m-1] - sx[0]; if (Wt <= 0) return
s0, s1 clamped to 0..0xfff                // quirk: on a negative value the code stores a stale register
ds = (s1 - s0) / Wt
mip = (H < 60) ? 2 : (H < 120) ? 1 : 0    // from the texture COLUMN LENGTH, not distance; 64-high -> 1
top = (ytop[0] << 10) + 0x200; dtop = ((ytop[m-1] - ytop[0]) << 10) / Wt
bot = (ybot[0] << 10) + 0x200; dbot = ((ybot[m-1] - ybot[0]) << 10) / Wt
coldraw = transparent ? col_draw_transparent 0x39843 : col_draw_opaque 0x397e0
seg = 0; left = 0; frac = 0; ptr = tex; x = sx[0]; s = s0
for each column (columns with x < 0 are stepped but not drawn; the count is cut so x < 320):
  if (--left <= 0) {
     while (left <= 0 && seg <= m-2) { left = sx[seg+1] - sx[seg]; seg++ }   // zero-width segments skipped
     ptr = tex                                   // u restarts at 0 for EVERY segment
     if (left > 0) { ustepPtr = ((W-1)/left) * H; ufracStep = (((W-1) % left) << 10) / left }
  }
  if (x >= 0) {
     dest = buf + (x>>2) + plane_off[x&3]        // plane_off 0x89e08 = 0,0x3e80,0x7d00,0xbb80; 80 bytes per row
     y0 = top >> 10; y1 = (bot >> 10) + 1        // rows y0 .. y1-1
     if (view_ymax > y0 && view_ymin < y1) {
        cur_colormap = depth_colormap_ptrs[s >> 6]
        vstep = vstep_tab[y1 - y0] >> mip; v = 0 // h taken before clipping
        if (y1 > view_ymax) y1 = view_ymax
        if (view_ymin > y0) { v = (view_ymin - y0) * vstep; y0 = view_ymin }
        coldraw(ptr, dest, y0, y1, v, vstep)
     }
  }
  s += ds; x++; top += dtop; bot += dbot; Wt--
  frac += ufracStep
  if (frac >= 0x400) { ptr += ustepPtr + H; frac &= 0x3ff } else ptr += ustepPtr   // frac is NOT reset per segment
```

**Texture mapping that results:**
- **u.** Each segment between adjacent vertices shows the **whole texture width**. u runs from 0 at the segment's left screen column to just under W−1 at its right column, so u = j·(W−1)/ncols. Texel density along the wall therefore depends on the segment's length (64 units normally), not on world units.
  - Front face: u = 0 is at the vertex nearer the wall END.
  - Flipped back face: u = 0 is at the vertex nearer the START.
  - The texture never appears mirrored on screen.
- **v.** `vstep_tab[h] = 0x20000/h`, which is 128 texels over h rows in 22.10; `>> mip` turns that into **exactly the texture height** (64 for a 64-high texture).
  - Texel row 0 is at ztop and the last row at zbot.
  - The whole texture is stretched over the whole wall height whatever its world size, so texels per world unit = H/height.
  - There is **no &63 wrap and no vertical tiling**. The texel is `col[v >> 10]`.
- **Top/bottom edges** are interpolated linearly in screen x across the compacted run. That is exact for straight edges.
- **u and shade** are affine in screen x, with no perspective correction.
- **Shade** interpolates over the compacted width while s0/s1 come from the uncompacted ends. A near-clipped start keeps its original z (< 12, possibly negative), so its shade clamps to 0.

**`wall_draw_multi`** (`*fp_wall_multi` 0x932e8; the low-detail version is 0x3c9c8, not analysed) is the same except:
- Its arguments are `(&texptr[a-1], buf, m, H, W, &flags[a-1], count)`, where H and W are those of the **last** style's sprite.
- At each segment change `ptr = texptr[t++]`.
- Inside the zero-width skip loop, each examined segment reads `flags[i++]` and chooses the transparent drawer if the whole flag byte is non-zero. Skipping zero-width segments therefore desynchronises the flag list from the texture list (quirk).
- `wall_draw_span` is always the high-detail code.

### 4.4 `wall_draw_slices` 0x42258 (per-segment styles, `stylefield < 0`)

Steps 1–6 are as in 4.2, except:
- the reject test is `< 12`;
- it keeps points a-1 .. n-1;
- the double-sided test uses the raw first style.

Then:

```
for i in 0..len-1: (set,spr) = style[i] (animated sets resolved); flags[i] = texflags[set*14+spr]; texptr[i] = set_ptr(set)+off(spr)
texptr[len] = 0
*fp_wall_multi(&texptr[a-1], buf, m, H, W, &flags[a-1], m-a+1)
```

Style i is drawn on **screen segment i**, the segment between points i and i+1 of the (possibly flipped) list:
- **Front face:** style 0 is on the segment touching the wall END. That is wall segment `len-1-i` counted from the start.
- **Flipped back face:** style i is on wall segment i from the start.
- Either way the sequence reads left to right on screen. maps.md's "segment k uses style wallStyleIdx+k" (counted from the start) is true only from the back.

### 4.5 Column drawers and vstep table

**`col_draw_opaque` 0x397e0 / `col_draw_transparent` 0x39843** jump into 200-row unrolled code:
- Entry points come from `col_entry[y0]` (0x897c8 → 0x398a6..., and 0x89ae8 → 0x3a778...).
- The code patches a RET (0xc3) at `entry[y1]` and afterwards restores the byte 0x8a.
- Globals: 0x897b0 = y0, 0x897b4 = y1 (exclusive), 0x897b8 = v, 0x897bc = vstep, 0x88d8c = column pointer, 0x88d90 = dest at row 0.

```
for r in y0 .. y1-1: t = col[v >> 10]; v += vstep               // v unsigned 22.10
   opaque: dest[r*80] = cur_colormap[t]; transparent: if (t) dest[r*80] = cur_colormap[t]   // texel 0 = see-through
```

Colormaps must be 256-byte aligned, because the code overwrites the low byte of the pointer.

**`vstep_tab` 0x9d500** (u16, built by `build_vstep_table` 0x3b970):
- `[h] = 0x20000/h` for h = 3..1199, and `[0] = [1] = [2] = 0xffff`.
- Examples: [3]=0xaaaa, [4]=0x8000, [16]=0x2000, [64]=0x800, [100]=0x51e, [128]=0x400, [200]=0x28f.
- h ≥ 1200 reads past the table (GUESS: never happens in practice).

**Clipping:**
- Rows are clipped to [view_ymin, view_ymax).
- L and R (view_xmin and view_xmax, i.e. 0 and 320) only choose which vertices are kept. Pixels are otherwise clipped to x in [0,320).
- The cockpit span mask hides the rest at blit time (§9).

---------------------------------------------------------------------------------------------------
## 5. Floors and roofs

### 5.1 Dispatch (`render_draw_list` 0x40964)

```
flow = word[0x937b4]                              // += 0x800 per frame (byte 0x937b5 += 8), wraps every 32 frames
tile = kind - 3
flowU = (floorflags[tile] & 1) ? flow : 0         // 0x937b8; floorflags = 0x9393e (floor%d.dat digit - '0', 15 entries)
flowV = (floorflags[tile] & 2) ? flow : 0         // 0x937b6
cam_pos.x = entry.offX; cam_pos.y = entry.offZ
tex = [0x933e8] + ((tile << 12) & 0xffff)         // only tile & 15 is addressable
draw_floor_poly(rec, tex, offscreen_buf)
```

### 5.2 Floor tile memory (`cut_floor_tiles` 0x33ce0)

The `<x>FLOOR.IMG` is 320×200 linear:
```
tile[t][r*64 + c] = img[(64*(t/5) + r)*320 + 64*(t%5) + c]     // t = 0..14; ROW-major, image orientation
```
Rows 192..199 of the image are unused, and tile 15 is never filled.

### 5.3 `draw_floor_poly` 0x417b0 (rec, tex, buf)

```
n = rec[4]                                                       // always 4
lx[i] = (s8)rec[6+3i] << 5; ly[i] = (s8)rec[7+3i] << 5           // grid 0..16 -> 0..512
v[i] = xform_block_verts((lx,ly))                                // §1.4
```

**Near clip at z = 15:**
- If every vertex has `z < 15`, return.
- Scan i = 0..n−1 with prev = i−1 (prev starts at n−1). A later match overwrites an earlier one.
  - If `z[i] < 15 && z[prev] >= 15`: `a = i; a_in = prev`.
  - If `z[prev] < 15 && z[i] >= 15`: `b = prev; b_in = i`.
- `clip(k, kin)`: `v[k].x += (v[kin].x - v[k].x)*(15 - v[k].z) / (v[kin].z - v[k].z); v[k].z = 15`.
- No vertex out: skip clipping.
- `a != b`: `clip(a, a_in)` and `clip(b, b_in)`. If 3 vertices are out, the middle one stays unclipped and its projection clamps to 12 (quirk).
- `a == b` (exactly one vertex out): duplicate that vertex, shifting v[a..n−1] up by one and fixing up indices; then `clip(a, a_in)`, `clip(a+1, b_in)`, and n++.

**Projection** (into 0xa86f8):
```
H = (s8)rec[3]*4 + 20; camz = s32 0x93488
zc = max(v.z,12); sx = (v.x << 8)/zc + 160; sy = ((H - camz) << 8)/zc + 100
zv[i] = v.z  (dword 0xa8680[i]; the clipped z, not clamped to 12)
```

**Cull** (0x41b1c). `y0 = (u8)rec[7]` is vertex 0's grid y and `y2 = (u8)rec[0xd]` is vertex 2's grid y:
```
draw = (H > camz && y0 < y2)        // surface below the eye: a floor seen from above
    || (H < camz && y0 > y2)        // surface above the eye: a roof seen from below
if (!draw || n <= 2) return         // H == camz or y0 == y2: never drawn
floor_texture_mapper(tex, buf, n, dH = H - camz, rot = rec[2] & 3, k = (s8)rec[0])
```

The y0/y2 test is a winding shortcut built into the data. The rasteriser itself needs the screen polygon to be clockwise with y down, because it walks the decreasing-index chain as the left edge.

### 5.4 Row divisor table (`build_row_dist_table` 0x43ff0; s32 at 0xa87e8)

```
for (r = 101; r < 200; r++) { q = 0x1400/(r-100); t = 0x1400/q; tab[r] = t; tab[201-r] = -t }
// tab[0] = tab[1] = tab[200] = 0
```

| rows | value |
|---|---|
| 2..20 | −100 −98 −98 −96 −96 −94 −93 −93 −91 −91 −89 −88 −88 −86 −85 −85 −83 −82 −81 |
| 21..100 | y − 101 (so row 100 = −1) |
| 101..178 | y − 100 |
| 179..199 | 80 80 81 82 83 85 85 86 88 88 89 91 91 93 93 94 96 96 98 98 100 |

The table is asymmetric by one row. If a floor reaches row 100 it divides by −1, which gives garbage depth for that row. A roof reaching rows 0/1 would divide by 0 (GUESS: view_ymin is never below 29, so this never happens; a port should guard it anyway).

### 5.5 `floor_texture_mapper` 0x44184 (tex, buf, n, dH, [rot, k])

**Setup:**
```
top = index of min sy (ties: last), bot = index of max sy (ties: last); minx/maxx of sx
if (sy[top] >= sy[bot] || view_ymin >= sy[bot] || view_ymax < sy[top] || maxx < view_xmin || minx > view_xmax) return
shT = clamp((zv[top] << 8)/fog_distance, 0, 0xfff); shB = clamp((zv[bot] << 8)/fog_distance, 0, 0xfff)
shStep = (shB - shT) / (sy[bot] - sy[top])                 // shade is linear in SCREEN y, one colormap per row
left chain A: top -> top-1 -> ... (wrap);  right chain B: top -> top+1 -> ... (wrap)
xA = xB = sx[top] << 10; slope = ((sx[next]-sx[cur]) << 10) / (sy[next]-sy[cur])     // 22.10, trunc
ylast = min(sy[bot], view_ymax)                            // inclusive
D = dH << 8; S = s32[0x8ed2c] (= -sin), C = s32[0x8ed28] (= cos)
cx = view_cam_pos.x (0x93474), cy = view_cam_pos.y (0x93478)  // WORLD coordinates: texture anchored to the world origin
dU = dV = 0; baseU = S; baseV = C                          // state carried between rows (see the lag below)
```

**Row loop:**
```
for (y = sy[top], sh = shT; y <= ylast; y++, sh += shStep, xA += slopeA, xB += slopeB) {
  advance chain A/B while y == sy[next] (then recompute slope; x = sx[cur] << 10)
  x1 = xA >> 10; x2 = (xB >> 10) + 1                       // pixels [x1, x2)
  if (y < view_ymin || x2 <= view_xmin || x1 >= view_xmax) continue
  U0 = (u16)(dU*(x1-160) + baseU + flowU)                  // uses dU/base of the PREVIOUS drawn row (lag)
  V0 = (u16)(dV*(x1-160) + baseV + flowV)
  if (x2 > view_xmax) x2 = view_xmax
  if (x1 < view_xmin) { t = -x1 - view_xmin; U0 += dU*t; V0 += dV*t; x1 = view_xmin }
  if (x1 >= x2) continue
  d = D / tab[y]                                           // view depth of the plane on this row
  a = S*d; b = C*d; sh9 = 9 + k; sl = 10 - k               // jump table 0x44174
  rot0 (0x448ef): dU = (-b)>>sh9; dV = (-a)>>sh9; baseU = (-((a>>11) - cx)) << sl; baseV = ((b>>11) + cy) << sl
  rot1 (0x4488c): dU = (-a)>>sh9; dV =   b >>sh9; baseU = ((b>>11) + cy) << sl;    baseV = ((a>>11) - cx) << sl
  rot2 (0x44807): dU =   b >>sh9; dV =   a >>sh9; baseU = ((a>>11) - cx) << sl;    baseV = (-((b>>11) + cy)) << sl
  rot3 (0x44958): dU =   a >>sh9; dV = (-b)>>sh9; baseU = (-((b>>11) + cy)) << sl; baseV = (-((a>>11) - cx)) << sl
  // all >> arithmetic; dU and dV are kept as 16-bit words
  cur_colormap = depth_colormap_ptrs[sh >> 6]
  span(tex, buf + y*80, x1, x2, U0, V0, dU, dV)
}
```

**World meaning.** U and V are 6.10 texels. U is the texture column, i.e. the image x of the tile. V is the texture row, i.e. the image y. One tile covers `64 << k` world units (k = FLOOR byte 0), anchored at world (0,0). Check for rot0: at screen column 160, `baseU = (cx + d·sin) << sl`, which is the world x of the point at depth d straight ahead.

| rot | U (image x) | V (image y) |
|---|---|---|
| 0 | +wx | +wy (the tile appears exactly as in the IMG on a y-down map) |
| 1 | +wy | −wx |
| 2 | −wx | −wy |
| 3 | −wy | +wx |

**Flow** adds `flow` to U (bit 0) or V (bit 1). That is +2 texels per frame in texture space, regardless of rotation.

**Exact-emulation quirks:**
- **Row lag.** Row y's starting U0/V0 use the previous drawn row's gradient; the step along row y uses row y's own.
- **First drawn row.** Its start is `(flowU + S, flowV + C)` with zero gradient.

For the intended behaviour, compute the gradient before U0/V0 (recommended unless you want pixel parity).

### 5.6 Span (`*fp_span_tex` 0x932dc = `span_tex64_hi` 0x36134; unrolled body 0x36225; entry table 0x88d9d, 321 entries)

The routine patches a RET at `entry[x2]`, calls `entry[x1]`, then restores byte 0x8a. Pixel x goes to `row + (x&3)*0x3e80 + (x>>2)`, left to right over [x1, x2).

```
R = (U0 << 16) | V0; dR = (dU << 16) | (u16)dV        // V's carry/borrow leaks into U (1/1024 texel)
idx = (((R >> 10) & 63) << 6) | (R >> 26)              // row = (V>>10)&63, col = (U>>10)&63  -> 64x64 wrap
pixel x1 and x1+1 both use R0; pixel x1+k (k >= 1) uses R0 + (k-1)*dR   // one-pixel lag in the pipeline
dst = cur_colormap[tex[idx]]
```

**Low detail** (`span_tex64_lo` 0x361a6, table 0x892a1): only even x are written, to plane 0 (+0) or plane 2 (+0x7d00), and R advances by 2·dR per pixel pair.

---------------------------------------------------------------------------------------------------
## 6. Sky (`draw_sky_or_clear` 0x3932c, called via `*fp_draw_sky` 0x932d4 = `draw_sky_hi` 0x39300 / `draw_sky_lo` 0x39314)

**Image:**
- The image name comes from 0x86698[zone]: `sky.img ksky.img psky.img jsky.img wsky.img`, and `sky.img` again for zone 5.
- It is loaded as a 320×200 linear image and converted with `linear_to_planar` 0x349cb (n = 8000), so plane p byte i = img[4i+p].
- Only rows 0..99 are kept: 4 planes of 100×80 bytes at `[0x93358] + p*0x1f40`.

**Tables:**
- `zone_has_sky` 0x897aa (u8 per zone): **01 01 01 01 01 00**. Only SCITY (5) has no sky.
- Fill colour: byte 0x93953 = the return value of `build_fog_colormaps`, i.e. the palette index nearest the DATA%d.DAT fog colour (§8).

```
hs   = (word[0x9387c] & 0xfff0) / 18        // 0..319: whole degrees * 16 / 18
voff = max(camz >> 2, 0)                     // s16; only a camera below z=0 (i.e. lower than normal) shifts
planes = lo ? {0,2} : {0,1,2,3}              // dst plane p at buf + p*0x3e80
if (!zone_has_sky[zone]) { fill rows [view_ymin, view_ymax) with fill; return }
s = (6000 - hs) % 80                         // byte scroll = 4 px
for (y = view_ymin; y < 100; y++) {
   sr = y + voff
   if (sr >= 100) fill row y
   else for p, c in 0..79: dst[p][y*80 + c] = sky[p][sr*80 + (c + s) % 80]
}
fill rows [100, view_ymax) with fill         // the ground is pre-cleared to the fog colour; floors draw over it
```

**In pixels:**
- Screen (x, y) shows `sky[y + voff][(x - 4*hs) mod 320]`. The scroll moves in 4-pixel steps, one step per 1.125°.
- The 320-pixel image repeats 4 times per full turn (every 90°, the FOV). Increasing heading scrolls the sky right.
- Rows 0..99 of the image map to screen rows 0..99. Above-ground eye heights never move it. A port at eye z ≤ 0 can treat it as fixed.

---------------------------------------------------------------------------------------------------
## 7. Objects

### 7.1 Draw-list kinds 0 and 1 (`render_draw_list`)

```
kind 0 (static BLK object; ptr = 12-byte OBJECT record):
   set = (city != 2) ? *(u8**)0x8f5d4 /*sprite set 15 = OBJECTS*/ : ((u8**)0x8f5b0)[rec.page] /*PCITY: set 6+page*/
   obj_draw_world(set, buf, rec.sprite /*u8 +8*/, rec.x, rec.y, rec.z, rec.size /*+10*/)
   // side effect, not rendering: if |vx| < 50 and 0 < vz < 100 (words 0x93448/0x9344a), it records
   // {vx, rec+6, rec+8} in the 6-byte table 0x93520 (count 0x938fe): objects in front of the cab
kind 1 (dynamic; ptr = 24-byte render_obj_table entry): actor_draw(ptr)
```

**Objects are not affected by the fog-by-angle tweak.** That tweak is walls only (§4.1); engine.md is wrong here.

### 7.2 `obj_draw_world` 0x42730 (static map objects)

```
v = xform_block_verts({x, y})            // grid tables: x and y are SNAPPED to 32 (x>>5, y>>5). All objects
                                         // are on the grid except 6 in KCITY.
sx = (v.x << 8)/max(v.z,12) + 160; sy = ((z - camz) << 8)/max(v.z,12) + 100     // z = OBJECT.z (ground 20)
if (v.z <= 12) return                    // tested after projecting
k   = (size << 10) / v.z                 // dst = src*k >> 8 = src*size*4/z: one texel = size/64 world units
lvl = (v.z * 4) / fog_distance; if (lvl > 63) lvl = 63          // = (z*256/fog) >> 6
cur_colormap = depth_colormap_ptrs[lvl]
hdr = set + 1 + 4*frame; srcH = (s8)hdr[0]; srcW = (s8)hdr[1]; pix = set + *(u16*)(hdr+2)
dstH = (srcH*k) >> 8; dstW = (srcW*k) >> 8; if ((s16)dstW == 0 || (s16)dstH == 0) return
x0 = sx - (dstW >> 1)                    // horizontally centred
y0 = sy - dstH                           // BOTTOM-anchored at the object's z; dstH+1 rows (y0..sy) are drawn
spr_scale_blit(pix, buf, srcH, srcW, x0, y0, dstW, dstH)      // via *0x932e4; never mirrored
```

### 7.3 `actor_draw` 0x2da48 (dynamic objects, for comparison)

The entry is 24 bytes at 0x8f160+24i:

| off | field |
|---|---|
| +4 | x |
| +8 | y |
| +0xc | s16 z |
| +0xe | size |
| +0x10 | sprite set ptr |
| +0x11 | frame |
| +0x14 | flags |
| +0x15 | s8 tint |

```
v = xform_points_to_view({x & 511, y & 511}, centre {0,0}, offset cam_pos)    // exact rotation, no snapping
project with h = z; if (v.z <= 15) return
s = (size << 7) / v.z; if (s <= 20) return                 // one texel = size/512 world units
shade = min(v.z >> 7, 15)                                   // colormap row; fog_distance is NOT used
cur_colormap = ((tint >= 0) ? tint_tables[tint] /*0x929a0*/ : colormap_ptrs[0]) + shade*256
dstW = (s*(u8)w) >> 8; dstH = (s*(u8)h) >> 8
x0 = sx - (dstW>>1); y0 = sy - (dstH>>1)                    // CENTRED on the projected point
flags & 0x40 -> spr_scale_blit_flip 0x3bc0c (mirrored)
flags & 0x80 -> composite: n = flags & 0x1f parts of 8 bytes at *(e+0x10)+8i:
               {u32 ptr to set ptr, u8 frame @+4, s8 dx @+5, s8 dy @+6}
               each part is centred at (sx +/- (dx*s>>8), sy + (dy*s>>8))   ('-' when mirrored)
```

### 7.4 `spr_scale_blit` 0x3b9c0

Arguments: src (column-major `pix[x*srcH + y]`), dst, srcH, srcW, then on the stack x0, y0, dstW, dstH.

```
if (dstW <= 0 || dstH <= 0) return
if (x0 + dstW <= view_xmin || x0 > view_xmax) return
ys = y0; ye = y0 + dstH + 1                    // dstH+1 rows
if (view_ymax < y0 || view_ymin >= ye) return
vstep = (srcH << 10) / dstH                     // 22.10
col = src; dp = dst + (x0>>2) + plane_off[x0&3]
colAdv = srcH * (srcW / dstW); fstep = ((srcW % dstW) << 10) / dstW; facc = 0; vfrac = 0
if (y0 < view_ymin) { t = vstep*(view_ymin - y0); vfrac = t & 0x3ff; col += t >> 10; ys = view_ymin }
if (ye > view_ymax) ye = view_ymax; if (ys >= ye) return
n = dstW; if (x0 + n > view_xmax) n -= x0 + n - view_xmax
for (x = x0; n > 0; x++, n--) {
   if (x >= view_xmin) for (y = ys, v = vfrac; y < ye; y++, v += vstep) { t = col[v>>10]; if (t) dp[y*80] = cur_colormap[t] }
   dp += ((x&3) == 3) ? -0xbb7f : 0x3e80
   facc += fstep; if (facc >= 0x400) { col += colAdv + srcH; facc &= 0x3ff } else col += colAdv
}
```

- Colour 0 is transparent.
- Quirk: the extra bottom row can sample texel `srcH`, which is the first texel of the next column.
- The `_flip` variant starts at `src + (srcW-1)*srcH` and steps columns backwards.

---------------------------------------------------------------------------------------------------
## 8. Fog and colormaps

### 8.1 Tables

| addr | content |
|---|---|
| `fog_distance` word 0x88c58 | Initial value **100**. `render_draw_list` sets it per wall (50..110) and resets it to **110** after every wall, so floors and objects effectively use 110. DATA%d.DAT does **not** change it. Effects (8.5) change it briefly. |
| `fog_blend_table` 0x88c5a | 16 × u16 = **0 1 2 3 4 5 6 7 8 9 10 11 12 13 14 15**. Colormap i is blended i/16 toward the fog colour. |
| `depth_to_colormap` 0x88c7a | 64 × u8, see below |
| `[0x93320]` | 4096 bytes = 16 colormaps × 256, 256-aligned |
| `colormap_ptrs` 0x93ae0[16] | `[0x93320] + 256*i` |
| `depth_colormap_ptrs` 0x929c0[64] | `colormap_ptrs[0] + 256*depth_to_colormap[L]` |
| `tint_tables` 0x929a0[8] | 8 separate 4096-byte, 256-aligned actor tint tables |

`depth_to_colormap` 0x88c7a, by level L (L = shade >> 6):

```
L  0-15:  0  0  0  0  0  0  0  0  0  0  0  0  0  0  0  0
L 16-31:  1  1  1  1  1  1  1  1  1  1  1  1  2  2  2  2
L 32-47:  2  2  3  3  3  3  4  4  4  5  5  5  6  6  7  7
L 48-63:  7  7  8  8  9  9 10 11 12 13 13 14 14 15 15 15
```

**Shade** = `(z << 8) / fog_distance`, clamped to 0..0xfff, and level = shade >> 6. With fog 110, level = z·256/110/64 ≈ z/27.5:
- map 0 (no fog) for z < 440;
- map 15 (15/16 fog) from z ≈ 1678;
- level 63 from z ≈ 1733;
- the shade clamp (0xfff) is reached at z ≈ 1760.

The visible-cell radius is 3.5 cells (1792 units), so geometry at the edge of the view is almost fully fogged.

### 8.2 `build_shade_tables` 0x2b854 (per level)

```
load_img(floor_img_name[city] /*0x86680*/, offscreen, pal = 0x92dc0)      // 6-bit palette of the floor IMG
fill = build_fog_colormaps(pal, R = u8[0x93951], G = u8[0x93952], B = u8[0x93955])
u8[0x93953] = fill                                                       // sky fill colour (§6)
build_tint_table(tint_tables[i], fn_i) for i = 0..7                      // sub_344c4..345f8 wrappers
u8[0x93954] = 3
```

### 8.3 `build_fog_colormaps` 0x34094

```
for (i=0;i<16;i++) colormap_ptrs[i] = cmblock + 256*i
kd_build_palette(pal)                                    // sub_35950
for (L=0;L<64;L++) depth_colormap_ptrs[L] = colormap_ptrs[0] + 256*depth_to_colormap[L]
for (i=0;i<16;i++) for (c=0;c<256;c++) {
   f = fog_blend_table[i]
   r = pal[c].r + (u8)((s16)((fogR - pal[c].r) * f) >> 4)     // arithmetic shift (floor), 8-bit add
   g, b likewise
   colormap_ptrs[i][c] = kd_nearest_colour(r, g, b, 10)      // sub_35bfc; "none found" -> 0xFF
}
cur_colormap = colormap_ptrs[0]
return kd_nearest_colour(fogR, fogG, fogB, 10)
```

Map 0 is not exactly the identity: palette duplicates resolve to whichever node the search finds first.

**Nearest-colour search: a 3-d tree, not a linear scan.**

Each node is 10 bytes at 0x97530 + 10n: `u8 key[3] = {g, r, b}; s16 idx @+4; s16 left @+6; s16 right @+8`. Node 0 is the head and node 257 is NIL; both have idx −1. The constants live at 0x35930.

```
kd_build_palette(pal):
   c0 = palette index minimising (r-31)^2+(g-31)^2+(b-31)^2 (strict <, compared as s16; sub_35e10; initial best 512)
   insertion order: c0, c0-1, ..., 0, c0+1, ..., 255    (nodes 1..256)
   insert: p = head; cur = head.right; dir = RIGHT; axis = -1
           while (cur != NIL) { p = cur; axis = (axis+1)%3; if (key[axis] < node[cur].key[axis]) { cur = left; dir = LEFT } else { cur = right; dir = RIGHT } }
           p.dir = node
kd_nearest_colour(R,G,B,rng):
   T = {G,R,B}; lo[a] = T[a]-rng; hi[a] = T[a]+rng
   bestd = 11907 (0x2e83); best = NIL; stack = [(axis -1, head)]
   while (stack && bestd != 0) {
      (a, n) = pop(); cur = node[n].right
      while (cur != NIL && bestd != 0) {
         a = (a+1)%3; k = node[cur].key[a]
         if (k <= lo[a])     cur = node[cur].right          // the node itself is not tested (even k == lo)
         else if (k > hi[a]) cur = node[cur].left
         else { push(a, cur)
                d = (r-R)^2 + (g-G)^2 + (b-B)^2             // squared Euclidean in 6-bit units, compared as s16
                if (d < bestd) { bestd = d; best = cur }    // strict <: the first one visited wins ties
                cur = node[cur].left }
      }
   }
   return node[best].idx                                    // NIL -> -1 (0xFF as a byte)
```

The search therefore only considers palette entries whose g, r and b each lie in the box (T−10, T+10]. To be bit-exact a port must reproduce the tree walk. As a fallback, a linear scan over all 256 entries restricted to the half-open box `T-10 < key <= T+10` (that is the effective rule) gives the same result except for tie order.

### 8.4 Tint tables (`build_tint_table` 0x34624, fog colour (0,0,0))

```
kd_build_palette(pal)
for i in 0..15, c in 0..255:
   if (0x90 <= c < 0xa0) {                       // only the 16-entry grey ramp is recoloured
      v = 63 - 3*(c-0x90); r=g=b=v; fn(&r,&g,&b)  // m = (r+g+b)/3 = v
      r += (s16)((0 - r)*blend[i]) >> 4; g...; b...      // darken toward BLACK
      T[256*i + c] = kd_nearest_colour(r,g,b,10)
   } else T[256*i + c] = fogmaps[256*i + c]
```

| tint | fn | colour |
|---|---|---|
| 0 | 0x34244 | r = 82m/100, g = b = 27m/100 |
| 1 | 0x342b8 | r = 0, g = 100m/150, b = 0 |
| 2 | 0x3430c | r = 54m/130, g = 68m/130, b = 85m/130 |
| 3 | 0x34394 | r = g = m, b = 0 |
| 4 | 0x343d4 | r = 99m/130, g = 64m/130, b = 43m/130 |
| 5 | 0x34208 | r = g = b = m |
| 6 | 0x34448 | r = 99m/100, g = 60m/100, b = 0 |
| 7 | 0x344bc | unchanged |

All divisions truncate. Only actors use these tables.

### 8.5 DATA%d.DAT, Poly man RGB, and other fog writers

- **`load_data_dat` 0x33ee0.** Each `:r:g:b` float becomes `trunc(atof*63)`. The Depth Shade colour goes to R = 0x93951, G = 0x93952, **B = 0x93955**.
- **"Poly man RGB".** `0x93950 = kd_nearest_colour(r,g,b,10)`, computed at load against whatever tree was built last (GUESS: the previous level's palette). It is **never read**, so a port can ignore it.
- **Other `fog_distance` writers:**
  - `random_explosions_think` 0x46577 sets 300 and spawns a white-flash object (0x354b4 → 0x35480 → 0x35450). That object subtracts 5 per tick and, once below 120, sets 120 and dies.
  - Flash effects 0x3ec30 / 0x3ed50 add `0x89fd4[step]` (+5, −5, …) over 11 steps.
  - Because of the per-wall reset to 110, these mostly affect only floors and objects drawn before the first wall of a frame.

---------------------------------------------------------------------------------------------------
## 9. View window and projection

- **Projection.** The projection is always `sx = x*256/z + 160` and `sy = (h-camz)*256/z + 100` (z ≥ 12). In every HUD mode there is no pitch, no horizon offset and no other centre.
- **HUD modes.** `hud_view_mode_keys` 0x2cf0c sets the mode and a view-heading offset through word 0x93930 (degrees; §1.1):

| hud_mode | key | heading offset | cockpit picture | view rows (ymin..ymax excl.) |
|---|---|---|---|---|
| 0 | F1 | +90° (look left) | LDOOR35.IMG (`load_ldoor35_screen` 0x2bba8) | 30..199 (see-through cols 75..319) |
| 1 | F3 | −90° (look right) | LDOOR35 mirrored per row | 29..199 (cols 0..244) |
| 2 | F2 | 0 (driving) | CAB.IMG + split-screen HUD | **37..149** (all columns) |

- **Clip window.** `set_view_window_for_hud` 0x38f80 copies the per-mode values (only when `hud_mode` changes; the cache is 0x897a8):
  - view_ymin 0x88cbe = 0x9d4b0[m]
  - view_ymax 0x88cc0 = 0x9d4c8[m]
  - view_xmin 0x88cc2 = 0x9d4c0[m] = 0
  - view_xmax 0x88cc4 = 0x9d4b8[m] = 320
- **`build_view_mask_spans(m)` 0x38d30.**
  - It scans the cockpit picture on the back page (0xa0fa0) one plane at a time and emits alternating run lengths: skip (pixel ≠ 0), copy (pixel == 0), …, ending with 0xffff. The lists are at 0x99630 + plane·4000, starting at index 0x9d4d0[plane·4 + m].
  - The bounds start at ymin = ymax = 100. When a copy run ends on a row, ymin = min(ymin, row). When a copy run starts on a row, ymax = max(ymax, row). If a plane ends inside a copy run, ymax = 200.
  - `blit_view_spans_hi` 0x390f0 copies only the copy runs from `offscreen_buf` to the page.
  - The rows in the table above were computed from the image files. The real values depend on the page contents at mask time (GUESS that they are identical).
- **No cockpit (port option).** The game never renders without a mask. A port without a cockpit should use rows 0..199, columns 0..319 and centre (160,100), and should not run the mask rule on an empty picture (it would leave ymin = 100).
  - Note that the sky covers only rows < 100, and the floor row table is only sane for rows 2..199 (§5.4).
  - For a full 200-row view, rows 0/1 would need a guard for roofs (GUESS).

---------------------------------------------------------------------------------------------------
## 10. Corrections to engine.md / maps.md

1. **Cell bits 8-9** select a texture list, not a geometry rotation (§2.3). engine.md's "rotation variants" is wrong.
2. **The 49-entry cell list** starts at 0x8a9ba. The word at 0x8a9b8 is the block-animation frame divider.
3. **Player sub-position.** x·8 is at 0x932f4 and y·8 at 0x932f0, not the other way round.
4. **makebsp normal** is (−dy, dx)·256/len, not (dy, −dx). The splitter test against floors has the stale-slot bug (§3.2, §3.7).
5. **bsp_insert_objects.** Static objects go in leaf+4 and dynamic objects in leaf+8.
6. **The fog-by-angle tweak** (0x40cff) applies to **walls**, not objects. `fog_distance` starts at 100 and is reset to 110 after every wall.
7. **Wall mip** is chosen from the texture height (H<60 → 2, H<120 → 1, else 0), not from distance. With 64-high textures it is always 1, and the texture spans the full wall height.
8. **Per-segment wall styles** run from the wall END when seen from the front (§4.4).
9. **0xa87e8** is not exactly row−100. It is row−101 for rows 21..100, with a 0x1400 reciprocal round-trip near the edges (§5.4).
10. **Sky scroll** is `(heading & 0xfff0)/18` in bytes of 4 pixels, wrapping every 90°. The vertical offset is max(camz>>2, 0).
11. **DATA%d.DAT** fog blue is at 0x93955. The Poly-man index 0x93950 is never used.
