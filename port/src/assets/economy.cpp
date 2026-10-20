#include "assets/economy.h"

#include "assets/byte_reader.h"

namespace q {

Economy parse_game_enc(std::span<const uint8_t> file) {
    ByteReader r(file);
    Economy e;
    e.start_cash = r.s16();
    r.skip(8);  // word 1 unused, words 2..4 reset at a new game
    for (auto& w : e.weapons) { w.price = r.s16(); w.damage = r.s16(); w.max_ammo = r.s16(); w.ammo_price = r.s16(); }
    for (auto& p : e.repairs) { p.price = r.s16(); p.unused = r.s16(); p.capacity = r.s16(); p.unit_price = r.s16(); }
    for (auto& v : e.fare_rate) v = r.s16();
    for (auto& v : e.fare_time_pct) v = r.s16();
    return e;
}

}  // namespace q
