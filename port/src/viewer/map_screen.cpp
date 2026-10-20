#include "viewer/map_screen.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

#include "assets/lzss.h"
#include "world/fixed.h"

namespace q {
namespace {

constexpr int kFontPage = 59;      // MAPICONS: 59 glyphs per font page
constexpr int kFrameCabArrow = 120;
constexpr int kFrameBay = 0x7f;    // + bay type
constexpr int kFrameCursor = 135;
constexpr int kFrameMarker = 137;
constexpr int kSkip = 0x1a5e0;     // the frame count that ends every wait
// District highlight (0x8c730 ranges per zone, 0x8c744 colours).
constexpr int kHighlight[5][2] = {{230, 236}, {224, 230}, {236, 242}, {242, 248}, {248, 254}};
constexpr int kHighlightRgb[6][3] = {{17, 25, 20}, {23, 31, 22}, {0, 19, 48}, {5, 38, 0}, {36, 22, 0}, {0, 23, 33}};
constexpr int kArrowDir[8] = {4, 3, 2, 1, 0, 7, 6, 5};  // 0x8c768

}  // namespace

// ---------------------------------------------------------------------------
// The passenger's picture

const SpriteBank& BodaArt::bank(int n) {
    static const SpriteBank empty;
    if (n < 1 || n > 102) return empty;
    if (banks_.size() < 103) banks_.resize(103);
    auto& b = banks_[static_cast<size_t>(n)];
    if (!b) {
        b = std::make_unique<SpriteBank>();
        const std::string name = "boda" + std::to_string(n) + ".spr";
        if (data_.exists(name)) *b = decode_spr(data_.read(name), PixelOrder::Planar);
    }
    return *b;
}

// boda_draw 0x44ee0: the body, head, face, then the optional layers and the
// top, all with the same frame (the body pose), transparent.
void BodaArt::draw(Indexed8& dst, const PassengerLook& l, int x, int y) {
    auto layer = [&](int n) {
        const SpriteBank& b = bank(n);
        if (l.body >= 0 && static_cast<size_t>(l.body) < b.frames.size()) blit(dst, b.frames[static_cast<size_t>(l.body)], x, y, true);
    };
    layer(1);
    layer(l.head + 2);
    layer(l.face + 18);
    if (l.hair >= 0) layer(l.hair + 63);
    if (l.extra >= 0) layer(l.extra + 77);
    if (l.hat >= 0) layer(l.hat + 83);
    layer(l.top + 96);
}

Indexed8 build_porthole_portrait(BodaArt& boda, const PassengerLook& look, const Palette& pal) {
    Indexed8 page(64, 160);  // VRAM page 0, cleared
    boda.draw(page, look, 0, 0);
    Indexed8 out(40, 45);
    for (int y = 0; y < 45; ++y)
        for (int x = 0; x < 40; ++x) {  // vga640_grab_rect 0x4f734 from x 8
            const size_t c = page.at(8 + x, y);
            const int lum = (pal.vga[c * 3] + pal.vga[c * 3 + 1] + pal.vga[c * 3 + 2]) / 6;
            out.at(x, y) = static_cast<uint8_t>(79 - std::min(31, lum));
        }
    return out;
}

// ---------------------------------------------------------------------------
// Entry (§2.1)

MapScreen::MapScreen(const GameData& data, FareSystem& fares, BodaArt& boda, const CabState& cab, int mode)
    : data_(data), fares_(fares), game_(fares.game()), boda_(boda), cab_(cab), mode_(mode) {
    result_ = fares_.map_enter(mode, cab);
    // KEMOMAP1..4: the quadrants of the 640x400 picture (all four set the palette).
    for (int q = 0; q < 4; ++q) {
        const std::string name = "kemomap" + std::to_string(q + 1) + ".zzz";
        if (!data.exists(name)) continue;
        ZzzFile z = decode_zzz(data.read(name));
        blit(vram_, z.pixels, (q & 1) * 320, (q >> 1) * 200, false);
        pal_ = z.palette;
    }
    const int zone = std::clamp(game_.zone, 0, 4);
    for (int i = kHighlight[zone][0]; i < kHighlight[zone][1]; ++i)
        for (int c = 0; c < 3; ++c)
            pal_.vga[static_cast<size_t>(i * 3 + c)] = static_cast<uint8_t>(kHighlightRgb[i - kHighlight[zone][0]][c]);
    if (mode_ == 0) {  // jump to the cab at once
        mode_ = 1;
        scroll_to(map_x(cab_.x), map_y(cab_.y));
        mode_ = 0;
    }
    if (data.exists("mapicons.spr")) icons_ = decode_spr(data.read("mapicons.spr"), PixelOrder::Planar);
    const std::string bay = "bay" + std::to_string(zone) + ".dat";
    if (game_.zone < 5 && data.exists(bay)) bays_ = parse_bay_dat(data.read(bay));
    for (const BayRecord& b : bays_)
        if (b.type < 5) blit640(kFrameBay + b.type, b.gx / 256 + 2, b.gy / 256 + 2, false);
    const UiText& ui = fares_.ui();
    if (game_.map_dialog_state == 2) {  // the question
        text(ui.yes_hi, 1, 190, 9);
        text(ui.yes_lo, 0, text_x_, text_y_);
        text(ui.no_hi, 1, 190, 19);
        text(ui.no_lo, 0, text_x_, text_y_);
    }
    draw_frame();
    if (result_ >= 0) draw_passenger();
}

int MapScreen::map_x(int world_x) const { return world_x / 256 + zone_offset(game_.zone).x; }
int MapScreen::map_y(int world_y) const { return world_y / 256 + zone_offset(game_.zone).y; }

// The midpoint of the cab and the destination, clamped (§1.9); the portrait
// right of it and, for the object jobs, the PACK picture left of it.
void MapScreen::draw_passenger() {
    const ZoneOffset off = zone_offset(game_.zone);
    int mx = (game_.fare_dest_gx / 256 + cab_.x / 256 + off.x) >> 1;
    int my = (game_.fare_dest_gy / 256 + cab_.y / 256 + off.y) >> 1;
    if (mx - 160 > 319) mx = 479;
    if (mx - 160 < 0) scroll_x_ = 160;  // BUG kept (quirk 8): the scroll, not the portrait
    if (my - 90 < 60) my = 150;
    if (my - 90 > 280) my = 370;
    boda_.draw(vram_, game_.look, mx + 90, my - 90);
    const int t = game_.mission_type;
    if (game_.map_dialog_state == 2 && (t == 11 || t == 5 || t == 7) && !fares_.pack().frames.empty())
        blit(vram_, fares_.pack().frames[0], mx - 50, my - 90, true);
}

// ---------------------------------------------------------------------------
// Drawing helpers

void MapScreen::copy_rect(int sx, int sy, int w, int h, int dx, int dy) {
    Indexed8 buf(std::max(0, w), std::max(0, h));
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
            if (sx + x >= 0 && sx + x < vram_.w && sy + y >= 0 && sy + y < vram_.h) buf.at(x, y) = vram_.at(sx + x, sy + y);
    blit(vram_, buf, dx, dy, false);
}

void MapScreen::blit640(int frame, int x, int y, bool transparent) {
    if (frame < 0 || static_cast<size_t>(frame) >= icons_.frames.size()) return;
    blit(vram_, icons_.frames[static_cast<size_t>(frame)], x, y, transparent);
}

void MapScreen::text(const std::string& s, int page, int x, int y) {
    text_x_ = x;
    text_y_ = y;
    for (char c : s) {
        if (c == '#') {
            text_y_ += 7;
            text_x_ = x;
            continue;
        }
        blit640(static_cast<unsigned char>(c) - 0x20 + page * kFontPage, text_x_, text_y_, true);
        text_x_ += 4;
    }
}

void MapScreen::start_typewriter(const std::string* s, int skip) {
    tw_str_ = s;
    tw_pos_ = static_cast<size_t>(std::max(0, skip));
    tw_line_x_ = tw_x_ = text_x_;
    tw_y_ = text_y_;
    tw_col_ = 0;
}

// fare_text_typewriter_step 0x4fdd8: one character per map frame, words
// wrapped at 28 columns (the space before a wrapped word is dropped).
void MapScreen::typewriter_step() {
    if (!tw_str_) return;
    const std::string& s = *tw_str_;
    if (tw_pos_ >= s.size()) { tw_str_ = nullptr; return; }
    const char c = s[tw_pos_];
    int x = tw_x_;
    if (c == ' ' || c == '#') {
        int len = 0;
        for (size_t k = tw_pos_ + 1; k < s.size() && s[k] != ' '; ++k) ++len;
        if (tw_col_ + len > 28) {
            ++tw_pos_;
            tw_col_ = 0;
            tw_y_ += 7;
            x = tw_line_x_;
        }
    }
    ++tw_col_;
    if (tw_pos_ < s.size()) blit640(static_cast<unsigned char>(s[tw_pos_]) - 0x20, x, tw_y_, true);
    tw_x_ = x + 4;
    ++tw_pos_;
}

// map_scroll_to 0x4fc48: browse mode creeps 1 px per frame, mode 1 jumps.
void MapScreen::scroll_to(int px, int py) {
    if (mode_ == 0) {
        if (scroll_x_ + 160 < px && scroll_x_ < 319) ++scroll_x_;
        else if (px < scroll_x_ + 160 && scroll_x_ > 0) --scroll_x_;
        if (scroll_y_ + 100 < py && scroll_y_ < 239) ++scroll_y_;
        else if (py < scroll_y_ + 100 && scroll_y_ > 40) --scroll_y_;
        return;
    }
    scroll_x_ = std::clamp(px - 160, 0, 319);
    scroll_y_ = std::clamp(py - 100, 50, 239);
}

// ---------------------------------------------------------------------------
// Input (map_input 0x51538, map_select_icon_dir 0x517d4)

void MapScreen::key_down(Key key) {
    switch (key) {
        case Key::Up: k_up_ = true; break;
        case Key::Down: k_down_ = true; break;
        case Key::Left: k_left_ = true; break;
        case Key::Right: k_right_ = true; break;
        case Key::Y: k_y_ = true; break;
        case Key::N: k_n_ = true; break;
        case Key::Space: k_space_ = true; break;
        case Key::Escape: k_esc_ = true; break;
        default: break;
    }
}

int MapScreen::map_input(int frame) {
    GameState& g = game_;
    if (mode_ == 0 && !g.passenger) {
        Key dir = Key::Count;
        if (k_up_) { k_up_ = false; dir = Key::Up; }
        else if (k_down_) { k_down_ = false; dir = Key::Down; }
        else if (k_left_) { k_left_ = false; dir = Key::Left; }
        else if (k_right_) { k_right_ = false; dir = Key::Right; }
        if (dir != Key::Count) select_icon(dir);
    }
    if (g.map_dialog_state == 2 && g.map_answer >= 0 && g.map_answer != 7 && g.map_answer != 8) {
        if (k_y_ || k_space_ || k_esc_) {
            g.map_answer = 7;
            k_y_ = k_space_ = k_esc_ = false;
            frame = 0;
            redraw_ = 1;
        }
        if (k_n_) {
            g.map_answer = 8;
            frame = 0;
            k_n_ = false;
            redraw_ = 1;
        }
    }
    return frame;
}

void MapScreen::select_icon(Key dir) {
    const ZoneOffset off = zone_offset(game_.zone);
    const int cx = selected_ >= 0 ? bays_[static_cast<size_t>(selected_)].gx : cab_.x + off.x * 256;
    const int cy = selected_ >= 0 ? bays_[static_cast<size_t>(selected_)].gy : cab_.y + off.y * 256;
    int best = -1, best_d = 0x7fff0000;
    for (size_t i = 0; i < bays_.size(); ++i) {
        const BayRecord& b = bays_[i];
        if (b.type == 0 || static_cast<int>(i) == selected_) continue;
        const int dx = (b.gx - cx) >> 9, dy = (b.gy - cy) >> 9;
        const int a = atan2_deg(dx, dy);  // 0 = +x, 90 = +y
        bool ok = false;
        switch (dir) {
            case Key::Up: ok = a > 224 && a <= 315; break;
            case Key::Left: ok = a > 134 && a <= 225; break;
            case Key::Right: ok = a >= 315 || a <= 45; break;
            default: ok = a > 44 && a <= 135; break;
        }
        const int d = dx * dx + dy * dy;
        if (ok && d < best_d) { best = static_cast<int>(i); best_d = d; }
    }
    if (best < 0) return;
    redraw_ = 2;
    const BayRecord& b = bays_[static_cast<size_t>(best)];
    game_.map_dest_gx = b.gx;
    game_.map_dest_gy = b.gy;
    game_.target_kind = b.type == 2 ? 4 : b.type;  // the compass points at it afterwards
    selected_ = best;
}

// ---------------------------------------------------------------------------
// One frame

void MapScreen::draw_frame() {
    GameState& g = game_;
    const int cab_px = map_x(cab_.x), cab_py = map_y(cab_.y);
    const int dir = ((cab_.heading16 >> 4) + 22) % 359 / 45;
    blit640(kFrameCabArrow + kArrowDir[std::clamp(dir, 0, 7)], cab_px, cab_py, true);
    int sx = cab_px, sy = cab_py;
    if (selected_ >= 0) {
        sx = bays_[static_cast<size_t>(selected_)].gx / 256;
        sy = bays_[static_cast<size_t>(selected_)].gy / 256;
    }
    if (redraw_ != 0) {  // the cursor: restore the old 20x20 background, save the new one
        if (cursor_saved_) blit(vram_, cursor_bg_, cursor_x_, cursor_y_, false);
        cursor_x_ = sx - 3;
        cursor_y_ = sy - 3;
        for (int y = 0; y < 20; ++y)
            for (int x = 0; x < 20; ++x) {
                const int vx = cursor_x_ + x, vy = cursor_y_ + y;
                cursor_bg_.at(x, y) = (vx >= 0 && vy >= 0 && vx < vram_.w && vy < vram_.h) ? vram_.at(vx, vy) : 0;
            }
        blit640(kFrameCursor, cursor_x_, cursor_y_, true);
        cursor_saved_ = true;
    }
    draw_panel();
    if (mode_ == 0) {
        scroll_to(sx, sy);
    } else {
        const ZoneOffset off = zone_offset(g.zone);
        scroll_to((g.fare_dest_gx / 256 + cab_.x / 256 + off.x) >> 1, (g.fare_dest_gy / 256 + cab_.y / 256 + off.y) >> 1);
    }
    const int st = g.map_dialog_state;
    if (st != 3 && st != 6 && st != 9 && g.passenger) {  // the destination marker
        if (g.mission_type != 1) g.mission_target_obj = -1;  // (quirk 4: also for the FLY BOSS)
        int tx = map_x(g.target_x), ty = map_y(g.target_y);
        if (g.mission_target_obj >= 0 && fares_.objects()) {
            tx = map_x(fares_.objects()->obj(g.mission_target_obj).x);
            ty = map_y(fares_.objects()->obj(g.mission_target_obj).y);
        }
        blit640(kFrameMarker, tx - 16, ty, true);
        const UiText& ui = fares_.ui();
        const int t = g.mission_type;
        if (t == 1 || t == 12 || t == 5) text(ui.map_target, 0, tx - 76, ty + 16);
        else if (t == 3) text(ui.map_group, 0, tx - 76, ty + 16);
        else if (t == 4) text(ui.map_human, 0, tx - 100, ty + 16);
        else text(ui.map_dropoff, 0, tx - 68, ty + 16);
        if (t == 2) {
            const int px = g.missil.x1() * 512 / 256 + zone_offset(g.zone).x;
            const int py = g.missil.y1() * 512 / 256 + zone_offset(g.zone).y;
            blit640(kFrameMarker, px - 16, py, true);
            text(ui.map_target_dest, 0, px - 100, py + 16);
        }
    }
    redraw_ = 0;
}

void MapScreen::draw_panel() {
    GameState& g = game_;
    const UiText& ui = fares_.ui();
    auto blank_text_window = [&] { copy_rect(516, 0, 120, 32, 52, 4); };
    if (redraw_ != 0) {  // cash
        if (redraw_ == 3) redraw_ = 0;
        copy_rect(528, 0, 24, 7, 8, 19);
        text(format_ints(ui.map_cash_fmt, {g.cash}), 1, 8, 20);
    }
    if (redraw_ != 0) {
        slide_ = 140;
        copy_rect(516, 0, 120, 32, 320, 4);  // clear the two scratch strips
        copy_rect(516, 0, 120, 32, 448, 0);
        const int st = g.map_dialog_state, t = g.mission_type;
        auto typed = [&](const std::string& s, int skip = 0) {
            if (redraw_ != 2 && tw_str_ != &s) {
                text_x_ = 52;
                text_y_ = 5;
                start_typewriter(&s, skip);
            }
        };
        if (selected_ < 0 && mode_ == 0 && !g.passenger) {
            text(ui.map_current, 0, 320, 5);
        } else if (st == 2 && g.map_answer >= 0) {
            if (redraw_ != 2) blank_text_window();
            if (g.map_answer == 0) {
                typed(g.strings.s[0], t != 0 ? 2 : 0);  // a mission's two code characters are skipped
            } else {
                copy_rect(528, 0, 20, 26, 190, 9);  // the YES/NO prompt goes
                typed(g.strings.s[g.map_answer == 7 ? 2 : 1]);
            }
            slide_ = 0;
            if (g.map_answer != 8) {  // DIST and FARE, printed off screen and revealed
                text(format_ints(ui.map_km_fmt, {g.fare_distance / 10, g.fare_distance % 10}), 1, 448, 5);
                text(format_ints(ui.map_cash_fmt, {g.fare_value}), 1, 448, 12);
            }
            reveal_ = 24;
        } else if ((t == 5 || t == 11) && st != 9) {
            blank_text_window();
            if (mode_ == 0) typed(ui.map_parcel);
            else if (g.drop_result == 2) typed(g.strings.s[4]);
            else {
                if (g.drop_result > 3) g.fare_value = 0;
                typed(g.strings.s[5]);
            }
            slide_ = 0;
        } else if (st == 3 || st == 6 || st == 4) {
            blank_text_window();
            typed(g.strings.s[st == 3 ? 4 : st == 6 ? 5 : 3]);
            slide_ = 0;
        } else if (mode_ == 0 && selected_ >= 0) {  // a bay: its name, district and distance
            const BayRecord& b = bays_[static_cast<size_t>(selected_)];
            const ZoneOffset off = zone_offset(g.zone);
            text(b.type >= 1 && b.type <= 3 ? ui.place[static_cast<size_t>(b.type)] : std::string(), 0, 320, 5);
            text(b.zone >= 0 && b.zone < 6 ? ui.district[static_cast<size_t>(b.zone)] : std::string(), 0, 320, 13);
            const int dx = (b.gx - off.x * 256) / 512 - cab_.x / 512, dy = (b.gy - off.y * 256) / 512 - cab_.y / 512;
            const int d = static_cast<int>(std::sqrt(static_cast<double>(dx * dx + dy * dy)));
            text(format_ints(ui.map_rel_fmt, {d / 100, d % 100}), 0, 320, 21);  // cells / 100 (quirk 7)
        }
    }
    if (redraw_ == 2) reveal_ = 0;
    if (slide_ != 0) {  // the place text slides in from x 136 to 48
        slide_ -= 4;
        copy_rect(320, 4, 140 - slide_, 32, slide_, 4);
        if (slide_ < 52) slide_ = 0;
    }
    if (reveal_ != 0 && slide_ == 0) {
        reveal_ -= 2;
        copy_rect(448, 4, 24, 24 - reveal_, 246, reveal_ + 9);
    }
    if (g.map_answer != 8 && reveal_ == 0 && slide_ == 0 && g.map_dialog_state != 4 && (selected_ >= 0 || mode_ != 0)) {
        const int t = g.fare_limit - g.fare_elapsed, m = std::abs(t % 60);
        copy_rect(480, 0, 20, 8, 448, 16);
        text(format_ints(m < 10 ? ui.map_time0_fmt : ui.map_time_fmt, {t / 60, m}), 1, 448, 16);
        copy_rect(448, 16, 20, 5, 246, 25);  // (shows the last fare's stale timer in browse mode: quirk)
    }
}

void MapScreen::step() {
    if (done_) return;
    GameState& g = game_;
    frame_ = map_input(frame_) + 1;
    typewriter_step();
    draw_frame();
    const int st = g.map_dialog_state, ans = g.map_answer;
    if ((st != 2 || ans < 0 || ans == 7 || ans == 8) && (k_space_ || k_esc_)) {
        if ((st == 3 || st == 6) && result_ >= 0) {
            if (g.fares_field >= 20 || st == 2 || mode_ == 0 || frame_ > 300) frame_ = kSkip;
        } else if (g.fares_field < 20 && st != 2 && mode_ != 0) {
            if (frame_ > 300) frame_ = kSkip;  // the password text cannot be skipped at first
        } else {
            frame_ = kSkip;
            g.screen_request = 0;
        }
        k_space_ = k_esc_ = false;
    }
    if (st == 3 || st == 6) {
        const int before = g.fare_value;
        if (fares_.map_payment_step(frame_, mode_)) redraw_ = 1;
        else if (g.fare_value != before) redraw_ = 3;
    }
    if ((g.map_answer == 7 || g.map_answer == 8) && frame_ > 420) {
        fares_.map_execute_answer();
        redraw_ = 1;
    }
    if (g.screen_request == 0) leave();
}

void MapScreen::leave() {
    fares_.map_leave();
    done_ = true;
}

void MapScreen::update(const KeyState&, double dt) {
    accumulator_ += dt;
    const double step_s = 1.0 / kFrameHz;
    while (accumulator_ >= step_s && !done_) {
        accumulator_ -= step_s;
        step();
    }
}

void MapScreen::render(Indexed8& screen, Palette& palette) {
    palette = pal_;
    for (int y = 0; y < 160; ++y)
        for (int x = 0; x < kScreenW; ++x) {
            const int vx = scroll_x_ + x, vy = scroll_y_ + y;
            screen.at(x, y) = (vx < vram_.w && vy < vram_.h) ? vram_.at(vx, vy) : 0;
        }
    for (int y = 0; y < 40; ++y)
        for (int x = 0; x < kScreenW; ++x) screen.at(x, 160 + y) = vram_.at(x, y);
}

}  // namespace q
