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
QUARANTINE_DATA=../extracted/Q ./build/native-debug/quar_tests flyers   # only the tests whose name contains "flyers"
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
- `--drive N` (0-5): start a game in city N at once, without the front end (from the zone's start; SCITY: the debug start).
- `--skip-intro`: start at the options menu (also `skip_intro = 1` in the config file).
- `--debug`: development keys: F5/F6/F7 switch scenes, 1-6 switch city while driving. `--drive`, `--city` and `--show` turn them on too.
- `--city N` (0-5): start in the city viewer, optionally with `--camera x,y,z,heading` (world units; heading in degrees, 0 = +y).
- `--screenshot FILE.bmp`: render one frame headlessly and exit. Use `SDL_VIDEO_DRIVER=dummy` to run without a window.

Configuration: `quarantine.ini` in SDL's preference directory (`~/.local/share/GameTek/Quarantine/` on Linux).
Missing file or keys mean the defaults; see `../notes/frontend_spec.md` §8.3.
```
[video]
fullscreen = 0      ; 1 = start fullscreen (Alt+Enter or F11 toggles)
aspect = 4:3        ; 4:3 like a CRT, or 1:1 for square pixels at an integer scale
scale = 3           ; initial window scale
[keys]              ; driving actions only, SDL key names: accelerate brake left right fire cycle_weapon
accelerate = Up     ; front_gun nitro jump look_left look_ahead look_right map eject next_target pause cd_track
[game]
skip_intro = 0
save_dir =          ; where SAVE0..4.GAM live (default: the preference directory)
map_base =          ; the original's map heap address, once measured (0x... or decimal)
```

Saves: Save Game and Load Game in the options menu use the original's five slots and file format
(`SAVE0.GAM`..`SAVE4.GAM`, 7003 bytes, `../notes/save_format_spec.md`). They are kept in the preference
directory (`~/.local/share/GameTek/Quarantine/` on Linux; in the browser, IndexedDB). Set `save_dir` to the
original's game directory to share saves with it in both directions: names are matched case-insensitively and
empty slots get the original's "NO GAME SAVED" placeholder files, which the original needs. Paths cannot contain
`;` or `#` (they start comments). Until the original's map heap address is measured (`map_base`, see the spec
§2.4 and §8), a passenger picked up in the port cannot be dropped off after loading that save in the original.

## Current state
- **The front end** (`src/frontend`, notes/frontend_spec.md). Started without options the game runs like the
  original: the GameTek and Imagexcel logos (any key skips them), the title animation with its song, the
  slide show, INTRO.FLI and the scrolling prologue, looping until a key during the title; then the options
  menu (↑/↓, Enter or Space; New Game, Load Game and Quit Game, in game also Resume and Save Game). Save and
  Load show the original's slot screens (↑/↓ pick a slot, Enter; type a description of up to 17 letters,
  digits and spaces; Y/N to restore; Esc leaves); a loaded game starts paused. New Game shows the WAIT screen while the level loads, then "WELCOME TO
  QUARANTINE" until a key, the intro camera and the game. Esc while driving opens the menu (not in SCITY), P
  pauses. When the hull is gone: GAME OVER with the bullet holes, the "most wanted" folder and its "case
  closed" stamp, then the menu. Leaving the WHARF's tunnel plays the ending (END.FLI, the slides, the
  epilogue, the credits; Esc, Enter or Space skips a piece). Copy protection is skipped; CD music is not played.
- **F7: drive mode (development: a new game in zone 1 at once).** The cab with the original driving model (notes/driving_spec.md), simulated at
  the original's 38 Hz frame rate: ↑ throttle, ↓ brake/reverse, ←/→ steer, Ctrl fire (every frame while
  held), Alt next weapon (it also blocks steering for a frame), Space front machine gun, Tab nitro, Z jump,
  F1/F2/F3 look left/ahead/right, M the overview map, E drop the passenger (or throw the package or bomb),
  T the next gang member on the compass, P pause, 1-6 switch city (debug); Esc opens the options menu, except
  on the map, the exit terminal and in the shops, where it answers or leaves like the original's Esc. Walls, map objects (obj%d.dat), floor
  heights, gravity, lifts, water and bay doors are in. The view is through the cockpit (CAB.IMG) with
  the split-screen HUD panel (notes/cockpit_hud_spec.md): steering wheel, nitro, money and fare timer,
  weapon icon and ammo, armour, hull %, heading strip, radar, target panel with compass and distance, the
  message ticker and the passenger porthole; F1/F3 show the side windows (with the uzi
  in the window once it is bought: special type 2 or more).
  Road traffic runs on the original's object system (notes/actors_spec.md): the 50-slot table and 20-slot
  street pool, the per-frame spawner and map-tag spawners, up to 10 ambient cars from ENEMY.ENC driving the
  COLLDAT road network with lanes and junction turns, wrecks/parked/flying tag vehicles, 16-view sprites,
  collisions with the cab (momentum exchange, knockback, spin, damage) and radar blips.
  Pedestrians (actors_spec §5): up to 10 ambient peds (standers, pavement walkers that cross the street now
  and then, street walkers that wander, dodge and flee in the park), the ped map tags (corpses, gunmen, manhole
  and lurking throwers, the dropper/jumper generators) and the waiting fares. 8-view, 4-phase walk cycles from
  the zone's PEDH/PEDK/PEDL sprites; running a ped over (or a car hitting one) throws it, drags it under or sends
  it flying, with screams and the death sequences that end in a corpse. Drivers bail out of wrecks.
  Weapons (notes/weapons_spec.md): the inventory and GAME.ENC records, all 17 player weapons with their
  cooldowns, ammo, sounds and cockpit firing animations, the front machine gun; projectiles, explosions, impact
  puffs, debris, smoke, the white flash and burning wrecks; the enemies fire back (tracers, fireballs, missiles,
  mines, the turret truck, plasma shells and bolts, molotovs, the trigger-zone guns) through the ENEMY.ENC damage table.
  **Fares and missions** (notes/fares_missions_spec.md): a fare waves at its spot (map tags 60..63) and hails
  when the cab enters its cell; stopping there opens the **overview map** (the 640x400 KEMOMAP picture with the
  district highlighted, the bays, the cab and the destination, the panel with the passenger's lines typed one
  character per frame, DIST/FARE/TIME, the BODA portrait): Y (or Space/Esc) accepts, N declines. The destination
  is a fare spot 8..49 cells away; the fare is $ per cell from GAME.ENC, the time 30..39 s plus the zone's
  percentage; late costs $10 a second. Stopping in the destination cell pays $5 a map frame. The 4th hail of a
  zone, then every 2nd counted fare, is a mission from FARE<zone>.ENC with its MISSIL script: packages,
  bombs (E throws them; a bomb on target levels the block), gang jobs and hit cars (vehicles that roam or
  tail), the mad mob, zombies, football players and zoo, the toilets and the hover boss. Failing switches to
  the mission's B wording; the zone's last mission reveals the password and ends the fares. The exit bay's
  terminal takes the password (a prefix match, three attempts) and opens the SCITY tunnel; its exit lift leads
  to the next zone (1 → 2 → 0 → 3 → 4) through the WAIT screen. Hull 0 or drowning ends the game.
  All dialogue comes from the user's FARE*.ENC; the ticker, map labels, terminal texts and passwords are read
  from the user's SKIPIT.EXE at run time.
  **Bays** (notes/frontend_spec.md §5): driving into a repair or weapon bay door plays the door animation
  (BAYS.KPG), then the Repair Master or the Weapon King: F1..F6 (or ↑/↓) pick the category, ←/→ the item,
  Enter or Space buys (YES/NO with Enter/Esc), Esc leaves; on the owned weapon Enter buys ammo, and repairs and
  nitro take a quantity with ←/→ (held keys repeat). Prices come from GAME.ENC, the stock per zone from
  BSTOCK.ENC; entering recharges the battery for free. The exit bay's door animations (BAYLINK/BAYLKREV) play
  around the terminal. The battery (dry cells, alkaline, ni-cad) drains on hazard cells before the hull
  takes damage and recharges elsewhere; its digits flash white while draining.
  **Street objects** (actors_spec §6, `street_objects.cpp`): the map tags' spiked discs, hanging chain bombs,
  balloon bombs, burning drums (the cab and the vehicles push them; rolling into a wall or the cab they burst)
  and spike strips (two global phases that rise and fall with the clock), alone or in their two- and
  three-object combinations; the invisible missile launchers (tags 51/55) and the drones (tags 50/53) that fly
  down the road dropping walking mines. The cab and the vehicles set them off; shot or rammed they explode and
  come back when their cell is probed again.
  **Flyers** (actors_spec §4.10, weapons_spec §3.8): in PCITY and JCITY a spinner comes every 40 animation
  ticks (3.2 s) from 2048 units away while a street slot is free, sinks towards the cab, circles it firing
  plasma bolts that fall onto the windscreen (3 damage), and after 200 frames climbs away; the tag-48 flyers
  turn on the spot, aim at a near cab and fire; the blimps of the other zones bob, and WCITY's lob plasma
  shells. Walls, missiles and guns bring them down in an air burst; a missile hit or the cab sends them away.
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
| `src/core/` | `Indexed8` framebuffer and blit, VGA `Palette` (stores 6-bit values like the game), `Scene` and `Key`, `RetraceClock`, `PaletteFade` (the original's fades), `Config` (quarantine.ini parsing) |
| `src/assets/` | `GameData` (case-insensitive file access), `ByteReader`, decoders: `img` (GIF/IMAGEX LZW), `lzss` (+ ZZZ), `spr`, `city` (MAP, BLK, COLLDAT, per-level DAT), `fare_text` (FARE*.ENC, MISSIL*.IMG, BAY*.DAT), `kpg` (bay door delta animations), `exe_image` (the LE executable's data object) |
| `src/world/` | `Level` (one city's data), `BspBuilder` (MAKEBSP port), `Renderer`, fog `colormap`, fixed-point trig, `collision` (floor/roof heights, wall sweep) |
| `src/game/` | Gameplay: `Player` (cab physics, collisions, height), `ObjectSystem` (slots, street pool, spawner), vehicle AI (`vehicle_ai.cpp`), pedestrians (`peds.cpp`), the player's weapons (`weapons.cpp`), effects and explosions (`effects.cpp`), enemy weapons (`enemy_weapons.cpp`), the map-tag street objects (`street_objects.cpp`), `ActorArt` (vehicle, ped and weapon sprites, part tables), `Cockpit` (CAB.IMG composite, HUD gauges, firing animations, windscreen splats, side windows, ticker, porthole), `GameState` (the campaign's globals), `FareSystem` (fares, progression, the mission state machine: `fares.cpp`, `missions.cpp`; their actors: `mission_actors.cpp`), `Shop` (the shop rules, BSTOCK.ENC), `save_game` (the original's save image: capture and apply), `UiText` (strings read from SKIPIT.EXE) |
| `src/frontend/` | `GameFlow` (the top-level scene: attract, menu, level start, playing, game over, ending), `Sequence` (scripted screens on the 70 Hz retrace / 19 Hz tick clocks), `scripts` (the logos, title, slides, game over, WAIT and ending scripts), `StoryScroller`, `OptionsMenu`, `SaveLoadMenu` (the save/load screens), `SaveSlots` (the SAVEn.GAM files) |
| `src/viewer/` | Scenes: `AssetViewer`, `CityViewer`, `DriveScene` with its sub-scenes `MapScreen` (the overview map), `ExitTerminal` and `BayScene` (the repair and weapon shops, `ShopPainter`). Independent of SDL. |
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
3. ~~Driving: cab physics and collisions, cockpit (`CAB.IMG`) and split-screen HUD~~, ~~message ticker,
   passenger porthole~~, ~~the side-view uzi~~, ~~the game-over bullet holes~~
4. ~~Object system and road traffic~~, ~~pedestrians~~, ~~weapons and enemy attacks~~, ~~fares, missions, the
   overview map, the exit terminal and zone progression~~, ~~street objects (hazards, drones, launchers)~~,
   ~~the fog flash~~, ~~the flying AI~~
5. Front end: ~~menus~~, ~~bay and shop screens (`.KPG`)~~, ~~the ending~~, ~~save games~~ (the map heap address still to be measured in DOSBox), ~~FLI playback~~, ~~sound effects
   (VOC)~~, CD music
