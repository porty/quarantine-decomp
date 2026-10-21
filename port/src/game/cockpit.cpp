#include "game/cockpit.h"

#include <algorithm>
#include <cmath>

#include "assets/img.h"
#include "world/fixed.h"

namespace q {
namespace {

constexpr int kPanelY = 150;

SpriteBank load_spr(const GameData& data, const std::string& name) {
    if (!data.exists(name)) return {};
    return decode_spr(data.read(name), spr_pixel_order(name));
}

// Weapon icon file per slot and level (table 0x8693c).
const char* kWradar[5][4] = {
    {"wradar11.spr", "wradar14.spr", "wradar12.spr", "wradar13.spr"},
    {"wradar21.spr", "wradar22.spr", "wradar23.spr", "wradar24.spr"},
    {"wradar31.spr", "wradar34.spr", "wradar32.spr", "wradar33.spr"},
    {"wradar41.spr", "wradar42.spr", "wradar43.spr", "wradar44.spr"},
    {"wradar52.spr", "wradar51.spr", nullptr, nullptr},
};

// Static weapon overlays per slot and level (table 0x86d00): file, x, y.
struct Overlay { const char* file; int x, y; };
const Overlay kOverlay[5][4] = {
    {{"ow11.spr", 138, 40}, {"ow14.spr", 126, 41}, {"ow12.spr", 126, 40}, {"ow13.spr", 127, 40}},
    {{"ow21.spr", 244, 118}, {"ow22.spr", 276, 106}, {"ow23.spr", 280, 108}, {"ow24.spr", 274, 122}},
    {{"ow31.spr", 0, 119}, {"ow31.spr", 0, 119}, {"ow31.spr", 0, 119}, {"ow31.spr", 0, 119}},
    {{nullptr, 0, 0}, {nullptr, 0, 0}, {nullptr, 0, 0}, {nullptr, 0, 0}},  // "owl41.spr" typo: never loads
    {{"ow52.spr", 49, 105}, {"ow51.spr", 62, 124}, {nullptr, 0, 0}, {nullptr, 0, 0}},
};

// Target-mode labels (string table 0x87114), 8 FONT2 characters each.
const char* kTargetLabels[16] = {
    "FOR HIRE", " REPAIR ", " WEAPON ", "PICK  UP", "  EXIT  ", "GANG JOB", "HIT CAR ", "PACKAGE ",
    "BOMB JOB", "DROP OFF", "FLY BOSS", "MAD MOB!", "ZOMBIES!", "TOILETS!", "FOOTBALL", "ZOO MOB!",
};

// Compass arrow positions on the panel (table 0x870b2), sector 0 = ahead.
constexpr int kArrowPos[8][2] = {{280, 7}, {293, 13}, {302, 21}, {293, 34}, {280, 40}, {266, 34}, {256, 21}, {266, 13}};

Indexed8 load_img_pixels(const GameData& data, const char* name) {
    return data.exists(name) ? decode_img(data.read(name)).pixels : Indexed8(kScreenW, kScreenH);
}

}  // namespace

Cockpit::Cockpit(const GameData& data)
    : cab_(load_img_pixels(data, "cab.img")),
      ldoor_(load_img_pixels(data, "ldoor35.img")),
      ldoor_mirror_(kScreenW, kScreenH),
      canvas_(kScreenW, kScreenH),
      panel_(kScreenW, kScreenH - kPanelY) {
    for (int y = 0; y < kScreenH; ++y)
        for (int x = 0; x < kScreenW; ++x) ldoor_mirror_.at(kScreenW - 1 - x, y) = ldoor_.at(x, y);
    for (int y = 0; y < panel_.h; ++y)
        for (int x = 0; x < kScreenW; ++x) panel_.at(x, y) = cab_.at(x, kPanelY + y);
    cabfont_ = load_spr(data, "cabfont.spr");
    font2_ = load_spr(data, "font2.spr");
    wayp2_ = load_spr(data, "wayp2.spr");
    wheel_ = load_spr(data, "wheelspr.spr");
    radar2_ = load_spr(data, "radar2.spr");
    damage_ = load_spr(data, "damage.spr");
    ow61_ = load_spr(data, "ow61.spr");
    uzispr_ = load_spr(data, "uzispr.spr");
    uzispr2_ = load_spr(data, "uzispr2.spr");
    for (size_t s = 0; s < 5; ++s) {
        for (size_t l = 0; l < 4; ++l) {
            if (kWradar[s][l]) wradar_[s][l] = load_spr(data, kWradar[s][l]);
            if (kOverlay[s][l].file) overlay_[s][l] = load_spr(data, kOverlay[s][l].file);
        }
    }
}

void Cockpit::draw_weapon_blit(Indexed8& screen, const HudBlit& b, bool under_view_only) const {
    if (b.slot < 0 || b.slot > 4 || b.level < 1 || b.level > 4) return;
    const Indexed8& img = frame(overlay_[static_cast<size_t>(b.slot)][static_cast<size_t>(b.level - 1)], b.frame);
    for (int y = 0; y < img.h; ++y) {
        const int sy = b.y + y;
        if (sy < 0 || sy >= kPanelY) continue;
        for (int x = 0; x < img.w; ++x) {
            const int sx = b.x + x;
            const uint8_t c = img.at(x, y);
            if (c == 0 || sx < 0 || sx >= kScreenW) continue;
            const size_t i = static_cast<size_t>(sy) * kScreenW + static_cast<size_t>(sx);
            if (under_view_only && mask_[i]) continue;  // the view is copied over it
            screen.px[i] = c;
        }
    }
}

void Cockpit::draw_view_sprites(Indexed8& view, const std::vector<ScreenSprite>& sprites) const {
    for (const ScreenSprite& s : sprites) {
        const SpriteBank& bank = s.bank == ScreenSprite::Damage ? damage_ : s.bank == ScreenSprite::Ow61 ? ow61_ : uzispr_;
        const Indexed8& img = frame(bank, s.frame);
        if (!img.w) continue;
        // spr_draw_scaled_c centres the 1:1 sprite; spr_draw_scaled_tl puts its top left at (x, y).
        const int x = s.centred ? s.x - img.w / 2 : s.x, y = s.centred ? s.y - img.h / 2 : s.y;
        if (!s.flip) {
            blit(view, img, x, y, true);
            continue;
        }
        for (int sy = 0; sy < img.h; ++sy)  // spr_draw_scaled_c_flip: mirrored about the same centre
            for (int sx = 0; sx < img.w; ++sx) {
                const uint8_t c = img.at(img.w - 1 - sx, sy);
                const int dx = x + sx, dy = y + sy;
                if (c && dx >= 0 && dy >= 0 && dx < view.w && dy < view.h) view.at(dx, dy) = c;
            }
    }
}

ViewWindow Cockpit::view_window(CockpitMode mode) {
    switch (mode) {
        case CockpitMode::LookLeft: return {0, kScreenW, 30, kScreenH};
        case CockpitMode::LookRight: return {0, kScreenW, 29, kScreenH};
        default: return {0, kScreenW, 37, kPanelY};
    }
}

const Indexed8& Cockpit::frame(const SpriteBank& bank, int i) const {
    static const Indexed8 empty;
    return (i >= 0 && static_cast<size_t>(i) < bank.frames.size()) ? bank.frames[static_cast<size_t>(i)] : empty;
}

void Cockpit::put(Indexed8& dst, const SpriteBank& bank, int f, int x, int y, bool transparent) const {
    const Indexed8& img = frame(bank, f);
    if (img.w) blit(dst, img, x, y, transparent);
}

// cockpit_draw_weapon_overlays (0x2c530): drawn before the mask is built, so
// the installed weapons block the windscreen.
void Cockpit::rebuild_overlays(const HudState& hud) {
    canvas_ = cab_;
    for (size_t s = 0; s < 5; ++s) {
        int lvl = hud.weapon_level[s];
        if (lvl < 1 || lvl > 4) continue;
        const Overlay& o = kOverlay[s][static_cast<size_t>(lvl - 1)];
        if (o.file) put(canvas_, overlay_[s][static_cast<size_t>(lvl - 1)], 0, o.x, o.y, true);
    }
    apply_porthole();
    mask_.assign(static_cast<size_t>(kScreenW) * kPanelY, 0);
    for (int y = 37; y < kPanelY; ++y)
        for (int x = 0; x < kScreenW; ++x)
            mask_[static_cast<size_t>(y) * kScreenW + static_cast<size_t>(x)] = canvas_.at(x, y) == 0;
    overlay_levels_ = hud.weapon_level;
}

void Cockpit::draw_porthole_portrait(const Indexed8& portrait) {
    porthole_ = Porthole::Portrait;
    porthole_img_ = portrait;
    apply_porthole();
}

void Cockpit::draw_porthole_object(const Indexed8& moni) {
    porthole_ = Porthole::Object;
    porthole_img_ = moni;
    apply_porthole();
}

void Cockpit::clear_porthole() {
    porthole_ = Porthole::Empty;
    if (!canvas_.px.empty()) put(canvas_, wayp2_, 32, 4, 0, true);  // the empty ring (its inside is colour 79)
}

// Redraws the porthole after the canvas was rebuilt from CAB.IMG.
void Cockpit::apply_porthole() {
    if (canvas_.px.empty()) return;
    if (porthole_ == Porthole::Object) {
        put(canvas_, wayp2_, 32, 4, 0, true);
        if (porthole_img_.w) blit(canvas_, porthole_img_, 8, 8, true);
    } else if (porthole_ == Porthole::Portrait) {  // blit_keyed_colour79 0x4f990 at x 8 (10 & ~3)
        put(canvas_, wayp2_, 32, 4, 0, true);
        for (int y = 0; y < porthole_img_.h && y < kPanelY; ++y)
            for (int x = 0; x < porthole_img_.w && 8 + x < kScreenW; ++x)
                if (canvas_.at(8 + x, y) == 79) canvas_.at(8 + x, y) = porthole_img_.at(x, y);
    }
}

// Elements drawn with mx_blit3 (persistent on the cockpit picture).
void Cockpit::draw_cockpit_gauges(const HudState& hud) {
    // Special item count (178,144): CABFONT 34+d. (The rolling 44+d frame is skipped.)
    int v = std::clamp(hud.special_count, 0, 999);
    put(canvas_, cabfont_, 34 + v / 100, 178, 144, false);
    put(canvas_, cabfont_, 34 + (v % 100) / 10, 186, 144, false);
    put(canvas_, cabfont_, 34 + v % 10, 194, 144, false);

    // Battery (126,142): red digits, white (base 160) on a hazard flash frame (§3.4).
    const int bb = hud.battery_white ? 160 : 23;
    int b = std::clamp(hud.battery, 0, 99);
    put(canvas_, cabfont_, bb + b / 10, 126, 142, false);
    put(canvas_, cabfont_, bb + b % 10, 134, 142, false);

    // Weapon icon (76,18) and ammo (104,11).
    int w = hud.weapon_slot;
    if (w >= 0 && w < 5) {
        int lvl = std::clamp(hud.weapon_level[static_cast<size_t>(w)], 1, 4);
        put(canvas_, wradar_[static_cast<size_t>(w)][static_cast<size_t>(lvl - 1)], 0, 76, 18, false);
        // Green digits (base 13), red (23) while the ammo flash runs; a/100 is not reduced mod 10.
        const int base = hud.ammo_red ? 23 : 13;
        int a = std::clamp(hud.ammo[static_cast<size_t>(w)], 0, 999);
        put(canvas_, cabfont_, base + a / 100, 104, 11, false);
        put(canvas_, cabfont_, base + (a % 100) / 10, 108, 11, false);
        put(canvas_, cabfont_, base + a % 10, 112, 11, false);
    } else {
        for (int x : {104, 108, 112}) put(canvas_, cabfont_, hud.ammo_red ? 23 : 13, x, 11, false);
    }

    // Armour plate (240,5) and value (272,28); the plate covers the hull digits.
    int t = std::clamp(hud.armour_type, 0, 3);
    put(canvas_, radar2_, t, 240, 5, false);
    static constexpr int kShift[4] = {0, 0, 1, 2};
    int av = std::clamp(hud.armour >> kShift[t], 0, 999);
    put(canvas_, cabfont_, av / 100, 272, 28, false);
    put(canvas_, cabfont_, (av % 100) / 10, 276, 28, false);
    put(canvas_, cabfont_, av % 10, 280, 28, false);

    // Hull percent (265,6): 8x9 digits, green/yellow/red by hull.
    int h = std::max(0, hud.hull), pct = h >> 2;
    int base = h < 120 ? 74 : h < 240 ? 64 : 54;
    if (pct >= 100) {
        put(canvas_, cabfont_, 55, 265, 6, false);
        put(canvas_, cabfont_, 54, 273, 6, false);
        put(canvas_, cabfont_, 54, 282, 6, false);
    } else {
        put(canvas_, cabfont_, 84, 265, 6, false);
        put(canvas_, cabfont_, base + (pct % 100) / 10, 273, 6, false);
        put(canvas_, cabfont_, base + pct % 10, 282, 6, false);
    }

    // Heading strip (138,11): 32 frames over 360 degrees.
    int deg = (hud.view_heading16 >> 4) % 360;
    int idx = deg * 4 / 45;
    put(canvas_, cabfont_, 128 + ((16 - idx) & 31), 138, 11, false);
}

void Cockpit::draw_panel_gauges(const HudState& hud) {
    // Steering wheel (panel 89,3), transparent onto the persistent panel.
    int s = hud.steer;
    int wf = s < -350 ? 0 : s < -210 ? 1 : s < -70 ? 2 : s <= 70 ? 3 : s <= 210 ? 4 : s <= 350 ? 5 : 6;
    put(panel_, wheel_, wf, 89, 3, true);

    // Nitro dots (panel 66,31); the used dot blinks while nitro runs.
    static bool blink = false;
    int n = std::clamp(hud.nitro_count, 0, 3);
    if (hud.nitro_active) blink = !blink;
    put(panel_, wayp2_, (hud.nitro_active && !blink) ? 0x22 + n : 0x21 + n, 66, 31, false);

    // Money or fare value: '$' at (10,10), 5 cyan digits at y 11.
    put(panel_, cabfont_, 11, 10, 10, false);
    int v = std::clamp(hud.passenger ? hud.fare_value : hud.money, 0, 99999);
    const int mx[5] = {17, 23, 29, 35, 41};
    const int div[5] = {10000, 1000, 100, 10, 1};
    for (int i = 0; i < 5; ++i) put(panel_, cabfont_, (v / div[i]) % 10, mx[i], 11, false);

    // Fare timer MM:SS at y 19: zeros without a passenger, red countdown with one.
    put(panel_, cabfont_, 10, 28, 19, false);
    int r = std::max(0, hud.fare_seconds_left);
    int digits[4] = {r / 600, (r % 600) / 60, (r % 60) / 10, r % 10};
    const int tx[4] = {16, 22, 34, 40};
    for (int i = 0; i < 4; ++i) put(panel_, cabfont_, hud.passenger ? 23 + digits[i] : 0, tx[i], 19, false);

    // Target panel: label, compass arrows, distance.
    const char* label = kTargetLabels[std::clamp(hud.target_label, 0, 15)];
    for (int i = 0; i < 8; ++i) put(panel_, font2_, label[i] - 0x20, 270 + 4 * i, 22, false);
    int lit = -1;
    if (hud.has_target) {
        if (hud.target_dx == 0 && hud.target_dy == 0) {
            static int spin = 0;
            lit = (++spin) & 7;
        } else {
            int a = atan2_deg(hud.target_dx, hud.target_dy) + (hud.view_heading16 >> 4) + 101;
            if (a > 359) a -= 360;
            if (a > 359) a -= 360;
            lit = a / 45;
        }
    }
    for (int k = 0; k < 8; ++k) put(panel_, wayp2_, k == lit ? k : 8 + k, kArrowPos[k][0], kArrowPos[k][1], false);
    int d = hud.has_target ? static_cast<int>(std::sqrt(static_cast<double>(hud.target_dx) * hud.target_dx +
                                                        static_cast<double>(hud.target_dy) * hud.target_dy) * 10.0)
                           : 0;
    put(panel_, wayp2_, 22 + (d % 10000) / 1000, 270, 28, false);
    put(panel_, wayp2_, 22 + (d % 1000) / 100, 274, 28, false);
    put(panel_, wayp2_, 21, 278, 28, false);
    put(panel_, wayp2_, 22 + (d % 100) / 10, 282, 28, false);
    put(panel_, wayp2_, 22 + d % 10, 286, 28, false);

    // Message ticker (hud_draw_ticker 0x2fc04): 19 FONT2 cells at (4 + 4i, 42), opaque.
    for (size_t i = 0; i < hud.ticker.size() && i < 19; ++i)
        put(panel_, font2_, static_cast<unsigned char>(hud.ticker[i]) - 0x20, 4 + 4 * static_cast<int>(i), 42, false);

    // CD track digit (34,30).
    put(panel_, cabfont_, hud.cd_track % 10, 34, 30, false);
}

// hud_draw_radar 0x2ebec: redrawn every frame; ahead is up, 1 px = 64 units.
void Cockpit::draw_radar(const HudState& hud, Indexed8& screen) const {
    put(screen, radar2_, 11, 176, 3, false);
    for (const RadarBlip& b : hud.radar_blips) {
        int rx = b.view_x / 64, ry = -b.view_z / 64;
        // RADAR2 frame 10 green (peds), 8 yellow (type 11), 9 red (other vehicles)
        int f = b.kind == BlipKind::Pedestrian ? 10 : b.kind == BlipKind::Spinner ? 8 : 9;
        if (rx > -12 && rx < 12 && ry > -11 && ry < 11) put(screen, radar2_, f, 197 + rx, 16 + ry, true);
    }
    put(screen, radar2_, 10, 197, 16, false);
}

void Cockpit::compose(CockpitMode mode, const Indexed8& view, const HudState& hud, Indexed8& screen) {
    if (mode != CockpitMode::Forward) {
        // Side windows: the door picture over the whole screen; HUD frozen.
        const Indexed8& door = mode == CockpitMode::LookLeft ? ldoor_ : ldoor_mirror_;
        for (size_t i = 0; i < screen.px.size(); ++i) screen.px[i] = door.px[i] ? door.px[i] : view.px[i];
        // The uzi arm (mx_blit_t onto the page before the view is copied in):
        // it shows only over the door picture.
        const Indexed8& arm = frame(uzispr2_, hud.uzi_arm_frame);
        for (int y = 0; y < arm.h; ++y)
            for (int x = 0; x < arm.w; ++x) {
                const int sx = hud.uzi_arm_x + x, sy = hud.uzi_arm_y + y;
                if (sx < 0 || sy < 0 || sx >= kScreenW || sy >= kScreenH) continue;
                const size_t i = static_cast<size_t>(sy) * kScreenW + static_cast<size_t>(sx);
                if (arm.at(x, y) && door.px[i]) screen.px[i] = arm.at(x, y);
            }
        return;
    }
    if (overlay_levels_ != hud.weapon_level) rebuild_overlays(hud);
    draw_cockpit_gauges(hud);
    draw_panel_gauges(hud);

    for (int y = 0; y < kPanelY; ++y) {
        for (int x = 0; x < kScreenW; ++x) {
            size_t i = static_cast<size_t>(y) * kScreenW + static_cast<size_t>(x);
            screen.px[i] = mask_[i] ? view.px[i] : canvas_.px[i];
        }
    }
    // BACKSTABBER tubes (cockpit_ow51_covers 0x2df9c and the arm light of
    // weapon4_fire_l2): mx_blit3_t onto the cockpit, under the view.
    if (hud.weapon_level[4] == 2) {
        static constexpr int kCoverX[3] = {198, 143, 81}, kCoverFrame[3] = {3, 2, 1};
        const int a = std::clamp(hud.ammo[4], 0, 3);
        for (int i = a; i < 3; ++i) draw_weapon_blit(screen, {4, 2, kCoverFrame[i], kCoverX[i], 124, true}, true);
        if (hud.ow51_light_frame >= 0 && a > 0)
            draw_weapon_blit(screen, {4, 2, hud.ow51_light_frame, hud.ow51_light_x, 129, true}, true);
    }
    // Firing animations (cockpit_indicators_draw 0x143f0): over the view,
    // except the flamethrower's, which flamer_think blits before the view.
    for (const HudBlit& b : hud.weapon_blits) draw_weapon_blit(screen, b, b.under_view);
    draw_radar(hud, screen);
    std::copy(panel_.px.begin(), panel_.px.end(), screen.px.begin() + kPanelY * kScreenW);
}

}  // namespace q
