// Save games (notes/save_format_spec.md §4.7): the block table, the image
// addressing, descriptions, slot classification, the think table mapping and
// the round trips between the port's state and the 7003-byte image.

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <random>

#include "assets/exe_image.h"
#include "assets/game_data.h"
#include "game/save_game.h"
#include "test.h"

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
        CHECK(q::save::think_from_index(i, 15, g.think == Think::TagInit || g.think == Think::TagStub ? 40 : 0, back));
        if (g.think == Think::TagStub) CHECK(back.think == Think::TagInit);  // the init runs again
        else CHECK(back.think == g.think);
    }
    // Tags: each map tag's init, read back with the cell's tag.
    for (int tag = 1; tag < 64; ++tag) {
        const int i = q::save::tag_think_index(tag);
        if (i < 0) continue;
        q::GameObject g;
        g.think = Think::TagStub;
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
    CHECK(q::save::think_from_index(53, 20, 0, o));  // bomber_think
    CHECK(o.think == Think::Opaque);
    CHECK_EQ(o.orig_think, 53);
    CHECK_EQ(q::save::think_index(o, 20), 53);
}
