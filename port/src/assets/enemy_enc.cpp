#include "assets/enemy_enc.h"

#include "assets/byte_reader.h"

namespace q {

EnemyTables parse_enemy_enc(std::span<const uint8_t> file) {
    ByteReader r(file);
    EnemyTables t;
    for (auto& level : t.type)
        for (int& v : level) v = r.s16();
    for (auto& level : t.cond)
        for (int& v : level) v = r.s16();
    for (auto& v : t.vehicles) {
        v.radius = r.s16();
        v.hover = r.s16();
        v.mass = r.s16();
        v.size = r.s16();
        v.half_height = r.s16();
        if (v.hover > 100) v.hover = -(v.hover - 100);  // 0x45954
    }
    for (auto& level : t.damage)
        for (int& v : level) v = r.s16();
    for (auto& level : t.groups) {
        for (auto& g : level) {
            g.hp = r.s16();
            g.speed = r.s16();
            g.accel = r.s16();
            g.decel = r.s16();
            g.weapon_front = r.s16();
            g.weapon_rear = r.s16();
            g.w6 = r.s16();
            g.w7 = r.s16();
        }
    }
    return t;
}

}  // namespace q
