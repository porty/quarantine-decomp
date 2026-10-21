#pragma once
// quarantine.ini (notes/frontend_spec.md §8.3): display options, driving key
// remapping and skip_intro. The parser is SDL-free so it can be tested; the
// platform resolves key names (SDL_GetKeyFromName) and reads/writes the file.
//
//   [video] fullscreen = 0|1, aspect = 4:3|1:1, scale = N
//   [keys]  action = key name (see kDriveActions)
//   [game]  skip_intro = 0|1
//
// A missing file gives the defaults; unknown sections and keys are ignored
// (and reported in warnings), ';' and '#' start comments.

#include <array>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "core/scene.h"

namespace q {

// The remappable driving actions and the engine key each one produces. The
// defaults are the original's keys. Menu and shop keys are fixed (§8.3).
struct DriveAction {
    const char* name;
    Key key;
    const char* default_key;  // SDL key name
};
inline constexpr std::array<DriveAction, 17> kDriveActions{{
    {"accelerate", Key::Up, "Up"},
    {"brake", Key::Down, "Down"},
    {"left", Key::Left, "Left"},
    {"right", Key::Right, "Right"},
    {"fire", Key::Ctrl, "Left Ctrl"},
    {"cycle_weapon", Key::Alt, "Left Alt"},
    {"front_gun", Key::Space, "Space"},
    {"nitro", Key::Tab, "Tab"},
    {"jump", Key::Z, "Z"},
    {"look_left", Key::F1, "F1"},
    {"look_ahead", Key::F2, "F2"},
    {"look_right", Key::F3, "F3"},
    {"map", Key::M, "M"},
    {"eject", Key::E, "E"},
    {"next_target", Key::T, "T"},
    {"pause", Key::P, "P"},
    {"cd_track", Key::C, "C"},
}};

struct Config {
    bool fullscreen = false;
    bool square_pixels = false;  // aspect = 1:1 (integer scaling); default 4:3 like a CRT
    int scale = 3;               // initial window scale
    bool skip_intro = false;
    // [keys] entries for known actions, in file order (action, key name).
    std::vector<std::pair<std::string, std::string>> keys;
    std::vector<std::string> warnings;

    // The key name bound to an action: the file's, else the default.
    std::string key_name(std::string_view action) const;
};

Config parse_config(std::string_view text);

}  // namespace q
