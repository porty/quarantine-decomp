#include "frontend/options_menu.h"

#include "assets/img.h"
#include "audio/sound_bank.h"

namespace q {
namespace {

constexpr int kItemX = 88;
constexpr int kItemY[OptionsMenu::kItems] = {8, 48, 82, 122, 163};  // words 0x864b0 + 2*item
constexpr int kSoundClick = 5;                                      // CLICKER.VOC

}  // namespace

OptionsMenu::OptionsMenu(const GameData& data, SoundBank* sound, bool in_game) : sound_(sound), in_game_(in_game) {
    // enabled: word 0x8e880 + 2*item; Resume and Save only in game.
    enabled_ = {true, in_game, true, in_game, true};
    cursor_ = in_game ? Resume : NewGame;
    if (data.exists("option.img")) {
        ImgFile img = decode_img(data.read("option.img"));
        background_ = std::move(img.pixels);
        pal_ = img.palette;
    }
    if (data.exists("optionc.spr")) glow_ = decode_spr(data.read("optionc.spr"), PixelOrder::Planar);
    fade_.start_in(pal_);
}

void OptionsMenu::move(int dir) {
    const int old = cursor_;
    int c = cursor_;
    do {
        c += dir;
        if (c < 0) c = 0;
        if (c >= kItems) c = kItems - 1;
    } while (!enabled_[static_cast<size_t>(c)] && c > 0 && c < kItems - 1);
    if (!enabled_[static_cast<size_t>(c)]) c = old;
    cursor_ = c;
    if (cursor_ != old && sound_) sound_->play(kSoundClick);
}

// options_menu_select 0x2ad04
void OptionsMenu::select() {
    if (fade_.active()) return;  // still fading in (the original's fade blocks)
    switch (cursor_) {
        case LoadGame:
        case SaveGame: choice_ = cursor_; break;  // save_load_menu: the caller's
        default:
            pending_ = cursor_;
            fading_out_ = true;
            fade_.start_out(pal_);
            if (!fade_.active()) { choice_ = pending_; pending_ = kNone; }
            break;
    }
}

void OptionsMenu::key_down(Key k) {
    if (fading_out_ || choice_ != kNone) return;
    switch (k) {
        case Key::Up: move(-1); break;
        case Key::Down: move(+1); break;
        case Key::Enter:
        case Key::Space: select(); break;
        default: break;
    }
}

void OptionsMenu::update(double dt) {
    clock_.advance(dt, [&](bool retrace, bool) {
        if (!retrace || !fade_.active()) return;
        if (!fade_.retrace() && fading_out_ && pending_ != kNone) {
            choice_ = pending_;
            pending_ = kNone;
        }
    });
}

void OptionsMenu::reshow() {
    fading_out_ = false;
    pending_ = choice_ = kNone;
    fade_.start_in(pal_);
    clock_.reset();
}

int OptionsMenu::take_choice() {
    const int c = choice_;
    choice_ = kNone;
    return c;
}

void OptionsMenu::render(Indexed8& screen, Palette& palette) const {
    screen = background_;
    const size_t f = static_cast<size_t>(cursor_);
    if (f < glow_.frames.size()) blit(screen, glow_.frames[f], kItemX, kItemY[cursor_], true);  // mx_blit_t
    palette = fade_.active() || fading_out_ ? fade_.shown() : pal_;
}

}  // namespace q
