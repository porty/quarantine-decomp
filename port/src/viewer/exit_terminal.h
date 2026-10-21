#pragma once
// The exit bay's terminal (baylink_exit_terminal 0x12d04, baylink_frame
// 0x12f94; notes/fares_missions_spec.md §4.2): type the zone's password to
// open the tunnel to the next zone. The password is compared as a prefix
// (baylink_check_password 0x13374); three failures throw the player out.
// Runs at 70 frames per second like the original's retrace loop.
// The BAYL0001/BAYLINK.KPG door animation before it and BAYL0033/
// BAYLKREV.KPG after it are DriveScene's (open_exit_terminal, close_terminal).

#include <array>
#include <string>

#include "assets/game_data.h"
#include "assets/spr.h"
#include "core/scene.h"
#include "game/ui_text.h"

namespace q {

// baylink_check_password: every character of the password must match the
// typed text at the same position; what follows it is ignored.
bool password_matches(const std::string& password, const std::string& typed);

class ExitTerminal : public Scene {
public:
    static constexpr double kFrameHz = 70.0;
    enum class Result { Running, Left, Granted };

    ExitTerminal(const GameData& data, const UiText& ui, int zone);

    void key_down(Key key) override;
    void char_input(char c) override;
    void update(const KeyState& keys, double dt) override;
    void render(Indexed8& screen, Palette& palette) override;
    bool captures_escape() const override { return true; }

    void step();  // one frame
    // The welcome text drawn before the terminal fades in (baylink_exit_terminal).
    void predraw();
    Result result() const { return result_; }
    int state() const { return state_; }
    int failures() const { return fails_; }
    std::vector<int> take_sounds() { std::vector<int> s; s.swap(sounds_); return s; }

private:
    void draw_text(const std::string& s, int x, int y);

    const UiText& ui_;
    int zone_ = 0;
    Indexed8 background_, canvas_;
    Palette pal_;
    SpriteBank font_;  // EFONT1.SPR
    std::array<char, 40> buf_{};  // text_input_buf 0x8e710 (39 characters and a NUL)
    int cursor_ = 0;
    int state_ = 0, timer_ = 60, fails_ = 0, blink_ = 0;
    Result result_ = Result::Running;
    bool k_enter_ = false, k_esc_ = false, k_any_ = false, k_back_ = false;
    std::string typed_;  // characters typed since the last frame
    double accumulator_ = 0;
    std::vector<int> sounds_;
};

}  // namespace q
