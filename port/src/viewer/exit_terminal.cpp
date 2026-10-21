#include "viewer/exit_terminal.h"

#include <algorithm>

#include "assets/img.h"

namespace q {

bool password_matches(const std::string& password, const std::string& typed) {
    for (size_t i = 0; i < password.size(); ++i)
        if (i >= typed.size() || typed[i] != password[i]) return false;
    return true;
}

ExitTerminal::ExitTerminal(const GameData& data, const UiText& ui, int zone) : ui_(ui), zone_(zone) {
    if (data.exists("baylink.img")) {  // "tbaylink.img" + 1 in the original
        ImgFile img = decode_img(data.read("baylink.img"));
        background_ = img.pixels;
        pal_ = img.palette;
    } else {
        background_ = Indexed8(kScreenW, kScreenH);
    }
    canvas_ = background_;
    if (data.exists("efont1.spr")) font_ = decode_spr(data.read("efont1.spr"), PixelOrder::Planar);
    buf_.fill(' ');
    buf_[39] = 0;
}

void ExitTerminal::predraw() { draw_text(ui_.term_welcome, 64, 40); }

void ExitTerminal::key_down(Key key) {
    k_any_ = true;
    if (key == Key::Enter) k_enter_ = true;
    else if (key == Key::Escape) k_esc_ = true;
    else if (key == Key::Backspace) k_back_ = true;
}

void ExitTerminal::char_input(char c) {
    typed_.push_back(c);
    k_any_ = true;
}

// terminal_draw_text: EFONT1 page 0, 4 pixels a character, opaque.
void ExitTerminal::draw_text(const std::string& s, int x, int y) {
    for (char c : s) {
        const int f = static_cast<unsigned char>(c) - 0x20;
        if (f >= 0 && static_cast<size_t>(f) < font_.frames.size()) blit(canvas_, font_.frames[static_cast<size_t>(f)], x, y, false);
        x += 4;
    }
}

void ExitTerminal::step() {
    if (result_ != Result::Running) return;
    const std::string& password = ui_.password[static_cast<size_t>(std::clamp(zone_, 0, 4))];
    switch (state_) {
        case 0:
            draw_text(ui_.term_welcome, 64, 40);
            if (--timer_ < 1) { state_ = 1; fails_ = 0; }
            break;
        case 1: {
            draw_text(ui_.term_prompt, 64, 40);
            if (k_esc_) { k_esc_ = false; timer_ = 60; state_ = 2; }
            if (k_enter_) {
                k_enter_ = false;
                const std::string typed(buf_.data(), 39);
                // Without SKIPIT.EXE the port has no password to compare with.
                if (!password.empty() && password_matches(password, typed)) {
                    state_ = 4;
                    timer_ = 60;
                } else {
                    buf_.fill(' ');
                    buf_[39] = 0;
                    cursor_ = 0;
                    state_ = 3;
                    ++fails_;
                    timer_ = 180;
                }
            }
            // text_input_edit(0, 39): letters, digits and space, backspace; a click per key.
            for (char c : typed_) {
                if (state_ != 1) break;
                if (cursor_ < 39) buf_[static_cast<size_t>(cursor_)] = c;
                sounds_.push_back(5);
                if (cursor_ < 38) ++cursor_;
            }
            if (k_back_ && state_ == 1 && cursor_ > 0) {
                buf_[static_cast<size_t>(cursor_)] = ' ';
                --cursor_;
                buf_[static_cast<size_t>(cursor_)] = ' ';
                sounds_.push_back(5);
            }
            break;
        }
        case 2:
            draw_text(ui_.term_aborted, 64, 40);
            if (--timer_ < 1) result_ = Result::Left;
            break;
        case 3:
            draw_text(ui_.term_fail[static_cast<size_t>(std::clamp(fails_ - 1, 0, 2))], 64, 40);
            if (--timer_ > 0 && !k_any_) break;
            if (fails_ != 3) {
                state_ = 1;
                buf_.fill(' ');
                buf_[39] = 0;
                cursor_ = 0;
            } else {
                result_ = Result::Left;
            }
            break;
        case 4:
            draw_text(zone_ == 4 ? ui_.term_external : ui_.term_tunnel, 64, 40);
            if (--timer_ <= 0) result_ = Result::Granted;  // enter_scity
            break;
        default: break;
    }
    typed_.clear();
    k_back_ = false;
    k_any_ = false;
    draw_text(std::string(buf_.data(), 39), 64, 50);
    ++blink_;
    const int f = (blink_ & 0x10) == 0 ? 0x3b : 0x3e;
    if (static_cast<size_t>(f) < font_.frames.size()) blit(canvas_, font_.frames[static_cast<size_t>(f)], cursor_ * 4 + 64, 50, false);
}

void ExitTerminal::update(const KeyState&, double dt) {
    accumulator_ += dt;
    const double s = 1.0 / kFrameHz;
    while (accumulator_ >= s && result_ == Result::Running) {
        accumulator_ -= s;
        step();
    }
}

void ExitTerminal::render(Indexed8& screen, Palette& palette) {
    screen = canvas_;
    palette = pal_;
}

}  // namespace q
