// The bays: KPG door animations, the shop rules, the battery.

#include <filesystem>

#include "assets/game_data.h"
#include "assets/img.h"
#include "assets/kpg.h"
#include "test.h"
#include "viewer/drive_scene.h"

namespace {

q::GameData open_data() {
    std::string dir = qtest::data_dir();
    if (dir.empty() || !std::filesystem::is_directory(dir)) SKIP("QUARANTINE_DATA not set");
    return q::GameData(dir);
}

void put16(std::vector<uint8_t>& v, int w) {
    v.push_back(static_cast<uint8_t>(w & 0xff));
    v.push_back(static_cast<uint8_t>((w >> 8) & 0xff));
}

}  // namespace

TEST("KPG delta: skips and planar runs") {
    q::Indexed8 s(q::kScreenW, q::kScreenH, 9);
    std::vector<uint8_t> d;
    put16(d, 81);  // skip to row 1, address 1 (x = 4)
    put16(d, -2);  // two addresses, four planes each
    for (int p = 0; p < 4; ++p)
        for (int i = 0; i < 2; ++i) d.push_back(static_cast<uint8_t>(10 * p + i));
    put16(d, 16000 - 83);
    q::apply_kpg_delta(s, d);
    CHECK_EQ(s.at(3, 1), 9);
    CHECK_EQ(s.at(4, 1), 0);   // address 81 plane 0
    CHECK_EQ(s.at(5, 1), 10);  // plane 1
    CHECK_EQ(s.at(7, 1), 30);  // plane 3
    CHECK_EQ(s.at(8, 1), 1);   // address 82 plane 0
    CHECK_EQ(s.at(11, 1), 31);
    CHECK_EQ(s.at(12, 1), 9);
}

TEST("KPG triple buffering: a delta changes the frame three steps back") {
    // Three deltas, each painting address 0 plane 0 with its index; the
    // fourth paints nothing. Frame 4 is ring page 0 again (delta 1 + delta 4).
    std::vector<uint8_t> file;
    put16(file, 1);
    put16(file, 5);
    for (int k = 1; k <= 4; ++k) {
        std::vector<uint8_t> d;
        if (k < 4) {
            put16(d, -1);
            for (int p = 0; p < 4; ++p) d.push_back(static_cast<uint8_t>(k));
            put16(d, 15999);
        } else {
            put16(d, 16000);
        }
        // LZSS literal-only: a zero flag byte per 8 literals.
        std::vector<uint8_t> z;
        for (size_t i = 0; i < d.size(); ++i) {
            if (i % 8 == 0) z.push_back(0);
            z.push_back(d[i]);
        }
        put16(file, static_cast<int>(z.size()));
        file.insert(file.end(), z.begin(), z.end());
    }
    q::Indexed8 base(q::kScreenW, q::kScreenH, 7);
    auto frames = q::decode_kpg(base, file);
    CHECK_EQ(frames.size(), size_t{5});
    CHECK_EQ(frames[0].at(0, 0), 7);
    CHECK_EQ(frames[1].at(0, 0), 1);
    CHECK_EQ(frames[3].at(0, 0), 3);
    CHECK_EQ(frames[4].at(0, 0), 1);  // page 0: delta 1, not delta 3
}

TEST("game: KPG door animations match the Python decoder and end on their IMG") {
    auto data = open_data();
    struct Ref { const char* kpg; const char* base; const char* end; uint32_t f7, f21; };
    const Ref refs[] = {
        {"BAYS.KPG", "BAYS0001.IMG", "BAYS0033.IMG", 0xbeea85d3, 0x4882a7de},
        {"BAYR.KPG", "BAYS0033.IMG", "BAYS0001.IMG", 0xe9595bf4, 0x2c6c9f24},
        {"BAYLINK.KPG", "BAYL0001.IMG", "BAYL0033.IMG", 0xe10d9cb8, 0x81aca5c6},
        {"BAYLKREV.KPG", "BAYL0033.IMG", "BAYL0001.IMG", 0x51ee8e68, 0x690ac273},
    };
    for (const auto& r : refs) {
        const auto base = q::decode_img(data.read(r.base));
        const auto end = q::decode_img(data.read(r.end));
        const auto file = data.read(r.kpg);
        const auto k = q::parse_kpg(file);
        CHECK_EQ(k.nframes, 33);
        CHECK_EQ(k.deltas.size(), size_t{32});
        const auto frames = q::decode_kpg(base.pixels, file);
        CHECK_EQ(frames.size(), size_t{33});
        CHECK_EQ(qtest::fnv1a(frames[7].px), r.f7);
        CHECK_EQ(qtest::fnv1a(frames[21].px), r.f21);
        CHECK(frames.back().px == end.pixels.px);
        CHECK(frames[0].px == base.pixels.px);
    }
}

namespace {

// A street-level hazard cell (COLLDAT 14/15) in any zone: {city, x, y}.
bool find_hazard(const q::GameData& data, int& city, int& cx, int& cy) {
    for (city = 0; city < 5; ++city) {
        auto lv = q::Level::load(data, city);
        for (cy = 1; cy + 1 < lv.map.height; ++cy)
            for (cx = 1; cx + 1 < lv.map.width; ++cx) {
                const int b = lv.map.at(cx, cy).block();
                const int t = lv.road_type[static_cast<size_t>(b)];
                if (b != 0 && (t == 14 || t == 15)) return true;
            }
    }
    return false;
}

}  // namespace

TEST("game: battery: a new game has dry cells at full charge") {
    auto data = open_data();
    q::DriveScene s(data, 0);
    s.new_game(1);
    CHECK_EQ(s.player().battery_type(), 1);
    CHECK_EQ(s.player().battery_charge(), s.economy().repairs[3].capacity);
    CHECK_EQ(s.player().battery_capacity(), 30);
    CHECK_EQ(s.player().nitro_count(), 0);  // no placeholder nitro
    s.player().set_battery(3, 5);
    CHECK_EQ(s.player().battery_capacity(), 90);
    s.player().recharge_battery();
    CHECK_EQ(s.player().battery_charge(), 90);
}

TEST("game: battery drains in hazard cells, then the hull takes the damage") {
    auto data = open_data();
    int city = 0, cx = 0, cy = 0;
    if (!find_hazard(data, city, cx, cy)) SKIP("no hazard cell");
    q::DriveScene s(data, city);
    q::Player& p = s.player();
    p.spawn(cx * 512 + 256, cy * 512 + 256, 0);
    p.set_battery(1, 3);
    q::DriveInput none;
    // One unit per clock second (36 frames); none in second 0, which the
    // level start stored in the hazard counter.
    int frames = 0;
    while (p.battery_charge() > 0 && frames < 36 * 6) {
        s.simulate(none, 1);
        ++frames;
    }
    CHECK_EQ(p.battery_charge(), 0);
    CHECK(frames > 36 * 3 - 2 && frames <= 36 * 4);
    CHECK_EQ(p.hull(), 400);
    s.simulate(none, 70);  // flat now: 1 damage every fps_mul(4)+1 = 10 frames
    CHECK_EQ(p.battery_charge(), 0);
    CHECK_EQ(400 - p.hull(), 7);
}

TEST("game: battery recharges off hazard cells up to its capacity") {
    auto data = open_data();
    q::DriveScene s(data, 0);
    q::Player& p = s.player();
    p.set_battery(1, 10);
    q::DriveInput none;
    s.simulate(none, 36 * 5);
    CHECK(p.battery_charge() >= 13 && p.battery_charge() <= 15);
    p.set_battery(1, 29);
    s.simulate(none, 36 * 5);
    CHECK_EQ(p.battery_charge(), 30);
    p.set_battery(0, 0);  // no battery: nothing recharges
    s.simulate(none, 36 * 3);
    CHECK_EQ(p.battery_charge(), 0);
}
