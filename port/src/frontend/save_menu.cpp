#include "frontend/save_menu.h"

#include <algorithm>

#include "assets/img.h"
#include "audio/sound_bank.h"

namespace q {
namespace {

constexpr int kSoundClick = 5;             // CLICKER.VOC
constexpr int kGlyphs = 59;                // chars 0x20..0x5a per font page
constexpr int kBullet = 0x76, kBulletSel = 0x77;  // SAVEFONT bullets (20x18)
constexpr int kCursorHi = 0x3e, kCursorLo = 0x03;  // highlighted / plain '#'
constexpr int kPromptY1 = 170, kPromptY2 = 180;
constexpr int kTextX = 30;
int slot_y(int i) { return 44 + 23 * i; }
const char* const kCorrupt = "CORRUPT SAVE";  // port label (B3 / §4.6)
const char* const kSaveFailed = "SAVE FAILED";

}  // namespace

SaveLoadMenu::SaveLoadMenu(const GameData& data, const UiText& ui, SoundBank* sound, Mode mode, Host host,
                           const Indexed8& prev, const Palette& prev_palette)
    : ui_(ui), sound_(sound), mode_(mode), host_(std::move(host)), prev_(prev), prev_pal_(prev_palette) {
    const char* img = mode == Mode::Save ? "savescr.img" : "loadscr.img";
    if (data.exists(img)) {
        ImgFile f = decode_img(data.read(img));
        background_ = std::move(f.pixels);
        pal_ = f.palette;
    }
    // SAVEFONT / ASKFONT: loaded raw into the sprite pool and drawn with mx_blit (planar).
    if (data.exists("savefont.spr")) font_[0] = decode_spr(data.read("savefont.spr"), PixelOrder::Planar);
    if (data.exists("askfont.spr")) font_[1] = decode_spr(data.read("askfont.spr"), PixelOrder::Planar);
    for (int i = 0; i < save::kSlots; ++i) read_slot(i);
    input_clear();
    fade_.start_out(prev_pal_);  // pal_fade_out(screen palette): the options menu goes first
    if (!fade_.active()) {
        phase_ = Phase::FadeIn;
        fade_.start_in(pal_);
    }
}

void SaveLoadMenu::read_slot(int i) {
    const size_t k = static_cast<size_t>(i);
    std::optional<std::vector<uint8_t>> f = host_.read ? host_.read(i) : std::nullopt;
    files_[k] = f.value_or(std::vector<uint8_t>{});
    state_[k] = f ? save::classify(std::span<const uint8_t>(*f)) : save::SlotState::Missing;
    switch (state_[k]) {
        case save::SlotState::Valid:
        case save::SlotState::Empty: desc_[k] = save::slot_description(*f); break;
        case save::SlotState::Missing: {  // listed like the shipped placeholder (fixes B3)
            const auto e = save::empty_slot_file();
            desc_[k] = save::slot_description(e);
            break;
        }
        case save::SlotState::Corrupt: desc_[k] = kCorrupt; break;
    }
}

void SaveLoadMenu::input_clear() {
    buf_.fill(' ');
    buf_[save::kDescLen - 1] = 0;
    cursor_ = 0;
}

std::string SaveLoadMenu::input() const { return std::string(buf_.data(), static_cast<size_t>(save::kMaxDescChars)); }

void SaveLoadMenu::click() const {
    if (sound_) sound_->play(kSoundClick);
}

void SaveLoadMenu::move(int dir) {
    const int s = std::clamp(slot_ + dir, 0, save::kSlots - 1);
    if (s == slot_) return;
    slot_ = s;
    click();
}

void SaveLoadMenu::leave(Result r) {
    pending_ = r;
    phase_ = Phase::FadeOut;
    fade_.start_out(pal_);
    if (!fade_.active()) {
        phase_ = Phase::Done;
        result_ = r;
    }
}

// load_menu_input 0x471b4 / save_menu_input 0x47308
void SaveLoadMenu::key_down(Key k) {
    if (phase_ != Phase::Run) return;  // the fades block the original's loop
    if (message_ != 0) {               // kbd_any_key clears the message
        message_ = 0;
        if (leave_after_message_) leave(Result::Leave);
        return;
    }
    if (countdown_ != 0) return;
    if (mode_ == Mode::Load) {
        if (confirm_) {
            if (k == Key::Y) {
                click();
                confirm_ = false;
                leave(Result::Load);  // load_game; game_state = 3; pal_fade_out
            } else if (k == Key::N) {
                click();
                confirm_ = false;
            }
            return;
        }
        switch (k) {
            case Key::Enter:
                click();
                if (state_[static_cast<size_t>(slot_)] == save::SlotState::Valid) confirm_ = true;
                else message_ = 7;  // SORRY THERE IS NO GAME SAVED HERE
                break;
            case Key::Escape: leave(Result::Leave); break;
            case Key::Up: move(-1); break;
            case Key::Down: move(+1); break;
            default: break;
        }
        return;
    }
    if (editing_) {
        switch (k) {
            case Key::Enter:
                click();
                desc_[static_cast<size_t>(slot_)] = input() + std::string(save::kDescLen - save::kMaxDescChars, ' ');
                countdown_ = 1;
                editing_ = false;
                break;
            case Key::Escape:
                click();
                editing_ = false;
                read_slot(slot_);
                break;
            case Key::Backspace:  // text_input_edit: blank the cursor cell and the one before
                if (cursor_ > 0) {
                    buf_[static_cast<size_t>(cursor_)] = ' ';
                    --cursor_;
                    click();
                    buf_[static_cast<size_t>(cursor_)] = ' ';
                }
                break;
            default: break;  // characters arrive through char_input
        }
        return;
    }
    switch (k) {
        case Key::Enter:
            click();
            desc_[static_cast<size_t>(slot_)] = std::string(save::kDescLen, ' ');  // clear_save_descriptions(slot)
            input_clear();
            editing_ = true;
            break;
        case Key::Escape:
            click();
            leave(Result::Leave);
            break;
        case Key::Up: move(-1); break;
        case Key::Down: move(+1); break;
        default: break;
    }
}

// text_input_edit(0, 15) 0x13250: A-Z, 0-9 and space; the cursor stops at 16.
void SaveLoadMenu::char_input(char c) {
    if (phase_ != Phase::Run || !editing_ || message_ != 0) return;
    if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
    if (!((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == ' ')) return;
    buf_[static_cast<size_t>(cursor_)] = c;
    click();
    if (cursor_ <= save::kMaxDescChars - 2) ++cursor_;
}

void SaveLoadMenu::update(double dt) {
    clock_.advance(dt, [&](bool r, bool) {
        if (r) retrace();
    });
}

void SaveLoadMenu::retrace() {
    switch (phase_) {
        case Phase::FadePrev:
            if (!fade_.retrace()) {
                phase_ = Phase::FadeIn;
                fade_.start_in(pal_);
                if (!fade_.active()) phase_ = Phase::Run;
            }
            return;
        case Phase::FadeIn:
            if (!fade_.retrace()) phase_ = Phase::Run;
            return;
        case Phase::FadeOut:
            if (!fade_.retrace()) {
                phase_ = Phase::Done;
                result_ = pending_;
            }
            return;
        case Phase::Done: return;
        case Phase::Run: break;
    }
    if (editing_) ++blink_;  // save_menu_draw_slots counts its cursor draws
    if (countdown_ == 1) {   // this frame shows PLEASE WAIT / SAVING GAME TO DISK
        countdown_ = 2;
    } else if (countdown_ == 2) {  // save_game, then the message (B2 fixed)
        countdown_ = 0;
        const bool ok = host_.save && host_.save(slot_, input());
        message_ = ok ? 11 : kFailed;
        leave_after_message_ = true;
        read_slot(slot_);
    }
}

int SaveLoadMenu::text_width(const std::string& s, int font) const {
    int w = 0;
    const auto& adv = font == 0 ? ui_.savefont_adv : ui_.askfont_adv;
    for (char ch : s) {
        if (ch == 0) break;
        const int i = static_cast<unsigned char>(ch) - 0x20;
        if (i < 0 || i >= 60) continue;
        int a = adv[static_cast<size_t>(i)];
        if (a == 0 && i < static_cast<int>(font_[font].frames.size())) a = font_[font].frames[static_cast<size_t>(i)].w;
        w += a;
    }
    return w;
}

// copyprot_draw_text_line 0x474cc: opaque glyphs, frame highlight*59 + (c - 0x20),
// stopping after the character that takes x past 300.
void SaveLoadMenu::draw_text(Indexed8& dst, const std::string& s, int x, int y, bool highlight, int font) const {
    const SpriteBank& bank = font_[font];
    const auto& adv = font == 0 ? ui_.savefont_adv : ui_.askfont_adv;
    for (char ch : s) {
        if (ch == 0) return;
        const int i = static_cast<unsigned char>(ch) - 0x20;
        if (i < 0 || i >= 60) continue;
        const size_t f = static_cast<size_t>((highlight ? kGlyphs : 0) + i);
        int a = adv[static_cast<size_t>(i)];
        // ASKFONT has no '!': its frame is a 4x4 placeholder in colour 1. Only
        // FILE SAVE SUCCESSFUL! uses it, which the original never showed (B2).
        const bool placeholder = font == 1 && ch == '!';
        if (f < bank.frames.size() && !placeholder) {
            blit(dst, bank.frames[f], x, y, false);  // mx_blit
            if (a == 0) a = bank.frames[f].w;
        }
        x += a;
        if (x > 300) return;
    }
}

// save_menu_draw_prompts 0x4779c: first match wins.
void SaveLoadMenu::draw_prompts(Indexed8& dst) const {
    auto prompt = [&](int id) -> std::string {
        if (id == kFailed) return kSaveFailed;
        return id >= 0 && id < static_cast<int>(ui_.save_prompt.size()) ? ui_.save_prompt[static_cast<size_t>(id)] : "";
    };
    auto line = [&](const std::string& s, int y) { draw_text(dst, s, (kScreenW - text_width(s, 1)) / 2, y, false, 1); };
    line(prompt(0), kPromptY1);  // both lines erased first
    line(prompt(0), kPromptY2);
    int a = -1, b = -1;
    if (editing_) { a = 5; b = 10; }                      // PLEASE ENTER A BRIEF GAME DESCRIPTION / PRESS ESCAPE TO ABORT
    else if (phase_ == Phase::FadeOut && pending_ == Result::Load) {}  // load requested: nothing
    else if (countdown_ != 0) a = 9;                       // PLEASE WAIT / SAVING GAME TO DISK
    else if (message_ != 0) { a = message_; b = 8; }      // ... / PLEASE HIT ANY KEY TO CONTINUE
    else if (!confirm_) { a = 1; b = 2; }                  // UP/DOWN ARROW KEYS SELECT GAME / ENTER TO SELECT ...
    else a = mode_ == Mode::Save ? 6 : 3;                  // ... / RESTORE THIS GAME Y/N ?
    if (a != -1) line(prompt(a), kPromptY1);
    if (b != -1) line(prompt(b), kPromptY2);
}

void SaveLoadMenu::render(Indexed8& screen, Palette& palette) const {
    if (phase_ == Phase::FadePrev) {
        screen = prev_;
        palette = fade_.shown();
        return;
    }
    screen = background_;
    // save_menu_draw_slots 0x4756c
    for (int i = 0; i < save::kSlots; ++i) {
        const bool sel = i == slot_;
        const size_t bullet = static_cast<size_t>(sel ? kBulletSel : kBullet);
        if (bullet < font_[0].frames.size()) blit(screen, font_[0].frames[bullet], 12, 45 + 23 * i, false);
        if (editing_ && sel) {
            draw_text(screen, ui_.save_prompt[0], kTextX, slot_y(i), false, 0);
            const std::string typed(buf_.data());
            draw_text(screen, typed, kTextX, slot_y(i), true, 0);
            const size_t cur = static_cast<size_t>((blink_ & 8) == 0 ? kCursorHi : kCursorLo);
            const int x = 28 + text_width(typed.substr(0, static_cast<size_t>(cursor_)), 0);  // text_input_width 0x47c0c
            if (cur < font_[0].frames.size()) blit(screen, font_[0].frames[cur], x, slot_y(i), false);
        } else {
            draw_text(screen, desc_[static_cast<size_t>(i)], kTextX, slot_y(i), sel, 0);
        }
    }
    draw_prompts(screen);
    palette = phase_ == Phase::Run ? pal_ : fade_.shown();
}

}  // namespace q
