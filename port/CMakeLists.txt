cmake_minimum_required(VERSION 3.24)
project(quarantine LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(QUAR_BUILD_TESTS "Build unit/integration tests" ON)
# Web builds only: directory of original game files to bundle into the .data
# package for local development. Never publish a build made with this set.
set(QUAR_WEB_DATA_DIR "" CACHE PATH "Game data to preload into web builds (dev only)")

if(MSVC)
  set(QUAR_WARNINGS /W4)
else()
  set(QUAR_WARNINGS -Wall -Wextra -Wpedantic -Wshadow -Wconversion -Wno-sign-conversion)
endif()

# ---------------------------------------------------------------------------
# Engine library: everything that does not touch SDL. Testable on its own.
add_library(quar_engine STATIC
  src/assets/city.cpp
  src/assets/economy.cpp
  src/assets/enemy_enc.cpp
  src/assets/exe_image.cpp
  src/assets/fare_text.cpp
  src/assets/fli.cpp
  src/assets/game_data.cpp
  src/assets/img.cpp
  src/assets/kpg.cpp
  src/assets/lzss.cpp
  src/assets/spr.cpp
  src/assets/voc.cpp
  src/audio/mixer.cpp
  src/audio/sound_bank.cpp
  src/core/config.cpp
  src/core/fade.cpp
  src/core/palette.cpp
  src/frontend/game_flow.cpp
  src/frontend/options_menu.cpp
  src/frontend/save_menu.cpp
  src/frontend/save_slots.cpp
  src/frontend/scripts.cpp
  src/frontend/sequence.cpp
  src/frontend/story_scroller.cpp
  src/game/actor_art.cpp
  src/game/cockpit.cpp
  src/game/effects.cpp
  src/game/enemy_weapons.cpp
  src/game/street_objects.cpp
  src/game/fares.cpp
  src/game/game_state.cpp
  src/game/mission_actors.cpp
  src/game/missions.cpp
  src/game/objects.cpp
  src/game/peds.cpp
  src/game/player.cpp
  src/game/save_game.cpp
  src/game/shop.cpp
  src/game/ui_text.cpp
  src/game/vehicle_ai.cpp
  src/game/weapons.cpp
  src/viewer/asset_viewer.cpp
  src/viewer/bay_scene.cpp
  src/viewer/city_viewer.cpp
  src/viewer/drive_scene.cpp
  src/viewer/exit_terminal.cpp
  src/viewer/map_screen.cpp
  src/world/anim.cpp
  src/world/bsp.cpp
  src/world/colormap.cpp
  src/world/collision.cpp
  src/world/level.cpp
  src/world/renderer.cpp
)
target_include_directories(quar_engine PUBLIC src)
target_compile_options(quar_engine PRIVATE ${QUAR_WARNINGS})

# ---------------------------------------------------------------------------
# SDL3: system package natively, Emscripten port on the web.
if(EMSCRIPTEN)
  add_library(quar_sdl INTERFACE)
  target_compile_options(quar_sdl INTERFACE -sUSE_SDL=3)
  target_link_options(quar_sdl INTERFACE -sUSE_SDL=3)
else()
  find_package(SDL3 REQUIRED CONFIG)
  add_library(quar_sdl INTERFACE)
  target_link_libraries(quar_sdl INTERFACE SDL3::SDL3)
endif()

add_executable(quarantine
  src/main.cpp
  src/platform/sdl_audio.cpp
  src/platform/sdl_video.cpp
)
target_link_libraries(quarantine PRIVATE quar_engine quar_sdl)
target_compile_options(quarantine PRIVATE ${QUAR_WARNINGS})

if(EMSCRIPTEN)
  set_target_properties(quarantine PROPERTIES SUFFIX ".html")
  target_link_options(quarantine PRIVATE
    -sALLOW_MEMORY_GROWTH=1
    -sEXIT_RUNTIME=0
    -fexceptions
    -lidbfs.js
    --shell-file ${CMAKE_CURRENT_SOURCE_DIR}/web/shell.html
  )
  target_compile_options(quar_engine PRIVATE -fexceptions)
  target_compile_options(quarantine PRIVATE -fexceptions)
  if(QUAR_WEB_DATA_DIR)
    target_link_options(quarantine PRIVATE "--preload-file=${QUAR_WEB_DATA_DIR}@/data")
  endif()
endif()

# ---------------------------------------------------------------------------
if(QUAR_BUILD_TESTS AND NOT EMSCRIPTEN)
  enable_testing()
  add_executable(quar_tests
    tests/test_main.cpp
    tests/test_byte_reader.cpp
    tests/test_city.cpp
    tests/test_renderer.cpp
    tests/test_player.cpp
    tests/test_actors.cpp
    tests/test_peds.cpp
    tests/test_weapons.cpp
    tests/test_fares.cpp
    tests/test_audio.cpp
    tests/test_img.cpp
    tests/test_lzss.cpp
    tests/test_spr.cpp
    tests/test_game_files.cpp
    tests/test_frontend.cpp
    tests/test_bays.cpp
    tests/test_save_game.cpp
    tests/test_street_objects.cpp
    tests/test_flyers.cpp
  )
  target_link_libraries(quar_tests PRIVATE quar_engine)
  target_compile_options(quar_tests PRIVATE ${QUAR_WARNINGS})
  # Integration tests read the original files from here; they are skipped if absent.
  get_filename_component(QUAR_DEFAULT_DATA "${CMAKE_CURRENT_SOURCE_DIR}/../extracted/Q" ABSOLUTE)
  add_test(NAME quar_tests COMMAND quar_tests)
  set_tests_properties(quar_tests PROPERTIES ENVIRONMENT "QUARANTINE_DATA=${QUAR_DEFAULT_DATA}")
endif()
