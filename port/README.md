# Quarantine port (C++20 / SDL3)

A reimplementation of Quarantine (1994) that runs natively and in the browser.
It uses the original game files, which are not included. Format and engine
notes are in `../notes/` and the reverse-engineering tools are in `../tools/`.

## Requirements
- CMake 3.24 or newer, Ninja, and a C++20 compiler (gcc 15 and clang 21 are tested)
- Native builds: SDL3 development files (`sudo apt install libsdl3-dev ninja-build`)
- Web builds: emsdk (`source ~/emsdk/emsdk_env.sh`). SDL3 comes from the Emscripten port.

## Build and run
```sh
cmake --preset native-debug && cmake --build --preset native-debug
ctest --preset native-debug                      # unit tests, plus integration tests on ../extracted/Q
./build/native-debug/quarantine --data ../extracted/Q

source ~/emsdk/emsdk_env.sh
cmake --preset web && cmake --build --preset web
python3 -m http.server -d build/web 8000         # then open http://localhost:8000/quarantine.html
```
The web preset bundles `../extracted/Q` into `quarantine.data` for local
development. **Never publish a build made this way**, because it contains the
copyrighted game files. Public builds should let players supply their own files.

Options:
- `--data PATH`: the game directory. Otherwise `$QUARANTINE_DATA` is used, then `../extracted/Q` and nearby paths are tried.
- `--show NAME`: start on a particular IMG, ZZZ or SPR file.
- `--screenshot FILE.bmp`: render one frame headlessly and exit. Use `SDL_VIDEO_DRIVER=dummy` to run without a window.

## Current state: asset viewer
Use ←/→ to step through assets, ↑/↓ to page through sprite frames, and Tab to switch between images and sprites.
Every IMG, ZZZ and SPR file is shown with the palette the game uses for it.

## Layout
| Path | Contents |
|---|---|
| `src/core/` | `Indexed8` framebuffer and blit, VGA `Palette` (stores 6-bit values like the game) |
| `src/assets/` | `GameData` (case-insensitive file access), `ByteReader`, decoders: `img` (GIF/IMAGEX LZW), `lzss` (+ ZZZ), `spr` |
| `src/viewer/` | `AssetViewer`, the first scene. Independent of SDL. |
| `src/platform/` | SDL3 presentation (320x200 stretched to 4:3, pixel-art scaling) |
| `src/main.cpp` | SDL3 callback entry point, the same code for native and web |
| `tests/` | Dependency-free tests. Integration tests are pinned to the Python reference decoders. |
| `web/shell.html` | Emscripten page template |

Design rule: game logic and rendering go into the `quar_engine` library, which
has no SDL dependency. It draws into a 320x200 `Indexed8` and a `Palette`.
`src/platform/` only presents the frame and turns input into engine events, which keeps the engine testable.

## Roadmap
1. ~~Asset library + viewer~~
2. City viewer: `.MAP` and `.BLK` loading, building the per-block BSP, and a far-to-near block renderer (walls, floors, sky, fog tables) with a free camera
3. Driving: cab physics (decompile 0x1ad98), collisions, cockpit (`CAB.IMG`) and split-screen HUD
4. Traffic and pedestrians, then weapons and enemies, then fares and missions (`.ENC`, `MISSIL*.IMG`)
5. Front end: menus, bay and shop screens (`.KPG`), FLI playback, sound effects (VOC), CD music
