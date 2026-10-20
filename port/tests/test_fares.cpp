// Fares, missions and progression (notes/fares_missions_spec.md). Dialogue and
// passwords come from the user's files; these tests check counts, lengths and
// structure only and never quote them.

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <set>

#include "assets/fare_text.h"
#include "assets/game_data.h"
#include "game/ui_text.h"
#include "test.h"

namespace {

std::unique_ptr<q::GameData> open_data() {
    std::string dir = qtest::data_dir();
    if (dir.empty() || !std::filesystem::is_directory(dir)) SKIP("QUARANTINE_DATA not set");
    return std::make_unique<q::GameData>(dir);
}

std::vector<uint8_t> enc(const std::string& s) {  // XOR 0x55, the FARE*.ENC encoding
    std::vector<uint8_t> v;
    for (char c : s) v.push_back(static_cast<uint8_t>(c ^ 0x55));
    return v;
}

}  // namespace

TEST("fare strings: '/' addressing and six quoted strings") {
    // Synthetic file: two records; the second has an extra quote pair in its comment.
    auto f = enc("/ A\r\n \"a0\",\"a1\",\"a2\",\"a3\",\"a4\",\"a5\",\r\n/ B\r\n \"b0\",\"b1\",\"b2\",\"b3\",\"b4\",\"b5\",\r\n");
    CHECK_EQ(q::count_fare_records(f), 2);
    q::FareStrings r1 = q::load_fare_strings(f, 1);
    CHECK_EQ(r1.found, 6);
    CHECK(r1.s[0] == "a0" && r1.s[5] == "a5");
    q::FareStrings r2 = q::load_fare_strings(f, 2);
    CHECK(r2.s[0] == "b0" && r2.s[5] == "b5");
    // A record with five strings borrows the next record's first one (the FARE1 quirk).
    auto g = enc("/ A \"0\",\"1\",\"2\",\"3\",\"4\",/ B \"x\",\"y\"");
    q::FareStrings r = q::load_fare_strings(g, 1);
    CHECK_EQ(r.found, 6);
    CHECK(r.s[5] == "x");
    CHECK_EQ(q::load_fare_strings(g, 3).found, 0);  // no third marker
    CHECK_EQ(q::fare_code_digit('7'), 7);
    CHECK_EQ(q::fare_code_digit('D'), 13);
}

TEST("missil: record skip, final field, values up to the next ':'") {
    std::string s = ":,60,1,2,3,4,500,10\r\n:\r\n,10\r\n,5,6,7,8\r\n,1000\r\n,1\r\n,9,8,2,3,270,1,0,30,48\r\n";
    std::vector<uint8_t> f(s.begin(), s.end());
    CHECK_EQ(q::count_missil_records(f), 2);
    q::MissilRecord a = q::parse_missil(f, 0);
    CHECK_EQ(a.final_field, 60);
    CHECK_EQ(a.count, 6);
    CHECK_EQ(a.x1(), 1);
    CHECK_EQ(a.y2(), 4);
    CHECK_EQ(a.payment(), 500);
    q::MissilRecord b = q::parse_missil(f, 1);  // the last record: no closing ':'
    CHECK_EQ(b.final_field, 10);
    CHECK_EQ(b.count, 15);
    CHECK_EQ(b.entry(0, 0), 9);
    CHECK_EQ(b.entry(0, 4), 270);
    CHECK_EQ(b.entry(0, 8), 48);
}

TEST("game files: FARE*.ENC record counts and string structure") {
    auto data = open_data();
    auto fare = data->read("fare.enc");
    CHECK_EQ(q::count_fare_records(fare), 80);
    for (int k = 1; k <= 80; ++k) {
        q::FareStrings r = q::load_fare_strings(fare, k);
        CHECK_EQ(r.found, 6);
        for (const auto& s : r.s) CHECK(!s.empty());
    }
    // Mission files: two records (A/B wording) per mission, zone counts 7 7 9 11 8.
    const int kMissions[5] = {7, 7, 9, 11, 8};
    const std::set<int> kTypes = {1, 3, 5, 6, 7, 8, 9, 10, 11, 12, 13};
    for (int z = 0; z < 5; ++z) {
        auto f = data->read("fare" + std::to_string(z) + ".enc");
        CHECK_EQ(q::count_fare_records(f), 2 * kMissions[z]);
        auto missil = data->read("missil" + std::to_string(z) + ".img");
        CHECK_EQ(q::count_missil_records(missil), kMissions[z]);
        for (int k = 1; k <= 2 * kMissions[z]; ++k) {
            q::FareStrings r = q::load_fare_strings(f, k);
            CHECK_EQ(r.found, 6);
            CHECK(r.s[0].size() > 2);
            const int type = q::fare_code_digit(r.s[0][0]), rec = q::fare_code_digit(r.s[0][1]);
            CHECK(kTypes.count(type) == 1);
            CHECK_EQ(rec, (k - 1) / 2);  // A and B wording use the same MISSIL record
        }
    }
}

TEST("game files: MISSIL scripts match the spec's mission table") {
    auto data = open_data();
    // Spot checks from fares_missions_spec §3.7: (zone, record, final, x1, x2, y1, y2, pay, mp5).
    struct Row { int z, r, dc, x1, x2, y1, y2, pay, mp5; };
    const Row rows[] = {
        {0, 0, 60, 41, 41, 24, 24, 500, 10},  {0, 6, 10, 31, 31, 12, 12, 1000, 1},
        {1, 3, 60, 87, 90, 33, 35, 1000, 3},  {1, 6, 10, 3, 19, 26, 28, 1000, 4},
        {2, 6, 60, 41, 47, 21, 25, 500, 10},  {3, 10, 10, 25, 34, 47, 50, 500, 4},
        {4, 7, 10, 6, 8, 48, 50, 500, 2},
    };
    for (const Row& w : rows) {
        q::MissilRecord m = q::parse_missil(data->read("missil" + std::to_string(w.z) + ".img"), w.r);
        CHECK_EQ(m.final_field, w.dc);
        CHECK_EQ(m.x1(), w.x1);
        CHECK_EQ(m.x2(), w.x2);
        CHECK_EQ(m.y1(), w.y1);
        CHECK_EQ(m.y2(), w.y2);
        CHECK_EQ(m.payment(), w.pay);
        CHECK_EQ(m.count5(), w.mp5);
    }
    // Zone 1 record 3 (gang job): three spawn entries of nine values.
    q::MissilRecord g = q::parse_missil(data->read("missil1.img"), 3);
    CHECK_EQ(g.count, 6 + 27);
    CHECK_EQ(g.entry(0, 0), 88);
    CHECK_EQ(g.entry(2, 0), 90);
    CHECK_EQ(g.entry(1, 4), 270);
    // FLY BOSS hp in mp[6].
    CHECK_EQ(q::parse_missil(data->read("missil2.img"), 6).mp[6], 350);
}

TEST("game files: BAY*.DAT icons") {
    auto data = open_data();
    const size_t kCount[5] = {14, 19, 23, 14, 46};
    for (int z = 0; z < 5; ++z) {
        auto bays = q::parse_bay_dat(data->read("bay" + std::to_string(z) + ".dat"));
        CHECK_EQ(bays.size(), kCount[z]);
        int exits = 0;
        for (const auto& b : bays) {
            CHECK(b.type >= 1 && b.type <= 3);
            CHECK_EQ(b.zone, z);
            exits += b.type == 2;
        }
        CHECK(exits >= 1);
    }
}

TEST("game files: UI strings from SKIPIT.EXE; the final mission's text holds the password") {
    auto data = open_data();
    if (!data->exists("skipit.exe")) SKIP("no SKIPIT.EXE");
    q::UiText ui = q::UiText::load(*data);
    CHECK(ui.from_exe);
    CHECK(ui.ticker[10].size() >= 17);  // "...=nnn": the number goes at offset 14
    CHECK(ui.ticker[10].substr(14, 3) == "...");
    const int kLast[5] = {6, 6, 8, 10, 7};
    for (int z = 0; z < 5; ++z) {
        const std::string& pw = ui.password[static_cast<size_t>(z)];
        CHECK(pw.size() >= 10);
        CHECK(std::all_of(pw.begin(), pw.end(), [](char c) { return std::isupper(static_cast<unsigned char>(c)) || c == ' '; }));
        // The A wording's success string of the zone's last mission reveals it.
        auto f = data->read("fare" + std::to_string(z) + ".enc");
        q::FareStrings r = q::load_fare_strings(f, 2 * kLast[z] + 1);
        CHECK(r.s[4].find(pw) != std::string::npos);
        CHECK(!ui.district[static_cast<size_t>(z)].empty());
    }
    CHECK(q::format_ints("%d.%00dKM", {2, 3}) == "2.3KM");
    CHECK(q::format_ints("%d:0%d", {1, 5}) == "1:05");
}
