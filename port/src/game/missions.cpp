// The mission state machine (notes/fares_missions_spec.md §3.3-§3.5):
// mission_setup_dispatch 0x45b9c for the negative states (each runs once,
// GANG JOB once per vehicle), mission_active_update 0x4601c for the positive
// ones, and the shared "complete" step. The actors themselves are in
// mission_actors.cpp.

#include <algorithm>
#include <cstdlib>

#include "game/fares.h"
#include "game/player.h"

namespace q {
namespace {

int16_t s16(int v) { return static_cast<int16_t>(v); }

}  // namespace

void FareSystem::mission_update(const CabState& cab) {
    if (game_.mission_state < 0) mission_setup();
    else if (game_.mission_state > 0) mission_active(cab);
}

void FareSystem::mission_setup() {
    GameState& g = game_;
    if (!objects_) return;
    const MissilRecord& m = g.missil;
    auto clock = [&](int minutes) {
        g.clock_min = minutes;
        g.clock_sec = 0;
        g.clock_last = g.game_seconds;
    };
    switch (g.mission_state) {
        case -1: {  // GANG JOB: one vehicle per frame from the spawn entries
            const int s = objects_->mission_vehicle(m.entry(0, 2));
            if (s < 0) return;
            const int i = std::clamp(g.mission_count, 0, 5);
            GameObject& o = objects_->obj(s);
            o.x = m.entry(i, 0) * 512 + 256;
            o.y = m.entry(i, 1) * 512 + 256;
            o.z = s16(objects_->ground_at(o.x, o.y, o.z) + objects_->vehicle_hover(o.type) - 5);
            o.tint = static_cast<int8_t>(m.entry(i, 3));
            o.lane_dir = o.heading = o.target_heading = m.entry(i, 4);
            o.weapon_front = m.entry(i, 5);
            o.weapon_rear = m.entry(i, 6);
            o.hp = m.entry(i, 7);
            g.mission_speed = m.entry(i, 8);
            o.mission = 2;  // a roamer (attack mode 6)
            o.target_speed = g.mission_speed;
            if (g.mission_count == 0) {
                g.gang_target = -1;
                objects_->gang_target_next();
            }
            ++g.mission_count;
            if (g.mission_count >= m.count5()) {
                clock(30);
                g.mission_state = 1;
            }
            return;
        }
        case -4: {  // HIT CAR: one vehicle at the target, the compass on it
            const int s = objects_->mission_vehicle(m.entry(0, 2));
            if (s < 0) return;
            GameObject& o = objects_->obj(s);
            o.x = g.target_x;
            o.y = g.target_y;
            // The original keeps the z enemy_spawn_init gave the slot's stale
            // position; the port takes the ground at the target. DEVIATION.
            o.z = s16(objects_->ground_at(o.x, o.y, 0) + objects_->vehicle_hover(o.type) - 25);
            o.tint = static_cast<int8_t>(m.entry(0, 3));
            o.lane_dir = o.heading = o.target_heading = m.entry(0, 4);
            o.weapon_front = m.entry(0, 5);
            o.weapon_rear = m.entry(0, 6);
            g.boss_max_hp = std::max(1, m.entry(0, 7));
            g.mission_target_obj = s;
            o.hp = m.entry(0, 7);
            g.mission_speed = m.entry(0, 8);
            o.target_speed = g.mission_speed;
            g.target_kind = 2;
            g.mission_count = 1;
            o.mission = 1;
            clock(50);
            g.target_label = 6;
            g.mission_state = 4;
            g.ticker.set(11);  // BOSS STRENGTH
            return;
        }
        case -5: {  // FLY BOSS
            const int s = objects_->spawn_hover_boss(g.target_x, g.target_y, m.mp[6]);
            if (s < 0) return;
            g.boss_max_hp = std::max(1, static_cast<int>(m.mp[6]));
            objects_->obj(s).mission = 0;
            g.mission_target_obj = s;
            g.target_kind = 2;
            g.mission_count = 1;
            g.target_label = 10;
            g.mission_state = 5;
            clock(5);
            g.ticker.set(11);
            return;
        }
        case -3: case -2: case -7: {  // BOMB, PACKAGE(B), PACKAGE: carry it
            clock(50);
            g.drop_cell_x = g.drop_cell_y = -1;
            g.target_kind = 2;
            g.package_tossed = false;
            g.target_label = g.mission_state == -3 ? 8 : 7;
            g.mission_state = g.mission_state == -3 ? 3 : g.mission_state == -2 ? 2 : 7;
            return;
        }
        case -6: case -8: case -10: case -11: {  // the mobs
            using Mob = ObjectSystem::Mob;
            Mob kind = Mob::MadMob;
            int x = g.target_x, y = g.target_y, count = 30, minutes = 5, label = 11, state = 6;
            switch (g.mission_state) {
                case -6: minutes = 50; break;
                case -8: kind = Mob::Zombies; label = 12; state = 8; break;
                case -10: kind = Mob::Football; x = 0x3b00; y = 0x5e40; label = 14; state = 10; break;
                default: kind = Mob::Zoo; x = 0x9700; y = 0xa620; count = 40; label = 15; state = 10; break;
            }
            if (!objects_->spawn_mob_spawner(kind, x, y)) return;
            g.mission_count = count;
            clock(minutes);
            g.fare_limit = s16(g.fare_limit + 60);
            g.target_kind = 2;
            g.target_label = label;
            g.mission_state = state;
            g.ticker.set(10);
            return;
        }
        case -9: {  // TOILETS
            if (!objects_->spawn_toilet_spawner(g.target_x, g.target_y)) return;
            g.mission_count = 15;
            g.mission_state = 9;
            g.target_kind = 2;
            g.target_label = 13;
            clock(5);
            g.ticker.set(13);
            return;
        }
        default: return;
    }
}

// complete(s): the 'MISSION COMPLETED' ticker, then the map in s seconds.
void FareSystem::mission_complete(int seconds) {
    GameState& g = game_;
    g.ticker.set(5);
    g.mission_state = 99;
    g.mission_count = 0;
    g.clock_sec = seconds;
    g.clock_min = 0;
}

void FareSystem::mission_active(const CabState& cab) {
    GameState& g = game_;
    if (g.clock_last != g.game_seconds) {  // the mission clock
        g.clock_last = g.game_seconds;
        if (--g.clock_sec < 0) {
            if (--g.clock_min < 0) {  // silent abort (quirk 3)
                g.mission_state = 0;
                g.mission_count = 0;
                g.ticker.set_if_idle(3);
            } else {
                g.clock_sec = 59;
            }
        }
    }
    const int st = g.mission_state;
    auto drop_inside = [&] { return g.in_rect(g.drop_cell_x, g.drop_cell_y); };
    switch (st) {
        case 1:  // GANG JOB
            if (g.mission_count < 1) mission_complete(5);
            else g.ticker.set_number(10, g.mission_count);  // ENEMIES LEFT
            return;
        case 4: case 5: {  // HIT CAR, FLY BOSS
            if (g.mission_count < 1) { mission_complete(5); return; }
            int hp = 0;
            if (objects_ && g.mission_target_obj >= 0) hp = objects_->obj(g.mission_target_obj).hp;
            g.ticker.set_number(11, hp * 100 / std::max(1, g.boss_max_hp));  // BOSS STRENGTH %
            return;
        }
        case 6: case 8: case 9: case 10: case 11:  // the mobs and the toilets
            if (g.mission_count < 1) {
                g.ticker.set(5);
                g.target_kind = 0;
                g.clock_sec = 2;
                g.clock_min = 0;
                g.mission_state = 99;
                return;
            }
            g.ticker.set_number(st == 9 ? 13 : 10, g.mission_count);
            return;
        case 2:  // PACKAGE(B): thrown into the rect, or the time ran out
            if (g.fare_limit - g.fare_elapsed <= 0 || g.drop_cell_x >= 0) {
                if (g.drop_cell_x < 0) { g.drop_result = 1; g.fare_value = 0; }
                else if (drop_inside()) g.drop_result = 2;
                else { g.drop_result = 4; g.fare_value = 0; }
                g.clock_sec = 3;
                g.clock_min = 0;
                g.mission_state = 99;
                return;
            }
            g.clock_min = 0;
            g.clock_sec = 2;  // (never expires)
            return;
        case 3:  // BOMB JOB
            g.clock_sec = 2;
            g.clock_min = 0;
            if (g.fare_limit - g.fare_elapsed <= 0 || g.drop_cell_x >= 0) {
                if (g.drop_cell_x < 0) {  // still aboard: it goes off in the cab
                    if (player_) {
                        player_->bump(0);  // player_bump_update(0, 1)
                        player_->damage(100);
                    }
                    g.clock_sec = 3;
                    g.fare_value = 0;
                    g.drop_result = 1;
                } else if (drop_inside()) {
                    if (objects_) objects_->bomb_success_explosions();
                    g.clock_sec = 8;
                    g.drop_result = 2;
                } else {
                    g.clock_sec = 3;
                    g.fare_value = 0;
                    g.drop_result = 4;
                }
                g.clock_min = 0;
                g.mission_state = 99;
            }
            return;
        case 99:  // done: the map decides (the fare timer: state 3 or 6)
            if (g.clock_sec == 0) {
                g.mission_state = 0;
                g.fare_dest_cell = cab_cell(cab);
                g.mission_target_obj = -1;
                request_map(1);
            }
            return;
        default: return;  // 7 PACKAGE: ends by arriving (§1.7)
    }
}

}  // namespace q
