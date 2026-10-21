#pragma once
// The save/load screen (save_load_menu 0x46fc0, notes/frontend_spec.md §3):
// SAVESCR.IMG or LOADSCR.IMG, the five slots with their descriptions in
// SAVEFONT (font 0, plain and highlighted), two centred prompt lines in
// ASKFONT (font 1); prompts and advance widths come from SKIPIT.EXE (UiText).
//
// Load: Up/Down pick a slot, Enter asks "restore this game Y/N" (or says
// there is no game saved there), Y loads, Esc leaves. Save: Enter on a slot
// starts the description (A-Z, 0-9, space, Backspace; 17 characters at most,
// text_input_edit(0, 15)), Enter saves at once (no overwrite question, like
// the original), Esc cancels.
//
// Port changes: keys act on presses (B1); a missing slot file lists and acts
// as an empty slot (B3); a slot the port cannot load lists as CORRUPT SAVE
// and acts as an empty one; after a save "FILE SAVE SUCCESSFUL!" is shown
// until a key is pressed (B2: the original's countdown hid it and returned to
// the options menu after 30 frames); a failed write says SAVE FAILED.
//
// Timing: the screen runs at the 70 Hz retrace like the original's loop; the
// fades are the original's (the options menu fades out first).

#include <array>
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "assets/game_data.h"
#include "assets/spr.h"
#include "core/fade.h"
#include "core/image.h"
#include "core/palette.h"
#include "core/retrace_clock.h"
#include "core/scene.h"
#include "game/save_game.h"
#include "game/ui_text.h"

namespace q {

class SoundBank;

class SaveLoadMenu {
public:
    enum class Mode { Save, Load };              // word 0xa924a: 0 save, 1 load
    enum class Result { Running, Leave, Load };  // Load: the confirmed slot, after the fade-out
    struct Host {
        // The slot file's bytes (nullopt: no file).
        std::function<std::optional<std::vector<uint8_t>>(int slot)> read;
        // save_game: capture the game and write the slot; false on failure.
        std::function<bool(int slot, const std::string& description)> save;
    };

    // `prev` / `prev_palette`: the options menu as shown, faded out first.
    SaveLoadMenu(const GameData& data, const UiText& ui, SoundBank* sound, Mode mode, Host host, const Indexed8& prev,
                 const Palette& prev_palette);

    void key_down(Key k);
    void char_input(char c);
    void update(double dt);
    void retrace();  // one 70 Hz frame
    void render(Indexed8& screen, Palette& palette) const;

    Result result() const { return result_; }
    Mode mode() const { return mode_; }
    int slot() const { return slot_; }
    bool editing() const { return editing_; }
    bool confirming() const { return confirm_; }
    int message() const { return message_; }  // 7, 11, kFailed or 0
    bool busy() const { return phase_ != Phase::Run; }
    std::string input() const;                // the typed description
    const std::string& description(int slot) const { return desc_[static_cast<size_t>(slot)]; }
    const std::vector<uint8_t>& slot_file(int slot) const { return files_[static_cast<size_t>(slot)]; }
    save::SlotState slot_state(int slot) const { return state_[static_cast<size_t>(slot)]; }

    static constexpr int kFailed = -1;  // port message: the write failed

private:
    enum class Phase { FadePrev, FadeIn, Run, FadeOut, Done };
    void read_slot(int i);  // read_save_descriptions(i)
    void move(int dir);
    void input_clear();     // text_input_clear 0x13344
    void leave(Result r);
    void click() const;
    void draw_text(Indexed8& dst, const std::string& s, int x, int y, bool highlight, int font) const;
    int text_width(const std::string& s, int font) const;
    void draw_prompts(Indexed8& dst) const;

    const UiText& ui_;
    SoundBank* sound_;
    Mode mode_;
    Host host_;
    Indexed8 prev_;
    Palette prev_pal_;
    Indexed8 background_{kScreenW, kScreenH};
    Palette pal_;
    SpriteBank font_[2];  // SAVEFONT (120 frames), ASKFONT (59)
    std::array<std::string, save::kSlots> desc_;
    std::array<std::vector<uint8_t>, save::kSlots> files_;
    std::array<save::SlotState, save::kSlots> state_{};
    Phase phase_ = Phase::FadePrev;
    Result result_ = Result::Running, pending_ = Result::Running;
    FadeRunner fade_;
    RetraceClock clock_;
    int slot_ = 0;           // word 0xa924e
    bool editing_ = false;   // word 0xa9250
    bool confirm_ = false;   // word 0xa9252
    int message_ = 0;        // word 0xa924c
    int countdown_ = 0;      // word 0xa9254 (port: 1 shows "saving", 2 saves)
    bool leave_after_message_ = false;
    std::array<char, save::kDescLen> buf_{};  // text_input_buf 0x8e710
    int cursor_ = 0;         // word 0x8e73e
    int blink_ = 0;          // word 0x8e746
};

}  // namespace q
