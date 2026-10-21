# Quarantine (GameTek/Imagexcel, 1994) — reverse engineering

Game files: `extracted/Q/` (main exe `SKIPIT.EXE`, Watcom C/C++32 + DOS/4GW LE), CD image `extracted/CD/`.

## Port
`port/`: C++20/SDL3 reimplementation (native + WebAssembly). See `port/README.md`.

## Notes (start here)
| File | Covers |
|---|---|
| `notes/engine.md` | Program flow: startup, copy protection, menus, main loop, object/think system, Mode X video + split-screen HUD, renderer (per-block BSP polygon renderer, not a raycaster), input, timing, sound |
| `notes/images.md` | `.IMG` (GIF with `IMAGEX` magic), `.KPG` (LZSS Mode-X delta animations), `.ZZZ` (overview map), `.FLI`, palettes |
| `notes/sprites.md` | `.SPR` (count + w/h table + raw 8bpp; linear vs Mode-X plane order), loaders and draw routines |
| `notes/maps.md` | `.MAP` grid, `.BLK` 3D block geometry, `.BSP` (debug output, not input), `COLLDAT`/`TRIGDAT`, per-level `*%d.DAT` |
| `notes/text_audio.md` | `.ENC` (XOR 0x55 text / plain u16 tables), missions (`MISSIL*.IMG` are text), `.VOC`, CD audio, saves, config files |
| `notes/save_format_spec.md` | SAVE0-4.GAM: the 7003-byte layout (104 memory blocks), object-table think indices, map pointers, load sequence, port design |

## Tools (`tools/`, run with `python3 -I`)
- `le_extract.py SKIPIT.EXE out/le` — LE loader: objects + fixups → `out/le/obj{1,2,3}.bin` (code @0x10000, 16-bit joystick @0x70000, data @0x80000)
- `objdump -D -b binary -m i386 --adjust-vma=0x10000 out/le/obj1.bin > out/obj1.asm`, then `tools/reannotate.sh` → `out/obj1_annot.asm` (labels from all `tools/names_*.txt`, string comments)
- `core_funcs.py` — capstone function DB: `build`, `dis`, `info`, `tree`, `xref`, `dd`
- `ghidra/run_ghidra.sh` — headless Ghidra (Java 21, Ghidra in `~/tools/ghidra_*`): imports `out/le/image.bin`, seeds functions, names and a Watcom `__watcall` calling convention, and decompiles every game function to `out/ghidra/<addr>_<name>.c` (project in `out/ghidra_proj`, open it in the Ghidra GUI to browse)
- `img2png.py`, `kpg2png.py`, `fli2media.py`, `qimg.py` — images/animations
- `spr2png.py` — all sprites to contact sheets
- `map2png.py`, `qmap.py` — cities to PNG/JSON
- `decode_enc.py`, `voc2wav.py`, `extract_strings.py`, `savegame.py`

## Outputs (`out/`)
`images/` · `sprites/` (+ `index.csv`) · `maps/` · `text/` · `audio/` · `obj1_annot.asm`
