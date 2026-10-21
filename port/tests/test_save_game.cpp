// Save games (notes/save_format_spec.md §4.7): the block table, the image
// addressing, descriptions, slot classification, the think table mapping and
// the round trips between the port's state and the 7003-byte image.

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <random>

#include "assets/exe_image.h"
#include "assets/game_data.h"
#include "core/config.h"
#include "frontend/game_flow.h"
#include "frontend/save_menu.h"
#include "frontend/save_slots.h"
#include "game/save_game.h"
#include "test.h"
#include "viewer/drive_scene.h"

namespace {

std::unique_ptr<q::GameData> open_data() {
    std::string dir = qtest::data_dir();
    if (dir.empty() || !std::filesystem::is_directory(dir)) SKIP("QUARANTINE_DATA not set");
    return std::make_unique<q::GameData>(dir);
}

}  // namespace

TEST("save: block table: 104 blocks from offset 41 to 7003, one overlap") {
    const auto& b = q::save::blocks();
    CHECK_EQ(b.size(), 104u);
    CHECK_EQ(b[0].file_off, 41);
    CHECK_EQ(b[103].file_off + b[103].size, 7003);
    int overlaps = 0;
    for (size_t i = 0; i < b.size(); ++i)
        for (size_t j = i + 1; j < b.size(); ++j)
            if (b[i].addr < b[j].addr + b[j].size && b[j].addr < b[i].addr + b[i].size) {
                ++overlaps;
                CHECK_EQ(b[i].addr, 0x93508u);  // fare_selector, inside the fare block
                CHECK_EQ(b[j].addr, 0x934f8u);
            }
    CHECK_EQ(overlaps, 1);
}

TEST("save: block and think tables match SKIPIT.EXE") {
    auto data = open_data();
    if (!data->exists("skipit.exe")) SKIP("no SKIPIT.EXE");
    auto exe = q::ExeImage::parse(data->read("skipit.exe"));
    CHECK(exe.has_value());
    CHECK(q::save::block_table_matches(*exe));
    CHECK(q::save::think_table_matches(*exe));
}

TEST("save: addressing: spot offsets, the fare_selector duplicate, s16 wrap") {
    q::save::SaveImage img;
    img.put16(0x9391a, 3);
    CHECK_EQ(img.bytes[41], 3);
    img.put16(0x93920, 400);
    CHECK_EQ(img.bytes[43] | (img.bytes[44] << 8), 400);
    img.put16(0x93926, 40000);  // cash wraps like the original's word
    CHECK_EQ(img.bytes[6551] | (img.bytes[6552] << 8), 40000);
    CHECK_EQ(img.s16(0x93926), 40000 - 65536);
    img.put16(0x93508, -7);  // both copies written ...
    CHECK_EQ(img.bytes[233], 0xf9);
    CHECK_EQ(img.bytes[6571], 0xf9);
    img.bytes[233] = 1;  // ... and block 75's copy is the one read
    CHECK_EQ(img.s16(0x93508), -7);
    img.put32(q::save::kObjTable + 0x7c * 5, 19);
    CHECK_EQ(img.bytes[311 + 124 * 5], 19);
    CHECK_EQ(img.think_dword(5), 19u);
    img.put16(0x93140, 0x1234);
    CHECK_EQ(img.bytes[6587], 0x34);
    img.put16(0x8ed50, 9);
    CHECK_EQ(img.bytes[6747], 9);
    CHECK_THROWS(img.put16(0x12345, 1));    // not saved
    CHECK_THROWS(img.s32(0x9391a));         // crosses a block end
}

TEST("save: description encoding: 17 characters of A-Z 0-9 space, spaces, then 0") {
    const auto d = q::save::encode_description("zone 1, cash $99 and more text");
    const std::string want = "ZONE 1 CASH 99 AN";  // lower case upper-cased, others dropped, 17 kept
    for (size_t i = 0; i < want.size(); ++i) CHECK_EQ(d[i], static_cast<uint8_t>(want[i]));
    for (size_t i = want.size(); i < 39; ++i) CHECK_EQ(d[i], ' ');
    CHECK_EQ(d[39], 0);
    q::save::SaveImage img;
    img.set_description("abc");
    CHECK_EQ(img.bytes[40], 0);  // file byte 40
    CHECK(img.description() == std::string("ABC") + std::string(37, ' '));
}

TEST("save: slot classification and the shipped placeholders") {
    const auto e = q::save::empty_slot_file();
    CHECK(q::save::classify(std::nullopt) == q::save::SlotState::Missing);
    CHECK(q::save::classify(std::span<const uint8_t>(e)) == q::save::SlotState::Empty);
    CHECK(q::save::classify(std::span<const uint8_t>()) == q::save::SlotState::Empty);
    CHECK(q::save::slot_description(e) == "NO GAME SAVED  " + std::string(25, ' '));
    q::save::SaveImage img = q::save::new_game_base();
    img.bytes[0] = '1';
    for (int s = 0; s < 50; ++s) img.put32(q::save::kObjTable + 0x7c * static_cast<uint32_t>(s), -1);
    img.put16(0x9391a, 1);
    std::vector<uint8_t> f = q::save::serialise(img);
    CHECK_EQ(f.size(), 7003u);
    CHECK(q::save::classify(std::span<const uint8_t>(f)) == q::save::SlotState::Valid);
    f.push_back(0);  // extra bytes are ignored
    CHECK(q::save::parse(f).has_value());
    f.resize(7002);  // short
    CHECK(q::save::classify(std::span<const uint8_t>(f)) == q::save::SlotState::Corrupt);
    img.put16(0x9391a, 5);  // SCITY is never saved
    f = q::save::serialise(img);
    CHECK(q::save::classify(std::span<const uint8_t>(f)) == q::save::SlotState::Corrupt);
    img.put16(0x9391a, 0);
    img.put32(q::save::kObjTable + 0x7c * 7, 125);  // past the think table
    f = q::save::serialise(img);
    CHECK(q::save::classify(std::span<const uint8_t>(f)) == q::save::SlotState::Corrupt);
    CHECK(!q::save::parse(f).has_value());

    auto data = open_data();
    int n = 0;
    for (int i = 0; i < 5; ++i) {
        const std::string name = "save" + std::to_string(i) + ".gam";
        if (!data->exists(name)) continue;
        const std::vector<uint8_t> file = data->read(name);
        CHECK(q::save::classify(std::span<const uint8_t>(file)) == q::save::SlotState::Empty);
        CHECK(q::save::slot_description(file).substr(0, 13) == "NO GAME SAVED");
        ++n;
    }
    if (n == 0) SKIP("no SAVEn.GAM in the game directory");
}

TEST("save: think mapping: every port think round-trips, every index maps, 125+ is rejected") {
    using q::Think;
    // Every index 0..124 maps to a port value and back to itself (with the
    // tag or slot it implies).
    for (int idx = 0; idx < q::save::kThinkCount; ++idx) {
        // System thinks in their own slot, everything else in a pool slot.
        int slot = 12;
        for (int s : {0, 1, 2, 3, 48, 49}) {
            q::GameObject t;
            q::save::think_from_index(idx, s, 0, t);
            if (t.think == Think::System) slot = s;
        }
        q::GameObject o;
        CHECK(q::save::think_from_index(idx, slot, 0, o));
        int back = q::save::think_index(o, slot);
        if (idx == 106) CHECK_EQ(slot, 1);
        if (idx == 109) CHECK_EQ(slot, 0);
        if (back != idx) {
            std::ostringstream os;
            os << "index " << idx << " -> think " << static_cast<int>(o.think) << " tag " << o.tag << " -> " << back;
            throw qtest::Failure{os.str()};
        }
    }
    q::GameObject o;
    CHECK(!q::save::think_from_index(125, 12, 0, o));
    // Free slots: -1 outside the pool, the idle think inside.
    o = q::GameObject{};
    CHECK_EQ(q::save::think_index(o, 5), -1);
    CHECK_EQ(q::save::think_index(o, 10), 21);
    CHECK(q::save::think_from_index(-1, 29, 0, o));
    CHECK(o.think == Think::StreetIdle);
    CHECK(q::save::think_from_index(-1, 30, 0, o));
    CHECK(o.think == Think::Free);
    // System by slot.
    o.think = Think::System;
    o.orig_think = -1;
    const int sys[6][2] = {{0, 57}, {1, 105}, {2, 110}, {3, 99}, {48, 108}, {49, 20}};
    for (const auto& [s, i] : sys) CHECK_EQ(q::save::think_index(o, s), i);
    // Every port think except the special ones has an index of its own.
    for (int t = 0; t <= static_cast<int>(Think::Opaque); ++t) {
        q::GameObject g;
        g.think = static_cast<Think>(t);
        if (g.think == Think::Free || g.think == Think::System || g.think == Think::Opaque) continue;
        g.tag = g.think == Think::MobSpawner ? 2 : 40;
        const int i = q::save::think_index(g, 15);
        CHECK(i >= 0 && i < q::save::kThinkCount);
        q::GameObject back;
        CHECK(q::save::think_from_index(i, 15, g.think == Think::TagInit ? 40 : 0, back));
        CHECK(back.think == g.think);
    }
    // Tags: each map tag's init, read back with the cell's tag.
    for (int tag = 1; tag < 64; ++tag) {
        const int i = q::save::tag_think_index(tag);
        if (i < 0) continue;
        q::GameObject g;
        g.think = Think::TagInit;
        g.tag = tag;
        CHECK_EQ(q::save::think_index(g, 20), i);
        q::GameObject back;
        CHECK(q::save::think_from_index(i, 20, tag, back));
        if (tag == 54) { CHECK(back.think == Think::ToiletInit); continue; }
        CHECK(back.think == Think::TagInit);
        CHECK_EQ(back.tag, tag);
    }
    // The ped inits: ambient without a tag cell, the tag's init with one.
    CHECK(q::save::think_from_index(7, 20, 0, o));
    CHECK(o.think == Think::PedWalker);
    CHECK(q::save::think_from_index(7, 20, 45, o));
    CHECK(o.think == Think::TagInit);
    CHECK_EQ(o.tag, 45);
    // An index the port does not run stays opaque.
    CHECK(q::save::think_from_index(37, 20, 0, o));  // the unused tracer wall gun 0x4e0c8
    CHECK(o.think == Think::Opaque);
    CHECK_EQ(o.orig_think, 37);
    CHECK_EQ(q::save::think_index(o, 20), 37);
    // The street objects run (actors_spec §6.3).
    const std::pair<int, Think> street[] = {{22, Think::Disc},     {24, Think::HangBomb}, {26, Think::Balloon},
                                            {28, Think::Barrel},   {35, Think::Launcher}, {42, Think::Spikes},
                                            {53, Think::Drone},    {55, Think::DroneBomb},
                                            {117, Think::FlyerPlasma}};  // the flyers' bolt
    for (const auto& [i, th] : street) {
        CHECK(q::save::think_from_index(i, 20, 0, o));
        CHECK(o.think == th);
    }
}

// ---------------------------------------------------------------------------
// Sessions: port -> bytes -> port and bytes -> port -> bytes (§4.7 tests 6-9)

namespace {

constexpr uint32_t kTestBase = 0x01234560;  // a made-up map heap address
const char* const kDesc = "TEST SAVE";

// The fare spot hail of test_fares.cpp: the cab next to a fare, then into its cell.
bool hail(q::DriveScene& s, int skip = 0) {
    const q::Level& lv = s.level();
    q::DriveInput idle;
    for (int y = 6; y < lv.map.height; ++y)
        for (int x = 0; x < lv.map.width; ++x) {
            if (lv.map.at(x, y).tag() < 60 || skip-- > 0) continue;
            s.player().spawn(x * 512 + 256, (y - 5) * 512 + 256, 0);
            s.simulate(idle, 60);
            s.player().spawn(x * 512 + 256, y * 512 + 200, 0);
            for (int i = 0; i < 20 && !s.map(); ++i) s.simulate(idle, 1);
            if (s.map()) return true;
        }
    return false;
}

void close_map(q::DriveScene& s) {
    q::DriveInput idle;
    for (int i = 0; i < 3000 && s.map(); ++i) s.simulate(idle, 1);
}

// Drives around for a while: traffic, peds and tag objects fill the table.
void drive_a_bit(q::DriveScene& s, int frames) {
    q::DriveInput in;
    in.up = true;
    for (int i = 0; i < frames && !s.sub_screen(); ++i) {
        in.left = (i / 40) % 3 == 0;
        in.fire = (i % 50) < 3;
        s.simulate(in, 1);
    }
}

// Every mapped field of the two sessions (§1); the load-time resets of §3.4
// (speed_fx, the rubble count in the original) are compared by the callers.
std::string compare_sessions(q::DriveScene& a, q::DriveScene& b, bool cells) {
    std::ostringstream err;
    auto eq = [&](const char* what, auto x, auto y) {
        if (!(x == y)) err << what << ": " << +x << " != " << +y << "\n";
    };
    const q::GameState& g = a.game();
    const q::GameState& h = b.game();
#define F(f) eq(#f, g.f, h.f)
    F(zone); F(cash); F(clock_seconds); F(clock_minutes); F(clock_hours); F(per_second_last);
    F(passenger); F(fare_selector); F(fare_mission_k); F(fare_value); F(fare_elapsed); F(fare_limit);
    F(fare_waiting); F(fare_dest_gx); F(fare_dest_gy); F(target_x); F(target_y); F(target_kind); F(target_label);
    F(pickup_ping); F(fare_ped_slot1); F(ready_to_board); F(missions_completed); F(mission_progress);
    F(fares_until_mission); F(passenger_sprite_idx); F(fares_field); F(mission_type); F(mission_state);
    F(mission_count); F(mission_target_obj); F(clock_min); F(clock_sec); F(clock_last); F(package_tossed);
    F(boss_max_hp); F(mission_speed); F(gang_target);
    F(look.body); F(look.head); F(look.face); F(look.hair); F(look.extra); F(look.hat); F(look.top);
    F(ticker.id); F(ticker.pos); F(ticker.count);
    if (cells) F(fare_dest_cell);
#undef F
    for (size_t i = 0; i < 64; ++i) eq("missil", g.missil.mp[i], h.missil.mp[i]);
    eq("rubble", g.rubble.size(), h.rubble.size());
    for (size_t i = 0; i < std::min(g.rubble.size(), h.rubble.size()); ++i) {
        eq("rubble.x1", g.rubble[i].x1, h.rubble[i].x1);
        eq("rubble.h", g.rubble[i].h, h.rubble[i].h);
    }
    const q::Player::SaveState p = a.player().save_state(), r = b.player().save_state();
#define P(f) eq(#f, p.f, r.f)
    P(x8); P(y8); P(cam_x); P(cam_y); P(cam_z); P(heading); P(view_heading); P(speed); P(nitro_timer);
    P(bump_step); P(bump_row); P(knockback_mag); P(knockback_dir); P(airborne); P(jump_bounces); P(vz);
    P(jump_phase); P(spin_frames); P(spin_dir); P(water_state); P(stock.hull); P(stock.armour_level);
    P(stock.armour); P(stock.nitro); P(stock.battery_type); P(stock.battery_charge); P(battery_flash_ctr);
    P(hazard_ctr);
#undef P
    const q::WeaponState& w = a.objects().weapons();
    const q::WeaponState& v = b.objects().weapons();
#define W(f) eq(#f, w.f, v.f)
    W(inv.current); W(mortar_zone); W(zone_x); W(zone_y); W(wave_x); W(wave_y); W(wave_active);
    W(wave_heading); W(flash_left); W(flash_right); W(front_flag);
#undef W
    for (size_t i = 0; i < 6; ++i) {
        eq("inv.level", w.inv.level[i], v.inv.level[i]);
        eq("inv.ammo", w.inv.ammo[i], v.inv.ammo[i]);
    }
    for (int slot = 0; slot < 50; ++slot) {
        const q::GameObject& o = a.objects().obj(slot);
        const q::GameObject& u = b.objects().obj(slot);
        const std::string at = "slot " + std::to_string(slot) + " ";
        auto oe = [&](const char* f, int x, int y) { eq((at + f).c_str(), x, y); };
        // The think: free pool slots come back as the idle think.
        q::Think t = o.think;
        if (t == q::Think::Free && slot >= 10 && slot < 30) t = q::Think::StreetIdle;
        oe("think", static_cast<int>(t), static_cast<int>(u.think));
        if (t == q::Think::TagInit || t == q::Think::MobSpawner) oe("tag", o.tag, u.tag);
        const bool ped = q::save::is_ped_record(o);
#define O(f) oe(#f, o.f, u.f)
        O(z); O(x); O(y); O(vx); O(vy); O(lane); O(size); O(cls); O(group_index); O(type); O(last_block);
        O(cooldown); O(variant); O(fall); O(vz); O(radius); O(seq_timer); O(half_height); O(hp); O(state);
        O(lane_dir); O(speed); O(target_speed); O(turn_sign); O(heading); O(target_heading); O(weapon_rear);
        O(scratch60); O(scratch62); O(attack_mode); O(mass); O(mission); O(goal_mode); O(goal_x); O(goal_y);
        oe("frame", o.frame & 0xff, u.frame);
        oe("hit_cause", o.hit_cause & 0xff, u.hit_cause);
        oe("tint", static_cast<int8_t>(o.tint), u.tint);
        if (ped) {
            oe("walk_timer", static_cast<int8_t>(o.walk_timer), u.walk_timer);
            O(walk_phase); O(pause); O(cross_line); O(step); O(wait); O(block_lock); O(undo_timer);
            O(pending_turn); O(special);
        } else {
            oe("spin", static_cast<int8_t>(o.spin), u.spin);
            O(body_angle); O(junction_latch); O(fire_step); O(turret_target); O(flyer_step); O(junction_phase);
            O(knock); O(knock_dir); O(weapon_front);
        }
        if (cells) O(tag_cell);
#undef O
    }
    return err.str();
}

// A game in zone 1 with a passenger aboard after some driving.
std::unique_ptr<q::DriveScene> fare_session(const q::GameData& data) {
    auto s = std::make_unique<q::DriveScene>(data, 1);
    s->new_game(1);
    s->game().cash = 40000;  // wraps to a negative s16 in the file, like the original's word
    if (!hail(*s)) return nullptr;
    s->map()->key_down(q::Key::Y);
    close_map(*s);
    drive_a_bit(*s, 300);
    return s;
}

}  // namespace

TEST("save session: port -> bytes -> port keeps every mapped field (fare aboard, learned map base)") {
    auto data = open_data();
    auto a = fare_session(*data);
    CHECK(a != nullptr);
    CHECK(a->game().passenger);
    a->game().cash = 40000;
    a->player().set_battery(2, 77);
    a->player().set_battery_counters(3, 41);
    a->game().rubble.push_back({11, 38, 1, 0});
    int live = 0;
    for (int slot = 0; slot < 50; ++slot) live += a->objects().obj(slot).think != q::Think::Free &&
                                                  a->objects().obj(slot).think != q::Think::StreetIdle;
    CHECK(live > 8);  // traffic, peds, effects and the system slots
    const q::save::MapBase learned{kTestBase, true};
    const q::save::SaveImage img = q::save::capture(a->save_session(), q::save::new_game_base(), learned, kDesc);
    CHECK(img.valid());
    CHECK_EQ(img.s16(0x93926), 40000 - 65536);
    std::vector<uint8_t> file = q::save::serialise(img);
    CHECK(q::save::classify(std::span<const uint8_t>(file)) == q::save::SlotState::Valid);
    auto parsed = q::save::parse(file);
    CHECK(parsed.has_value());

    q::DriveScene b(*data, 3);  // a fresh game, in another zone
    q::save::MapBase mb;        // nothing learned
    b.load_game(*parsed, mb);
    CHECK(mb.learned);  // the passenger's destination reveals B
    CHECK_EQ(mb.value, kTestBase);
    a->game().cash = 40000 - 65536;  // (what the original's word holds)
    const std::string diff = compare_sessions(*a, b, true);
    if (!diff.empty()) throw qtest::Failure{diff.substr(0, 2000)};
    // The load-time resets (§3.4): stopped, paused, game time 0, rubble back in the map (fix).
    CHECK_EQ(b.player().save_state().speed_fx, 0);
    CHECK(b.paused());
    CHECK_EQ(b.player_state(), 2);
    CHECK_EQ(b.overlay(), 0);
    CHECK_EQ(b.game().game_seconds, 0);
    CHECK_EQ(b.level().map.at(11, 38).block(), 0x7f);
    for (int i = 10; i < 30; ++i) {
        const q::Think t = b.objects().obj(i).think;
        CHECK(t != q::Think::Free);
    }
}

TEST("save session: bytes -> port -> bytes is the identity, raw bytes survive") {
    auto data = open_data();
    auto a = fare_session(*data);
    CHECK(a != nullptr);
    const q::save::MapBase learned{kTestBase, true};
    const q::save::SaveImage img = q::save::capture(a->save_session(), q::save::new_game_base(), learned, kDesc);

    // apply + capture with no step in between: identical.
    auto reload = [&](const q::save::SaveImage& in) {
        auto s = std::make_unique<q::DriveScene>(*data, q::save::saved_zone(in));
        q::save::MapBase mb = learned;
        q::save::Session ss = s->save_session();
        q::save::apply(in, ss, mb);
        s->objects().load_reset();
        return s;
    };
    auto b = reload(img);
    q::save::SaveImage again = q::save::capture(b->save_session(), img, learned, kDesc);
    CHECK(again.bytes == img.bytes);

    // The raw bytes: whatever the port does not write comes from the base.
    q::save::SaveImage zeros, ones;
    ones.bytes.fill(0xff);
    const q::save::SaveImage c0 = q::save::capture(b->save_session(), zeros, learned, kDesc);
    const q::save::SaveImage c1 = q::save::capture(b->save_session(), ones, learned, kDesc);
    std::mt19937 rng(7);
    q::save::SaveImage noisy = img;
    int raw = 0;
    for (size_t i = 0; i < q::save::kImageSize; ++i)
        if (c0.bytes[i] != c1.bytes[i]) {
            noisy.bytes[i] = static_cast<uint8_t>(rng());
            ++raw;
        }
    CHECK(raw > 300);  // R blocks, the word gaps, unmodelled object bytes, rubble past the count
    auto c = reload(noisy);
    const q::save::SaveImage back = q::save::capture(c->save_session(), noisy, learned, kDesc);
    CHECK(back.bytes == noisy.bytes);

    // Through the full load (DriveScene::load_game) only player_physics_init's speed_fx differs.
    q::DriveScene d(*data, 0);
    q::save::MapBase mb = learned;
    d.load_game(img, mb);
    q::save::SaveImage full = q::save::capture(d.save_session(), img, learned, kDesc);
    for (size_t i = 0; i < q::save::kImageSize; ++i)
        if (full.bytes[i] != img.bytes[i]) CHECK(i >= 175 && i < 179);  // block 12, 0x93418
}

TEST("save session: map base recovery and the pointers without it") {
    auto data = open_data();
    auto a = fare_session(*data);
    CHECK(a != nullptr);
    const q::save::MapBase learned{kTestBase, true};
    q::save::SaveImage img = q::save::capture(a->save_session(), q::save::new_game_base(), learned, kDesc);
    const q::Level& lv = a->level();
    // Exact, from a regular fare (type 0) ...
    CHECK_EQ(img.s16(0x9390e), 0);
    CHECK_EQ(q::save::recover_map_base(img, lv).value_or(0), kTestBase);
    // ... and from a PACKAGE (type 7: the rect's corner cell, gx = x1*512 + 256 + ox*256).
    q::save::SaveImage pkg = img;
    pkg.put16(0x9390e, 7);
    const int w = lv.map.width;
    pkg.put32(0x9350c, 118 * 512 + 256 + 98 * 256);
    pkg.put32(0x93510, 13 * 512 + 256 + 205 * 256);
    pkg.put32(0x934f8, kTestBase + 2u * static_cast<uint32_t>(13 * w + 118));
    CHECK_EQ(q::save::recover_map_base(pkg, lv).value_or(0), kTestBase);
    // Without a passenger: the objects' cell pointers vote.
    q::save::SaveImage nop = img;
    nop.put16(0x88c4c, 0);
    int ptrs = 0;
    for (int s = 0; s < 50; ++s) ptrs += a->objects().obj(s).tag_cell >= 0;
    CHECK(ptrs > 0);  // tag objects (parked cars, peds, generators) hold their cells
    CHECK_EQ(q::save::recover_map_base(nop, lv).value_or(0), kTestBase);
    // With B never learned, +0x6c is written as 0 and the cells come back as none.
    const q::save::SaveImage blind = q::save::capture(a->save_session(), q::save::new_game_base(), q::save::MapBase{}, kDesc);
    for (int s = 0; s < 50; ++s) {
        const auto rec = blind.object(s);
        CHECK_EQ(rec[0x6c] | rec[0x6d] | rec[0x6e] | rec[0x6f], 0);
    }
    q::save::SaveImage no_fare = blind;
    no_fare.put16(0x88c4c, 0);
    CHECK(!q::save::recover_map_base(no_fare, lv).has_value());
    // The fare destination still round-trips through the placeholder base.
    q::DriveScene b(*data, 1);
    q::save::MapBase mb;
    b.load_game(blind, mb);
    CHECK_EQ(mb.learned, q::save::kDefaultMapBaseMeasured);
    CHECK_EQ(b.game().fare_dest_cell, a->game().fare_dest_cell);
    for (int s = 0; s < 50; ++s) CHECK_EQ(b.objects().obj(s).tag_cell, -1);
}

TEST("save session: a loaded fare continues to the drop-off and pays") {
    auto data = open_data();
    auto a = fare_session(*data);
    CHECK(a != nullptr);
    const int dest = a->game().fare_dest_cell;
    const int cash = a->game().cash;
    const q::save::SaveImage img = q::save::capture(a->save_session(), q::save::new_game_base(), q::save::MapBase{}, kDesc);
    q::DriveScene b(*data, 1);
    q::save::MapBase mb;
    b.load_game(img, mb);
    CHECK(b.paused());
    q::DriveInput idle;
    b.simulate(idle, 5);
    CHECK_EQ(b.game().fare_elapsed, a->game().fare_elapsed);  // paused: nothing runs
    b.key_down(q::Key::Count);  // any key resumes (pause_loop)
    CHECK(!b.paused());
    const int w = b.level().map.width;
    b.player().spawn(dest % w * 512 + 256, dest / w * 512 + 256, 0);
    for (int i = 0; i < 5 && !b.map(); ++i) b.simulate(idle, 1);
    CHECK(b.map() != nullptr);
    CHECK_EQ(b.game().map_dialog_state, 3);  // arrived on time
    const int due = b.game().fare_value;
    close_map(b);
    CHECK_EQ(b.game().cash, static_cast<int16_t>(cash) + due);  // (fare_session's cash wrapped in the file)
    CHECK(!b.game().passenger);
}

TEST("save session: the final mission's fares_field and a bomb job's rubble survive a load") {
    auto data = open_data();
    q::DriveScene a(*data, 1);
    a.new_game(1);
    q::GameState& g = a.game();
    g.mission_progress = 2;  // DOWNTOWN CORE m2: the bomb for the cell (11, 38)
    g.fares_until_mission = -1;
    CHECK(hail(a));
    a.map()->key_down(q::Key::Y);
    close_map(a);
    q::DriveInput idle;
    a.simulate(idle, 1);
    a.player().spawn(11 * 512 + 256, 38 * 512 + 256, 0);
    a.simulate(idle, 2);
    q::DriveInput e;
    e.eject = true;
    a.simulate(e, 1);
    for (int i = 0; i < 400 && !a.map(); ++i) a.simulate(idle, 1);
    close_map(a);
    CHECK_EQ(g.rubble.size(), 1u);
    g.fares_field = 10;  // as if the zone's password mission were running
    const q::save::SaveImage img = q::save::capture(a.save_session(), q::save::new_game_base(), q::save::MapBase{}, kDesc);
    CHECK_EQ(img.s16(0x937a8), 1);
    q::DriveScene b(*data, 1);
    q::save::MapBase mb;
    b.load_game(img, mb);
    CHECK_EQ(b.game().fares_field, 10);       // level_start's 60 is not applied (fix)
    CHECK_EQ(b.game().rubble.size(), 1u);     // the count is not cleared (fix) ...
    CHECK_EQ(b.level().map.at(11, 38).block(), 0x7f);  // ... and the rubble is back in the map
}

TEST("save session: opaque objects survive a load and a save, then leave") {
    auto data = open_data();
    auto a = fare_session(*data);
    CHECK(a != nullptr);
    q::save::SaveImage img = q::save::capture(a->save_session(), q::save::new_game_base(), q::save::MapBase{}, kDesc);
    // The unused tracer wall gun (index 37) in pool slot 25 and its unreferenced
    // setup (38) in group-2 slot 40, with odd bytes.
    for (int slot : {25, 40}) {
        auto rec = img.object(slot);
        for (size_t i = 0; i < rec.size(); ++i) rec[i] = static_cast<uint8_t>(i * 7 + static_cast<size_t>(slot));
        rec[0x6c] = rec[0x6d] = rec[0x6e] = rec[0x6f] = 0;
        img.put32(q::save::kObjTable + 0x7c * static_cast<uint32_t>(slot), slot == 25 ? 37 : 38);
    }
    q::DriveScene b(*data, 1);
    q::save::MapBase mb;
    b.load_game(img, mb);
    CHECK(b.objects().obj(25).think == q::Think::Opaque);
    CHECK(b.objects().obj(40).think == q::Think::Opaque);
    const q::save::SaveImage again = q::save::capture(b.save_session(), img, mb, kDesc);
    for (int slot : {25, 40})
        CHECK(std::equal(again.object(slot).begin(), again.object(slot).end(), img.object(slot).begin()));
    b.key_down(q::Key::Count);
    q::DriveInput idle;
    b.simulate(idle, 1);
    CHECK(b.objects().obj(40).think == q::Think::Free);  // outside the pool: freed on its first think
    const q::save::SaveImage later = q::save::capture(b.save_session(), img, mb, kDesc);
    CHECK_EQ(later.think_dword(40), 0xffffffffu);
    // obj_kill_self only clears the think; the bytes the port does not model are zero once the slot is respawned.
    for (int off : {0x06, 0x07, 0x18, 0x19, 0x1a, 0x1b, 0x1c, 0x1d, 0x1e, 0x1f, 0x23, 0x45, 0x67, 0x6a, 0x6b})
        CHECK_EQ(later.object(40)[static_cast<size_t>(off)], 0);
}

TEST("save session: the street objects round-trip with their fields at the original's offsets") {
    auto data = open_data();
    q::DriveScene a(*data, 1);
    q::DriveInput idle;
    a.simulate(idle, 3);
    const auto cab = a.player().cab_state();
    // One record of each street kind (actors_spec §6.3, save_format_spec §2.3).
    struct Rec { int slot; q::Think think; int index, cls, state, hp, z, radius, hh, size; };
    const Rec recs[] = {
        {20, q::Think::Disc, 22, 5, 1, 1, 14, 10, 10, 256},       {21, q::Think::HangBomb, 24, 6, 3, 0, 4, 0, 20, 512},
        {22, q::Think::Balloon, 26, 10, 1, 1, -12, 10, 20, 256},  {23, q::Think::Barrel, 28, 0, 2, 2, 10, 10, 10, 256},
        {24, q::Think::Spikes, 42, 8, 1, 1000, 16, 10, 10, 256},  {25, q::Think::Launcher, 35, -1, 1, 0, -80, 0, 0, 0},
        {26, q::Think::Drone, 53, -1, 1, 0, -91, 16, 0, 1024},    {40, q::Think::DroneBomb, 55, 99, 1, 0, -60, 10, 10, 0x138},
    };
    for (const Rec& r : recs) {
        q::GameObject& o = a.objects().obj(r.slot);
        o = q::GameObject{};
        o.think = r.think;
        o.cls = r.cls;
        o.state = r.state;
        o.hp = r.hp;
        o.z = r.z;
        o.radius = r.radius;
        o.half_height = r.hh;
        o.size = r.size;
        o.x = cab.x + 300 + 40 * r.slot;
        o.y = cab.y + 200;
        o.frame = r.slot & 7;
        o.variant = r.slot - 17;          // +0x34: spike cooldown, launcher timer, drone age, bomb vz
        o.turret_target = r.slot & 1;     // +0x36: spike phase, drone drop cooldown
        o.fall = 3;                       // +0x3a: launcher pattern index
        o.lane_dir = 0x5a0 + r.slot;      // +0x4a: a16 (drum, bombs) or degrees
        o.speed = 7 + r.slot;             // +0x4c
        o.heading = 33;                   // +0x52
        o.cooldown = r.think == q::Think::Drone ? 1 : 0;  // +0x32: the drone's drop kind
        o.vx = -3;
        o.vy = 5;
    }
    a.objects().obj(20).tag_cell = (cab.y >> 9) * a.level().map.width + (cab.x >> 9) + 2;
    const q::save::MapBase learned{kTestBase, true};
    const q::save::SaveImage img = q::save::capture(a.save_session(), q::save::new_game_base(), learned, kDesc);
    for (const Rec& r : recs) {
        CHECK_EQ(img.think_dword(r.slot), static_cast<uint32_t>(r.index));
        const auto rec = img.object(r.slot);
        auto w16 = [&](int off) { return static_cast<int16_t>(rec[static_cast<size_t>(off)] | (rec[static_cast<size_t>(off) + 1] << 8)); };
        CHECK_EQ(w16(0x24), r.cls);
        CHECK_EQ(w16(0x48), r.state);
        CHECK_EQ(w16(0x46), r.hp);
        CHECK_EQ(w16(0x04), r.z);
        CHECK_EQ(w16(0x3e), r.radius);
        CHECK_EQ(w16(0x42), r.hh);
        CHECK_EQ(w16(0x16), r.size);
        CHECK_EQ(w16(0x34), r.slot - 17);
        CHECK_EQ(w16(0x36), r.slot & 1);
        CHECK_EQ(w16(0x3a), 3);
        CHECK_EQ(w16(0x4a), 0x5a0 + r.slot);
        CHECK_EQ(w16(0x4c), 7 + r.slot);
        CHECK_EQ(w16(0x52), 33);
        CHECK_EQ(static_cast<int>(rec[0x20]), r.slot & 7);
    }
    CHECK_EQ(img.u32(q::save::kObjTable + 0x7c * 20 + 0x6c),
             kTestBase + 2u * static_cast<uint32_t>(a.objects().obj(20).tag_cell));
    q::DriveScene b(*data, 3);
    q::save::MapBase mb = learned;
    b.load_game(img, mb);
    const std::string diff = compare_sessions(a, b, true);
    if (!diff.empty()) throw qtest::Failure{diff.substr(0, 2000)};
    for (const Rec& r : recs) CHECK(b.objects().obj(r.slot).think == r.think);
    // They run again after the load: the drone flies on, the launcher counts down.
    b.key_down(q::Key::Count);  // (leaves the pause)
    const int drone_x = b.objects().obj(26).x, drone_y = b.objects().obj(26).y;
    b.simulate(idle, 1);
    CHECK(b.objects().obj(26).think == q::Think::Drone);
    CHECK(b.objects().obj(26).x != drone_x || b.objects().obj(26).y != drone_y);
    CHECK_EQ(b.objects().obj(25).variant, 25 - 17 - 1);
    CHECK(b.objects().obj(24).think == q::Think::Spikes);
}

TEST("save session: a flyer mid-flight and its plasma bolt round-trip and fly on after the load") {
    auto data = open_data();
    q::DriveScene a(*data, 2);
    q::DriveInput idle;
    // The first periodic spinner, brought down over the cab so that it fires.
    int fs = -1;
    for (int f = 0; f < 400 && fs < 0; ++f) {
        a.simulate(idle, 1);
        for (int i = 10; i < 30; ++i) {
            const q::GameObject& o = a.objects().obj(i);
            if (o.think == q::Think::Vehicle && o.type == 11 && o.state == 22 && o.attack_mode == 5) fs = i;
        }
    }
    CHECK(fs >= 0);
    q::GameObject& f = a.objects().obj(fs);
    const auto cab = a.player().cab_state();
    f.x = cab.x + 300;
    f.y = cab.y + 200;
    f.z = -95;
    f.speed = f.target_speed = 0;
    f.cooldown = 0;
    f.vz = 150;
    int bolt = -1;
    for (int n = 0; n < 3 && bolt < 0; ++n) {
        a.simulate(idle, 1);
        for (int k = 30; k < 48; ++k)
            if (a.objects().obj(k).think == q::Think::FlyerPlasma) bolt = k;
    }
    CHECK(bolt >= 0);
    CHECK_EQ(f.last_block, 1);  // the SPINNER flag (+0x2e)
    const q::save::MapBase learned{kTestBase, true};
    const q::save::SaveImage img = q::save::capture(a.save_session(), q::save::new_game_base(), learned, kDesc);
    CHECK_EQ(img.think_dword(fs), 19u);    // enemy_vehicle_think
    CHECK_EQ(img.think_dword(bolt), 117u);  // enemy_plasma_think 0x49778
    const auto rec = img.object(fs);
    auto w16 = [&](int off) { return static_cast<int16_t>(rec[static_cast<size_t>(off)] | (rec[static_cast<size_t>(off) + 1] << 8)); };
    CHECK_EQ(w16(0x48), 22);
    CHECK_EQ(w16(0x64), 5);  // amode
    CHECK_EQ(w16(0x28), 11);
    CHECK_EQ(w16(0x04), f.z);
    CHECK_EQ(w16(0x3c), f.vz);  // the attack countdown
    CHECK_EQ(w16(0x3a), f.fall);
    CHECK_EQ(w16(0x2e), 1);
    CHECK_EQ(w16(0x32), f.cooldown);
    const auto brec = img.object(bolt);
    auto b16 = [&](int off) { return static_cast<int16_t>(brec[static_cast<size_t>(off)] | (brec[static_cast<size_t>(off) + 1] << 8)); };
    CHECK_EQ(b16(0x4a), a.objects().obj(bolt).lane_dir);
    CHECK_EQ(b16(0x4c), a.objects().obj(bolt).speed);
    CHECK_EQ(b16(0x16), 0x180);
    q::DriveScene b(*data, 3);
    q::save::MapBase mb = learned;
    b.load_game(img, mb);
    const std::string diff = compare_sessions(a, b, true);
    if (!diff.empty()) throw qtest::Failure{diff.substr(0, 2000)};
    CHECK(b.objects().obj(bolt).think == q::Think::FlyerPlasma);
    b.key_down(q::Key::Count);  // (leaves the pause)
    const int bz = b.objects().obj(bolt).z, vz = b.objects().obj(fs).vz;
    b.simulate(idle, 1);
    CHECK_EQ(b.objects().obj(fs).vz, vz - 1);  // the attack run goes on
    CHECK_EQ(b.objects().obj(fs).attack_mode, 5);
    if (b.objects().obj(bolt).think == q::Think::FlyerPlasma) CHECK_EQ(b.objects().obj(bolt).z, bz + 7);
}

TEST("save session: QUARANTINE_SAVES: real saves load and re-save unchanged except the D rows") {
    const char* dir = std::getenv("QUARANTINE_SAVES");
    if (!dir) SKIP("QUARANTINE_SAVES not set");
    auto data = open_data();
    int n = 0;
    for (const auto& e : std::filesystem::directory_iterator(dir)) {
        std::ifstream f(e.path(), std::ios::binary);
        std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
        auto img = q::save::parse(bytes);
        if (!img) continue;
        q::DriveScene s(*data, q::save::saved_zone(*img));
        q::save::MapBase mb;
        q::save::Session ss = s.save_session();
        q::save::apply(*img, ss, mb);
        s.objects().load_reset();
        std::string desc = img->description().substr(0, 17);
        const q::save::SaveImage again = q::save::capture(s.save_session(), *img, mb, desc);
        // The D rows (§1): view_cam_pos, analog, drift, the MISSIL copies, the pool table, on_lift.
        auto derived = [](size_t i) {
            return (i >= 145 && i < 157) || (i >= 169 && i < 173) || (i >= 183 && i < 187) || (i >= 213 && i < 221) ||
                   (i >= 6511 && i < 6551) || (i >= 6723 && i < 6725);
        };
        for (size_t i = 0; i < q::save::kImageSize; ++i)
            if (!derived(i) && again.bytes[i] != img->bytes[i]) {
                std::ostringstream os;
                os << e.path() << ": byte " << i << " " << +img->bytes[i] << " -> " << +again.bytes[i];
                throw qtest::Failure{os.str()};
            }
        ++n;
    }
    if (n == 0) SKIP("no valid saves in QUARANTINE_SAVES");
}

// ---------------------------------------------------------------------------
// Slot files, the menu, the configuration and the whole flow

namespace {

// A fresh, empty directory under the system's temp directory (never the game's).
std::filesystem::path temp_dir(const std::string& tag) {
    static int n = 0;
    std::filesystem::path d = std::filesystem::temp_directory_path() /
                              ("quar_save_" + tag + "_" + std::to_string(std::random_device{}()) + "_" + std::to_string(n++));
    std::filesystem::remove_all(d);
    std::filesystem::create_directories(d);
    return d;
}

void write_bytes(const std::filesystem::path& p, const std::vector<uint8_t>& b) {
    std::ofstream f(p, std::ios::binary);
    f.write(reinterpret_cast<const char*>(b.data()), static_cast<std::streamsize>(b.size()));
}

std::vector<uint8_t> valid_file(int zone, const char* desc) {
    q::save::SaveImage img;
    img.bytes[0] = '1';
    img.set_description(desc);
    for (uint32_t s = 0; s < 50; ++s) img.put32(q::save::kObjTable + 0x7c * s, -1);
    img.put16(0x9391a, zone);
    return q::save::serialise(img);
}

}  // namespace

TEST("save slots: case-insensitive lookup, upper-case names, placeholders for the other slots") {
    const auto dir = temp_dir("slots");
    q::SaveSlots slots(dir);
    for (int i = 0; i < 5; ++i) CHECK(!slots.read(i).has_value());
    write_bytes(dir / "save2.gam", valid_file(2, "LOWER"));  // the original's lower-case name
    CHECK(slots.find(2).has_value());
    CHECK_EQ(slots.read(2)->size(), 7003u);
    int written = 0;
    slots.on_written = [&] { ++written; };
    const std::vector<uint8_t> f = valid_file(1, "ONE");
    std::string err;
    CHECK(slots.write(1, f, &err));
    CHECK_EQ(written, 1);
    CHECK(std::filesystem::exists(dir / "SAVE1.GAM"));
    CHECK(slots.read(1) == f);
    // The other slots got the original's placeholder, the existing one kept its name and bytes.
    for (int i : {0, 3, 4}) {
        auto b = slots.read(i);
        CHECK(b.has_value());
        CHECK_EQ(b->size(), 16u);
        CHECK(q::save::classify(std::span<const uint8_t>(*b)) == q::save::SlotState::Empty);
    }
    CHECK(slots.find(2)->filename() == "save2.gam");
    CHECK(slots.write(2, valid_file(3, "OVER")));
    CHECK(slots.find(2)->filename() == "save2.gam");  // reused, not duplicated
    CHECK(!std::filesystem::exists(dir / "SAVE2.GAM") || std::filesystem::equivalent(dir / "SAVE2.GAM", dir / "save2.gam"));
    CHECK_EQ(q::save::saved_zone(*q::save::parse(*slots.read(2))), 3);
    q::SaveSlots none;
    CHECK(!none.write(0, f, &err));
    std::filesystem::remove_all(dir);
}

TEST("config: save_dir and map_base") {
    q::Config c = q::parse_config("[game]\nsave_dir = /dos/games/quaran\nmap_base = 0x1A2b40\n");
    CHECK(c.save_dir == "/dos/games/quaran");
    CHECK(c.map_base.has_value());
    CHECK_EQ(*c.map_base, 0x1a2b40u);
    CHECK(c.warnings.empty());
    q::Config d = q::parse_config("[game]\nmap_base = 1715008\n");
    CHECK_EQ(d.map_base.value_or(0), 1715008u);
    q::Config bad = q::parse_config("[game]\nmap_base = 0x123\nmap_base = zz\n");  // odd, not a number
    CHECK(!bad.map_base.has_value());
    CHECK_EQ(bad.warnings.size(), 2u);
}

TEST("save menu: browse, the empty-slot message, the 17-character description, save and load") {
    auto data = open_data();
    const q::UiText ui = q::UiText::load(*data);
    std::vector<std::vector<uint8_t>> files(5);
    files[1] = valid_file(1, "SLOT ONE");
    files[3] = {'1', 'X'};  // corrupt
    auto e = q::save::empty_slot_file();
    files[0].assign(e.begin(), e.end());
    int saved_slot = -1;
    std::string saved_desc;
    q::SaveLoadMenu::Host host;
    host.read = [&](int i) -> std::optional<std::vector<uint8_t>> {
        if (files[static_cast<size_t>(i)].empty()) return std::nullopt;  // slots 2 and 4: no file
        return files[static_cast<size_t>(i)];
    };
    host.save = [&](int i, const std::string& d) {
        saved_slot = i;
        saved_desc = d;
        files[static_cast<size_t>(i)] = valid_file(1, d.c_str());
        return true;
    };
    const q::Indexed8 prev(320, 200, 7);
    q::Palette pal;
    pal.vga.fill(40);
    auto run = [](q::SaveLoadMenu& m, int n) { for (int i = 0; i < n; ++i) m.retrace(); };

    q::SaveLoadMenu load(*data, ui, nullptr, q::SaveLoadMenu::Mode::Load, host, prev, pal);
    CHECK(load.busy());  // the options menu fades out, the screen fades in
    load.key_down(q::Key::Down);
    CHECK_EQ(load.slot(), 0);  // keys wait for the fades
    run(load, 100);
    CHECK(!load.busy());
    CHECK(load.slot_state(2) == q::save::SlotState::Missing);
    CHECK(load.description(2).substr(0, 13) == "NO GAME SAVED");  // listed like the placeholder (B3)
    CHECK(load.description(3) == "CORRUPT SAVE");
    CHECK(load.description(1).substr(0, 8) == "SLOT ONE");
    load.key_down(q::Key::Up);
    CHECK_EQ(load.slot(), 0);  // no wrap
    load.key_down(q::Key::Enter);
    CHECK_EQ(load.message(), 7);  // SORRY THERE IS NO GAME SAVED HERE
    load.key_down(q::Key::Count);  // any key clears it
    CHECK_EQ(load.message(), 0);
    load.key_down(q::Key::Down);
    load.key_down(q::Key::Enter);
    CHECK(load.confirming());
    load.key_down(q::Key::N);
    CHECK(!load.confirming());
    load.key_down(q::Key::Enter);
    load.key_down(q::Key::Y);
    CHECK(load.result() == q::SaveLoadMenu::Result::Running);  // fading out
    run(load, 100);
    CHECK(load.result() == q::SaveLoadMenu::Result::Load);
    CHECK_EQ(load.slot(), 1);

    q::SaveLoadMenu save(*data, ui, nullptr, q::SaveLoadMenu::Mode::Save, host, prev, pal);
    run(save, 100);
    save.key_down(q::Key::Down);
    save.key_down(q::Key::Down);
    save.key_down(q::Key::Enter);
    CHECK(save.editing());
    for (char c : std::string("abc-123 xyz qrstuvw")) save.char_input(c);  // '-' is not accepted
    CHECK(save.input() == "ABC123 XYZ QRSTUW");  // 17 kept; at the limit each key overwrites the last
    save.key_down(q::Key::Backspace);
    CHECK(save.input() == "ABC123 XYZ QRST  ");
    save.key_down(q::Key::Escape);  // cancel: the slot's description comes back
    CHECK(!save.editing());
    CHECK(save.description(2).substr(0, 13) == "NO GAME SAVED");
    save.key_down(q::Key::Enter);
    for (char c : std::string("MY CAB")) save.char_input(c);
    save.key_down(q::Key::Enter);
    run(save, 1);  // PLEASE WAIT / SAVING GAME TO DISK
    CHECK_EQ(saved_slot, -1);
    run(save, 1);
    CHECK_EQ(saved_slot, 2);
    CHECK(saved_desc.substr(0, 6) == "MY CAB");
    CHECK_EQ(save.message(), 11);  // FILE SAVE SUCCESSFUL! is shown (B2 fixed) ...
    CHECK(save.description(2).substr(0, 6) == "MY CAB");
    run(save, 100);
    CHECK(save.result() == q::SaveLoadMenu::Result::Running);  // ... until a key
    save.key_down(q::Key::Count);
    run(save, 100);
    CHECK(save.result() == q::SaveLoadMenu::Result::Leave);
}

TEST("headless flow: play a bit, Save Game from the menu, Load Game in a fresh game, same state") {
    auto data = open_data();
    const auto dir = temp_dir("flow");
    q::GameFlow::Options opt;
    opt.skip_intro = true;
    opt.save_dir = dir;
    const double dt = 1.0 / 70;
    auto until = [&](q::GameFlow& f, auto pred, int limit = 20000) {
        for (int i = 0; i < limit && !pred(); ++i) f.update(q::KeyState{}, dt);
        return pred();
    };
    q::GameFlow a(*data, nullptr, opt);
    CHECK(a.phase() == q::GameFlow::Phase::Menu);
    a.start_new_game();
    CHECK(until(a, [&] { return a.phase() == q::GameFlow::Phase::Playing && !a.drive()->fading(); }));
    q::DriveScene& da = *a.drive();
    CHECK(hail(da));
    da.map()->key_down(q::Key::Y);
    close_map(da);
    drive_a_bit(da, 200);
    CHECK(da.game().passenger);
    // Esc: the in-game menu (Resume selected); Down twice to Save Game.
    a.key_down(q::Key::Escape);
    CHECK(until(a, [&] { return a.phase() == q::GameFlow::Phase::Menu && a.menu() && !a.menu()->fading(); }));
    a.key_down(q::Key::Down);
    a.key_down(q::Key::Down);
    CHECK_EQ(a.menu()->cursor(), q::OptionsMenu::SaveGame);
    a.key_down(q::Key::Enter);
    CHECK(until(a, [&] { return a.save_menu() && !a.save_menu()->busy(); }));
    a.key_down(q::Key::Enter);
    for (char c : std::string("HEADLESS")) a.char_input(c);
    a.key_down(q::Key::Enter);
    CHECK(until(a, [&] { return a.save_menu()->message() != 0; }));
    CHECK_EQ(a.save_menu()->message(), 11);
    CHECK(std::filesystem::file_size(dir / "SAVE0.GAM") == 7003);
    for (int i = 1; i < 5; ++i)
        CHECK(std::filesystem::file_size(dir / ("SAVE" + std::to_string(i) + ".GAM")) == 16);
    a.key_down(q::Key::Count);
    CHECK(until(a, [&] { return !a.save_menu() && !a.menu()->fading(); }));

    // A fresh program: New Game, Load Game (Resume is disabled), slot 0, Y.
    q::GameFlow b(*data, nullptr, opt);
    CHECK(until(b, [&] { return !b.menu()->fading(); }));
    b.key_down(q::Key::Down);
    CHECK_EQ(b.menu()->cursor(), q::OptionsMenu::LoadGame);
    b.key_down(q::Key::Enter);
    CHECK(until(b, [&] { return b.save_menu() && !b.save_menu()->busy(); }));
    CHECK(b.save_menu()->description(0).substr(0, 8) == "HEADLESS");
    b.key_down(q::Key::Enter);
    b.key_down(q::Key::Y);
    CHECK(until(b, [&] { return b.phase() == q::GameFlow::Phase::Playing && !b.drive()->fading(); }));
    q::DriveScene& db = *b.drive();
    CHECK(db.paused());  // a loaded game starts paused, no welcome overlay (§4.5)
    CHECK_EQ(db.overlay(), 0);
    CHECK_EQ(db.player_state(), 2);
    const std::string diff = compare_sessions(da, db, false);
    if (!diff.empty()) throw qtest::Failure{diff.substr(0, 2000)};
    CHECK_EQ(db.game().fare_dest_cell, da.game().fare_dest_cell);  // through the placeholder map base
    // A second save from the loaded game starts from the loaded image.
    CHECK(b.save_to_slot(3, "AGAIN"));
    auto again = q::save::parse(*b.slots().read(3));
    auto first = q::save::parse(*b.slots().read(0));
    CHECK(again.has_value() && first.has_value());
    for (size_t i = 41; i < q::save::kImageSize; ++i)
        if (again->bytes[i] != first->bytes[i]) CHECK(i >= 175 && i < 179);  // only speed_fx (player_physics_init)
    std::filesystem::remove_all(dir);
}
