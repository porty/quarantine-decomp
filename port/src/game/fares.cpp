#include "game/fares.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "game/player.h"
#include "world/fixed.h"

namespace q {
namespace {

// The passenger sprites per zone and mission number (word 0x86e54 + zone*0x2c
// + m*4): MONI/PACK/TOSS file number - 1, -1 = keep the loaded ones.
constexpr int kPassengerSprite[5][11] = {
    {6, -1, 2, -1, -1, 2, -1, -1, -1, -1, -1},
    {0, 3, 2, -1, 1, -1, -1, -1, -1, -1, -1},
    {-1, 5, -1, 4, -1, -1, -1, -1, -1, -1, -1},
    {7, -1, -1, 2, -1, -1, 8, -1, 9, -1, 2},
    {10, -1, 2, -1, 2, -1, 11, 12, -1, -1, -1},
};

int16_t s16(int v) { return static_cast<int16_t>(v); }

// C division of a world coordinate by a cell (the original's idiv with a
// sign fix-up; positions are positive, so it is a plain truncation).
int cdiv512(int v) { return v / 512; }

}  // namespace

ZoneOffset zone_offset(int zone) {
    static constexpr ZoneOffset kOff[6] = {{253, 85}, {98, 205}, {396, 30}, {57, 90}, {96, 282}, {0, 0}};
    return kOff[std::clamp(zone, 0, 5)];
}

// ---------------------------------------------------------------------------
// Progression (§3.1)

int progression_next_mission(GameState& g) {
    const int m = g.mission_progress & 0x7f;
    const int zone = std::clamp(g.zone, 0, 4);
    if (m >= kZoneMissions[zone] || g.fares_until_mission >= 0) return 0;
    g.fares_until_mission = 1;  // byte 0x8ae38 + zone: 1 in every zone
    return (g.mission_progress & 0x80) ? 2 * m + 2 : 2 * m + 1;
}

void progression_fare_done(GameState& g) {
    g.fares_until_mission = std::max(-1, g.fares_until_mission - 1);
    if (g.fare_selector < 0) g.mission_progress = (g.mission_progress & 0x7f) + 1;
}

void progression_mission_failed(GameState& g) {
    if (g.fare_selector < 0) g.mission_progress |= 0x80;
}

void progression_reset(GameState& g) {
    g.fares_until_mission = 2;
    g.mission_progress = 0;
}

void fare_value_and_time(GameState& g, int d, int r8) {
    g.fare_distance = d;
    const int t = g.mission_type;
    if (t != 2 && t != 3 && t != 5) {  // types 3 and 5 keep the MISSIL payment (quirk 6)
        const int base = g.fare_rate * d;
        g.fare_value = s16(base + ((r8 & 15) - 7) * base / 256);
    }
    g.fare_limit = s16(g.fare_limit + g.fare_time_pct * (d * 11 / 10) / 100);
    if (g.zone == 4 && g.fares_field < 20) g.fare_limit = s16(g.fare_elapsed + 600);  // the last mission: 10 minutes
}

// ---------------------------------------------------------------------------

FareSystem::FareSystem(const GameData& data, GameState& game, const UiText& ui) : data_(data), game_(game), ui_(ui) {
    auto load = [&](const std::string& n) { return data.exists(n) ? data.read(n) : std::vector<uint8_t>{}; };
    fare_files_[0] = load("fare.enc");
    for (int z = 0; z < 5; ++z) {
        fare_files_[static_cast<size_t>(z + 1)] = load("fare" + std::to_string(z) + ".enc");
        missil_files_[static_cast<size_t>(z)] = load("missil" + std::to_string(z) + ".img");
    }
    if (game_.ticker.text[1].empty()) game_.ticker.text = ui.ticker;
}

void FareSystem::attach(Level* level, ObjectSystem* objects, Player* player) {
    level_ = level;
    objects_ = objects;
    player_ = player;
    if (objects_) {
        objects_->attach_game(&game_);
        objects_->set_toss_sprite(toss_.frames.empty() ? nullptr : &toss_);
    }
}

void FareSystem::level_start() {
    game_.scan_idx = 0;  // the map start (0x932f8), (0, 0)
    game_.scan_x = game_.scan_y = 0;
    game_.fares_field = 60;
    game_.rubble.clear();  // 0x466b4 (so bombed buildings come back after a load: BUG kept)
    game_.rubble_pending = false;
    const int z = std::clamp(game_.zone, 0, 4);
    game_.fare_rate = economy_rate_[static_cast<size_t>(z)];
    game_.fare_time_pct = economy_pct_[static_cast<size_t>(z)];
    load_passenger_sprites();
    if (game_.passenger) porthole_ = PortholeEvent::Draw;
}

void FareSystem::load_start() {
    game_.scan_idx = 0;
    game_.scan_x = game_.scan_y = 0;
    const int z = std::clamp(game_.zone, 0, 4);
    game_.fare_rate = economy_rate_[static_cast<size_t>(z)];
    game_.fare_time_pct = economy_pct_[static_cast<size_t>(z)];
    for (const RubbleRect& r : game_.rubble) apply_rubble(r);  // (the original loses them: BUG fixed)
    game_.rubble_pending = false;
    map_mode_ = 0;
    boarding_ = false;
    hud_target_ = HudTarget{};
    load_passenger_sprites();
    porthole_ = game_.passenger ? PortholeEvent::Draw : PortholeEvent::Clear;
}

// The original's rubble_list_reapply writes block 0x7f in every zone; the
// port uses what random_explosions_think writes (0x7e in zone 4).
void FareSystem::apply_rubble(const RubbleRect& r) {
    if (!level_) return;
    const uint16_t block = game_.zone == 4 ? 0x7e : 0x7f;
    for (int y = 0; y <= r.h; ++y)
        for (int x = 0; x <= r.w; ++x) {
            const int cx = r.x1 + x, cy = r.y1 + y;
            if (cx >= 0 && cy >= 0 && cx < level_->map.width && cy < level_->map.height)
                level_->map.cells[static_cast<size_t>(cy * level_->map.width + cx)].raw = block;
        }
}

void FareSystem::set_economy(const Economy& e) {
    economy_rate_ = e.fare_rate;
    economy_pct_ = e.fare_time_pct;
}

void FareSystem::reset_level_state() {
    GameState& g = game_;
    g.screen_request = 0;
    g.clock_reset();  // FUN_00030860
    g.ticker.id = 0;
    g.passenger = false;
    g.target_label = g.target_kind = 0;
    g.mission_state = 0;
    progression_reset(g);
    g.mission_target_obj = -1;
    g.target_x = g.target_y = 0;
    g.fare_ped_slot1 = 0;
    g.ready_to_board = false;
    g.fares_field = 0;
    g.missions_completed = 0;
    g.mission_type = 0;
    g.fare_mission_k = 0;
    porthole_ = PortholeEvent::Clear;
}

int FareSystem::cab_cell(const CabState& cab) const {
    if (!level_) return -1;
    const int cx = cab.x >> 9, cy = cab.y >> 9;
    if (cx < 0 || cy < 0 || cx >= level_->map.width || cy >= level_->map.height) return -1;
    return cy * level_->map.width + cx;
}

void FareSystem::request_map(int mode) {
    if (game_.screen_request != 0) return;
    game_.screen_request = 2;
    map_mode_ = mode;
}

void FareSystem::despawn_fare_ped() {
    if (objects_ && game_.fare_ped_slot1 > 0) objects_->despawn(game_.fare_ped_slot1 - 1);
}

// load_passenger_sprites 0x2c898
void FareSystem::load_passenger_sprites() {
    const int z = std::clamp(game_.zone, 0, 4), m = game_.mission_progress & 0x7f;
    const int idx = m < 11 ? kPassengerSprite[z][m] : -1;
    if (idx < 0) return;
    char n[3][24];
    std::snprintf(n[0], sizeof n[0], "moni%04d.spr", idx + 1);
    std::snprintf(n[1], sizeof n[1], "pack%04d.spr", idx + 1);
    std::snprintf(n[2], sizeof n[2], "toss%04d.spr", idx + 1);
    auto load = [&](const char* name, PixelOrder order) {
        return data_.exists(name) ? decode_spr(data_.read(name), order) : SpriteBank{};
    };
    moni_ = load(n[0], PixelOrder::Planar);
    pack_ = load(n[1], PixelOrder::Planar);
    toss_ = load(n[2], PixelOrder::Linear);  // spr_load_colmajor_into: a 3D billboard
    game_.passenger_sprite_idx = idx;
    if (objects_) objects_->set_toss_sprite(toss_.frames.empty() ? nullptr : &toss_);
}

// passenger_random_appearance 0x44d40 (the normal version; the "sassy"
// switch word 0xa9150 is off without its command-line option).
void FareSystem::random_appearance() {
    PassengerLook& l = game_.look;
    CRand& r = game_.crand;
    l.body = r.next() % 4;
    l.head = r.next() % 16;
    l.face = r.next() % 45;
    l.hair = r.next() % 14;
    l.extra = r.next() % 6;
    l.hat = r.next() % 13;
    l.top = r.next() % 7;
}

// ---------------------------------------------------------------------------
// The driving frame

// game_key_commands 0x2cb64, the fare part.
void FareSystem::key_commands(const FareKeys& keys, const CabState& cab, int knockback) {
    GameState& g = game_;
    if (g.ready_to_board && !g.passenger && g.screen_request == 0) {  // boarding: no key, the frame after the stop
        request_map(1);
        boarding_ = true;
    }
    g.ready_to_board = false;
    if (g.passenger && (g.mission_type == 0 || g.mission_type == 7) && cab_cell(cab) == g.fare_dest_cell &&
        std::abs(cab.speed) < 10 && knockback == 0)
        request_map(1);  // arrived
    if (keys.target_next && g.mission_state == 1 && objects_) objects_->gang_target_next();
    if (keys.map && g.zone != 5 && g.mission_state != 99) request_map(0);
    if (keys.eject) {
        if (!g.passenger) {
            if (!g.pickup_ping) g.target_label = g.target_kind = 0;
        } else if (g.mission_state == 2 || g.mission_state == 3 || g.mission_state == 7) {
            if (!g.package_tossed && objects_) {
                objects_->play_sound(0x26);
                objects_->package_toss(cab);
                porthole_ = PortholeEvent::Clear;
                g.ticker.set(6);  // PACKAGE EJECTED.
            }
        } else {
            if (objects_) objects_->play_sound(0x26);
            g.ticker.set(14);
            g.target_label = 0;
            g.passenger = false;
            if (objects_) objects_->passenger_eject(cab);
            porthole_ = PortholeEvent::Clear;
            g.mission_state = 0;
            g.target_kind = 0;
        }
    }
}

// per_second_update 0x53108: the fare clock runs with or without a passenger
// (quirk 12); late costs $10 a second down to 0.
void FareSystem::per_second_update() {
    GameState& g = game_;
    g.fare_elapsed = s16(g.fare_elapsed + 1);
    if (g.fare_elapsed > g.fare_limit) {
        g.fare_value = std::max(0, g.fare_value - 10);
        g.fare_elapsed = g.fare_limit;
    }
}

// hud_update's ticker (hud_draw_ticker 0x2fc04) and compass
// (hud_draw_target_compass 0x2e4e0); the rubble of a finished bomb job.
void FareSystem::hud_frame(const CabState& cab, bool anim_paused) {
    GameState& g = game_;
    if (g.rubble_pending && !g.rubble.empty()) apply_rubble(g.rubble.back());  // random_explosions_think's map writes
    g.rubble_pending = false;
    if (cab.look == 0) ticker_cells_ = g.ticker.frame(anim_paused);  // mode 2 only
    else ticker_cells_.clear();

    HudTarget t;
    int dx = 0, dy = 0;
    if (g.target_kind == 0 || g.mission_state == 99) g.target_label = 0;
    if (!g.passenger && g.target_kind == 0 && g.pickup_ping) {
        g.target_label = 3;  // PICK UP
        dx = (cab.x >> 9) - (g.target_x >> 9);
        dy = (cab.y >> 9) - (g.target_y >> 9);
    }
    if (g.target_kind != 0) {
        if (g.zone == 5) {  // the tunnel: the exit lift
            static constexpr int kExit[5][2] = {{28, 5}, {33, 5}, {62, 11}, {94, 20}, {96, 12}};
            const auto& e = kExit[std::clamp(g.scity_from_zone, 0, 4)];
            dx = cdiv512(cab.x) - e[0];
            dy = cdiv512(cab.y) - e[1];
            g.target_label = 4;
        } else if (g.target_kind == 2) {
            const int u = std::abs(g.mission_state);
            auto toward = [&](int x, int y) { dx = (cab.x - x) / 512; dy = (cab.y - y) / 512; };  // rounds toward 0
            if (u == 1) {
                if (g.mission_state < 1 || g.mission_count < 1 || !objects_) {
                    toward(g.target_x, g.target_y);
                } else {
                    if (objects_->obj(objects_->pool_slot(std::clamp(g.gang_target, 0, 19))).state == 3)
                        objects_->gang_target_next();
                    const GameObject& o = objects_->obj(objects_->pool_slot(std::clamp(g.gang_target, 0, 19)));
                    toward(o.x, o.y);
                }
            } else if (u == 4 || u == 5) {
                if (g.mission_state < 1 || !objects_ || g.mission_target_obj < 0) {
                    // (with mission_target_obj -1 the original reads the record before
                    // the table: quirk 4; the port uses the mission target point)
                    toward(g.target_x, g.target_y);
                } else {
                    const GameObject& o = objects_->obj(g.mission_target_obj);
                    toward(o.x, o.y);
                }
            } else if (u == 99) {
                dx = dy = 0;
            } else if (u <= 10) {
                dx = (cab.x >> 9) - (g.target_x >> 9);
                dy = (cab.y >> 9) - (g.target_y >> 9);
            }
        } else {  // a bay picked on the map (sub_51710)
            const ZoneOffset off = zone_offset(g.zone);
            dx = cdiv512(cab.x) - (cdiv512(g.map_dest_gx) - off.x / 2);
            dy = cdiv512(cab.y) - (cdiv512(g.map_dest_gy) - off.y / 2);
            g.target_label = g.target_kind == 3 ? 2 : g.target_kind;
        }
    }
    t.label = g.target_label;
    t.active = g.target_kind != 0 || g.pickup_ping;
    t.dx = s16(dx);
    t.dy = s16(dy);
    hud_target_ = t;
    g.pickup_ping = false;
}

// ---------------------------------------------------------------------------
// The overview map's game logic

int FareSystem::map_enter(int mode, const CabState& cab) {
    GameState& g = game_;
    map_mode_ = mode;
    g.map_answer = 0;
    g.map_dialog_state = 0;
    int result;
    if (mode == 0) {
        result = -1;
        if (g.passenger) g.map_dialog_state = 4;
    } else {
        result = 99;
        if (boarding_) {  // (fare_ready_to_board, which the port clears before the map opens)
            if (g.passenger) {
                g.map_dialog_state = 1;  // (dead: never reached)
            } else {
                g.passenger = true;
                result = 1;
                g.map_dialog_state = 2;  // the offer
                if (objects_) objects_->play_sound(0x1c);  // cardoor
            }
        }
    }
    boarding_ = false;
    if (g.passenger) {
        const bool mission = g.fare_selector < 0;
        const auto& file = mission ? fare_files_[static_cast<size_t>(std::clamp(g.zone, 0, 4) + 1)] : fare_files_[0];
        g.strings = load_fare_strings(file, mission ? -g.fare_selector : g.fare_selector);
        if (mission) {
            const std::string& s0 = g.strings.s[0];
            g.mission_type = s0.empty() ? 0 : fare_code_digit(s0[0]);
            if (g.map_dialog_state == 2) {
                const int rec = s0.size() > 1 ? fare_code_digit(s0[1]) : 0;
                g.missil = parse_missil(missil_files_[static_cast<size_t>(std::clamp(g.zone, 0, 4))], rec);
                g.fares_field = g.missil.final_field;
                g.fare_value = g.missil.payment();
            }
        } else {
            g.mission_type = 0;
        }
    }
    load_passenger_sprites();
    if (g.map_dialog_state != 2 && result >= 0 && g.passenger) {  // arrival (§1.7)
        if (g.fare_dest_cell == cab_cell(cab)) {
            if (g.fare_limit - g.fare_elapsed < 1) {
                g.map_dialog_state = 6;  // late
                if (g.fare_mission_k) g.fare_value = 0;
            } else {
                g.map_dialog_state = 3;  // on time
            }
        } else {
            g.map_dialog_state = 4;
        }
    }
    if (result >= 0 && g.map_dialog_state == 2) choose_destination(cab);
    // The passenger's look: new for an offer, and (quirk 9) at a PACKAGE arrival.
    if (result >= 0 && (g.map_dialog_state == 2 || g.mission_state == 7)) random_appearance();
    return result;
}

// map_scan_fare_tags 0x52fec: the round-robin cursor over the fare spots,
// taking 20 of 256 spots it passes.
bool FareSystem::scan_fare_tags(int& gx, int& gy) {
    GameState& g = game_;
    const CityMap& m = level_->map;
    const int n = m.width * m.height;
    if (n <= 0) return false;
    for (long guard = 0; guard < 4L * 256 * n; ++guard) {  // (the original loops forever without spots)
        ++g.scan_idx;
        if (++g.scan_x >= m.width) {
            g.scan_x = 0;
            if (++g.scan_y >= m.height) {
                g.scan_y = 0;
                g.scan_idx = 0;
            }
        }
        if (g.scan_idx < 0 || g.scan_idx >= n) g.scan_idx = g.scan_y * m.width + g.scan_x;
        if (m.cells[static_cast<size_t>(g.scan_idx)].tag() < 60) continue;
        if (objects_->rand8().next() > 19) continue;
        const ZoneOffset off = zone_offset(g.zone);
        gx = g.scan_x * 512 + off.x * 256;
        gy = g.scan_y * 512 + off.y * 256;
        objects_->rand8().next();  // rec.rnd = rand8() % 19 + 1 (unused)
        return true;
    }
    return false;
}

// The destination of an offer (jump table 0x501f8), then the distance, the
// fare value and the time limit (§1.4, §1.5).
void FareSystem::choose_destination(const CabState& cab) {
    GameState& g = game_;
    const ZoneOffset off = zone_offset(g.zone);
    const MissilRecord& m = g.missil;
    switch (g.mission_type) {
        case 1: {  // HIT CAR: the first spawn entry's cell centre
            g.map_dest_gx = m.entry(0, 0) * 512 + 256 + off.x * 256;
            g.map_dest_gy = m.entry(0, 1) * 512 + 256 + off.y * 256;
            g.target_x = g.map_dest_gx - off.x * 256;
            g.target_y = g.map_dest_gy - off.y * 256;
            break;
        }
        case 7: {  // PACKAGE: the rect's corner cell is where to stop
            g.target_x = m.x1() * 512;
            g.target_y = m.y1() * 512;
            g.map_dest_gx = g.target_x + 256 + off.x * 256;
            g.map_dest_gy = g.target_y + 256 + off.y * 256;
            g.fare_dest_cell = m.y1() * level_->map.width + m.x1();
            break;
        }
        case 0: case 2: case 4: {  // a random fare spot 8..49 cells away
            int gx = 0, gy = 0;
            for (int guard = 0; guard < 100000; ++guard) {
                if (!scan_fare_tags(gx, gy)) break;
                const int cx = gx / 512 - off.x / 2, cy = gy / 512 - off.y / 2;
                g.fare_dest_cell = cy * level_->map.width + cx;
                const int dx = cdiv512(cab.x) - cx, dy = cdiv512(cab.y) - cy;
                const int d = static_cast<int>(std::sqrt(static_cast<double>(dx * dx + dy * dy)));
                if (d < 50 && d > 7 && g.fare_dest_cell != cab_cell(cab)) break;
            }
            g.map_dest_gx = gx;
            g.map_dest_gy = gy;
            g.target_x = gx - off.x * 256;  // the cell's corner
            g.target_y = gy - off.y * 256;
            break;
        }
        default: {  // the rectangle's centre cell
            g.map_dest_gx = ((m.x2() + m.x1()) >> 1) * 512 + 256 + off.x * 256;
            g.map_dest_gy = ((m.y2() + m.y1()) >> 1) * 512 + 256 + off.y * 256;
            g.target_x = g.map_dest_gx - off.x * 256;
            g.target_y = g.map_dest_gy - off.y * 256;
            break;
        }
    }
    g.fare_dest_gx = g.map_dest_gx;
    g.fare_dest_gy = g.map_dest_gy;
    const int dx = cdiv512(cab.x) - (cdiv512(g.fare_dest_gx) - off.x / 2);
    const int dy = cdiv512(cab.y) - (cdiv512(g.fare_dest_gy) - off.y / 2);
    const int d = static_cast<int>(std::sqrt(static_cast<double>(dx * dx + dy * dy)));
    fare_value_and_time(g, d, objects_->rand8().next());
}

// 0x511d0: the answer once its text has been shown.
void FareSystem::map_execute_answer() {
    GameState& g = game_;
    despawn_fare_ped();
    if (g.map_answer == 8) {  // declined: no progression call, the same offer comes back (quirk 5)
        g.mission_state = g.mission_type = 0;
        g.ready_to_board = false;
        g.fare_ped_slot1 = 0;
        g.map_dialog_state = 0;
        g.fare_waiting = false;  // 0x51248
        g.passenger = false;
        g.fare_selector = 0;
        porthole_ = PortholeEvent::Clear;
    } else {
        start_job();
    }
    g.screen_request = 0;
    g.map_answer = -1;
}

// 0x51272: accepting the job (jump table 0x5022c, index type - 1).
void FareSystem::start_job() {
    GameState& g = game_;
    g.mission_count = 0;
    switch (g.mission_type) {
        case 1: g.mission_state = -4; break;
        case 3:
            g.target_kind = 2;
            g.target_label = 5;
            g.fare_limit = s16(g.fare_limit + g.missil.count5() * 30);
            g.ticker.set(10);
            g.ticker.set_number(10, g.missil.count5());
            g.mission_state = -1;
            break;
        case 4: break;  // (unused type: nothing)
        case 5: g.mission_state = -3; break;
        case 6: g.mission_state = -6; break;
        case 7: g.mission_state = -7; break;
        case 8: g.fare_limit = s16(g.fare_limit + 30); g.mission_state = -5; break;
        case 9: g.mission_state = -9; break;
        case 10: g.mission_state = -10; break;
        case 11: g.mission_state = -2; break;
        case 12: g.mission_state = -8; break;
        case 13: g.mission_state = -11; break;
        default:  // regular fares (and type 2): drive to the drop-off
            g.mission_state = 0;
            g.target_kind = 2;
            g.target_label = 9;
            break;
    }
}

// One payment step in states 3 / 6 (0x50f28): $5 a frame, then $1s.
bool FareSystem::map_payment_step(int frame, int mode) {
    GameState& g = game_;
    g.target_kind = 0;
    if (g.fare_value >= 5) {
        g.cash = s16(g.cash + 5);  // no cap: "cmp 25000" has no branch (quirk 2)
        g.fare_value -= 5;
    } else if (g.fare_value != 0) {
        g.cash = s16(g.cash + 1);
        g.fare_value -= 1;
    }
    const int limit = (g.fares_field < 20 && mode == 1) ? 1800 : 420;
    if (frame > limit || g.screen_request == 0) {
        finish(mode);
        return true;
    }
    return false;
}

// 0x50fd4. Skipping the payment early loses what was not transferred (quirk 1).
void FareSystem::finish(int mode) {
    GameState& g = game_;
    const bool final = g.fares_field < 20 && mode == 1;
    if (g.mission_type == 5 || g.mission_type == 11) {  // BOMB / PACKAGE(B): the drop decides
        if (g.drop_result == 2) {
            if (final) g.fares_field = 0;  // the password mission: fares off for this zone
            progression_fare_done(g);
            ++g.missions_completed;
        }
    } else if (g.fare_mission_k != 0 && g.map_dialog_state != 6) {
        if (final) g.fares_field = 0;
        progression_fare_done(g);
        ++g.missions_completed;
    } else if (g.map_dialog_state == 6) {
        progression_mission_failed(g);  // a late regular fare: nothing (quirk 5)
    } else {
        progression_fare_done(g);
    }
    g.mission_type = 0;
    despawn_fare_ped();
    g.ready_to_board = false;
    g.fare_ped_slot1 = 0;
    g.map_dialog_state = 0;
    g.fare_waiting = false;  // 0x510fe / 0x5118a
    g.passenger = false;
    g.screen_request = 0;
    porthole_ = PortholeEvent::Clear;
}

// The end of overview_map_screen (§2.6): the porthole for a passenger aboard.
void FareSystem::map_leave() {
    game_.screen_request = 0;
    porthole_ = game_.passenger ? PortholeEvent::Draw : PortholeEvent::Clear;
}

}  // namespace q
