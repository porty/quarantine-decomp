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
- `--drive N` (0-5): start driving the cab in city N.
- `--city N` (0-5): start in the city viewer, optionally with `--camera x,y,z,heading` (world units; heading in degrees, 0 = +y).
- `--screenshot FILE.bmp`: render one frame headlessly and exit. Use `SDL_VIDEO_DRIVER=dummy` to run without a window.

## Current state
- **F7: drive mode.** The cab with the original driving model (notes/driving_spec.md), simulated at
  the original's 38 Hz frame rate: ↑ throttle, ↓ brake/reverse, ←/→ steer, Ctrl fire (every frame while
  held), Alt next weapon (it also blocks steering for a frame), Space front machine gun, Tab nitro, Z jump,
  F1/F2/F3 look left/ahead/right, 1-6 switch city. B buys the next weapon (a stand-in until the shops are
  ported: a new game owns only the front machine gun). Walls, map objects (obj%d.dat), floor
  heights, gravity, lifts, water and bay doors are in. The view is through the cockpit (CAB.IMG) with
  the split-screen HUD panel (notes/cockpit_hud_spec.md): steering wheel, nitro, money and fare timer,
  weapon icon and ammo, armour, hull %, heading strip, radar, target panel; F1/F3 show the side windows.
  Road traffic runs on the original's object system (notes/actors_spec.md): the 50-slot table and 20-slot
  street pool, the per-frame spawner and map-tag spawners, up to 10 ambient cars from ENEMY.ENC driving the
  COLLDAT road network with lanes and junction turns, wrecks/parked/flying tag vehicles, 16-view sprites,
  collisions with the cab (momentum exchange, knockback, spin, damage) and radar blips.
  Pedestrians (actors_spec §5): up to 10 ambient peds (standers, pavement walkers that cross the street now
  and then, street walkers that wander, dodge and flee in the park), the ped map tags (corpses, gunmen, manhole
  and lurking throwers, the dropper/jumper generators) and the waiting fares, which wave and show green on the
  radar, and hail the cab when it drives into their cell. 8-view, 4-phase walk cycles from the zone's
  PEDH/PEDK/PEDL sprites; running a ped over (or a car hitting one) throws it, drags it under or sends it flying,
  with screams and the death sequences that end in a corpse. Drivers bail out of wrecks.
  Weapons (notes/weapons_spec.md): the inventory and GAME.ENC records, all 17 player weapons with their
  cooldowns, ammo, sounds and cockpit firing animations (rail guns, shotgun, SHOCKER wave, fire belcher,
  flamethrower, CAN-MAN mortar, FISSION BOY, the four missiles, the four mine racks, the saw and the bumper
  charges) and the front machine gun; projectiles in the object table with the original's hit tests, the
  BLAMMOG explosions, impact puffs, debris, smoke, the white flash and burning wrecks; hit reactions,
  retaliation, out-of-control deaths and mine flips. The enemies fire back: tracer bursts, fireballs, straight
  and homing missiles, dropped and walking mines, the turret truck, the WCITY flyers' plasma shells, the
  peds' tracers and molotovs, rooftop molotov throwers and the trigger-zone turrets and missile guns; their
  hits cost armour and hull through the ENEMY.ENC damage table and splat the windscreen.
  Street hazards, bombers and launchers from the map tags, the fare and mission logic are not in yet.
  Sound: the 44 effects of the original (37 shipped) through a software mixer; the engine loop's pitch
  follows speed as in the original, and wall impacts and nitro play their effects.
- **F5: asset viewer.** ←/→ steps through assets (IMG, ZZZ and the FLI animations, which play), ↑/↓ pages sprite frames, Tab switches images/sprites.
  Every IMG, ZZZ and SPR file is shown with the palette the game uses for it.
- **F6: city viewer (free camera).** W/S move, A/D turn, Q/E strafe, R/F up/down, Shift goes faster, 1-6 switch city
  (CITY, KCITY, PCITY, JCITY, WCITY, SCITY). It uses the reimplemented renderer: the original's 7x7 cell
  ring order, per-block BSP built exactly like the game's MAKEBSP, affine wall columns, perspective floor
  spans, sky, map objects and the 16 depth-fog colour maps. See `../notes/renderer_spec.md`.

## Layout
| Path | Contents |
|---|---|
| `src/core/` | `Indexed8` framebuffer and blit, VGA `Palette` (stores 6-bit values like the game) |
| `src/assets/` | `GameData` (case-insensitive file access), `ByteReader`, decoders: `img` (GIF/IMAGEX LZW), `lzss` (+ ZZZ), `spr`, `city` (MAP, BLK, COLLDAT, per-level DAT) |
| `src/world/` | `Level` (one city's data), `BspBuilder` (MAKEBSP port), `Renderer`, fog `colormap`, fixed-point trig, `collision` (floor/roof heights, wall sweep) |
| `src/game/` | Gameplay: `Player` (cab physics, collisions, height), `ObjectSystem` (slots, street pool, spawner), vehicle AI (`vehicle_ai.cpp`), pedestrians (`peds.cpp`), the player's weapons (`weapons.cpp`), effects and explosions (`effects.cpp`), enemy weapons (`enemy_weapons.cpp`), `ActorArt` (vehicle, ped and weapon sprites, part tables), `Cockpit` (CAB.IMG composite, HUD gauges, firing animations, windscreen splats, side windows) |
| `src/viewer/` | Scenes: `AssetViewer`, `CityViewer`, `DriveScene`. Independent of SDL. |
| `src/audio/` | VOC samples, software `Mixer`, `SoundBank` (the game's effect table, engine loop) |
| `src/platform/` | SDL3 presentation (320x200 stretched to 4:3, pixel-art scaling) and audio output |
| `src/main.cpp` | SDL3 callback entry point, the same code for native and web |
| `tests/` | Dependency-free tests. Integration tests are pinned to the Python reference decoders. |
| `web/shell.html` | Emscripten page template |

Design rule: game logic and rendering go into the `quar_engine` library, which
has no SDL dependency. It draws into a 320x200 `Indexed8` and a `Palette`.
`src/platform/` only presents the frame and turns input into engine events, which keeps the engine testable.

## Roadmap
1. ~~Asset library + viewer~~
2. ~~City viewer: `.MAP`/`.BLK` loading, per-block BSP, far-to-near block renderer, free camera~~
   (not yet: moving geometry, the cockpit view mask; texture animation rate is a guess)
3. ~~Driving: cab physics and collisions, cockpit (`CAB.IMG`) and split-screen HUD~~
   (not yet: message ticker, passenger porthole, the side-view uzi, the game-over bullet holes)
4. ~~Object system and road traffic~~, ~~pedestrians~~, ~~weapons and enemy attacks~~, then fares (the hook
   is `ObjectSystem::fares()`) and missions (`.ENC`, `MISSIL*.IMG`; the kill counter hook is
   `kill_count_dec`), the overview map, street objects (hazards, bombers, launchers), the flying AI
5. Front end: menus, bay and shop screens (`.KPG`), ~~FLI playback~~, ~~sound effects (VOC)~~, CD music
