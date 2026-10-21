#pragma once
// The options menu (options_menu 0x2aa7c, notes/frontend_spec.md §2):
// OPTION.IMG with the selected item drawn glowing from OPTIONC.SPR. From the
// front end New Game, Load Game and Quit Game are enabled; in game also
// Resume (the default) and Save Game. Up/Down skip disabled items, Enter or
// Space selects. There is no Esc (in game, Resume is the way back).
//
// Keys act on presses (fixes B1, the presses the original's kbd_any_key
// call could eat). New Game, Resume and Quit fade the menu out and then
// report the choice; Load and Save report at once and leave the menu up for
// the save/load screen (frontend/save_menu.h), which fades it out.

#include <array>

#include "assets/game_data.h"
#include "assets/spr.h"
#include "core/fade.h"
#include "core/image.h"
#include "core/palette.h"
#include "core/retrace_clock.h"
#include "core/scene.h"

namespace q {

class SoundBank;

class OptionsMenu {
public:
    enum Item : int { NewGame, Resume, LoadGame, SaveGame, QuitGame, kItems };
    static constexpr int kNone = -1;

    OptionsMenu(const GameData& data, SoundBank* sound, bool in_game);

    void key_down(Key k);
    void update(double dt);
    void render(Indexed8& screen, Palette& palette) const;

    int cursor() const { return cursor_; }
    bool enabled(int item) const { return enabled_[static_cast<size_t>(item)]; }
    bool in_game() const { return in_game_; }
    bool fading() const { return fade_.active(); }
    // The chosen item once its transition is over (kNone until then); taking
    // it clears it. After a Load/Save choice the menu stays interactive.
    int take_choice();
    // Back from the save/load screen: OPTION.IMG fades in again, the cursor
    // where it was (save_load_menu's exit redraws the menu and fades it in).
    void reshow();
    // The menu's palette (OPTION.IMG's): Quit Game makes it the game palette.
    const Palette& palette() const { return pal_; }

private:
    void move(int dir);
    void select();

    SoundBank* sound_;
    bool in_game_;
    std::array<bool, kItems> enabled_{};
    int cursor_ = 0;
    Indexed8 background_{kScreenW, kScreenH};
    SpriteBank glow_;  // OPTIONC.SPR, planar, 5 frames
    Palette pal_;
    RetraceClock clock_;
    FadeRunner fade_;
    bool fading_out_ = false;
    int pending_ = kNone, choice_ = kNone;
};

}  // namespace q
