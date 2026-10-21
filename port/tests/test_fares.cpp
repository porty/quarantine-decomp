// Fares, missions and progression (notes/fares_missions_spec.md). Dialogue and
// passwords come from the user's files; these tests check counts, lengths and
// structure only and never quote them.

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <set>

#include "assets/fare_text.h"
#include "assets/game_data.h"
#include "game/fares.h"
#include "game/game_state.h"
#include "game/ui_text.h"
#include "test.h"
#include "viewer/drive_scene.h"
#include "viewer/exit_terminal.h"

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

// ---------------------------------------------------------------------------
// Rules on the game state

TEST("progression: the 4th hail is the mission, then every 2nd counted fare") {
    q::GameState g;
    g.zone = 1;
    std::vector<int> offers;
    for (int hail = 0; hail < 8; ++hail) {
        const int k = q::progression_next_mission(g);
        offers.push_back(k);
        g.fare_selector = k ? -k : 1;
        q::progression_fare_done(g);  // every fare and mission completed in time
    }
    const std::vector<int> want = {0, 0, 0, 1, 0, 3, 0, 5};
    CHECK(offers == want);
    // A failure switches to the B wording of the same mission; success clears it.
    q::GameState h;
    h.fares_until_mission = -1;
    const int k = q::progression_next_mission(h);
    CHECK_EQ(k, 1);
    h.fare_selector = -k;
    q::progression_mission_failed(h);
    h.fares_until_mission = -1;
    CHECK_EQ(q::progression_next_mission(h), 2);
    h.fare_selector = -2;
    q::progression_fare_done(h);
    CHECK_EQ(h.mission_progress, 1);
    // Late regular fares and declines do not count (no call at all); the last
    // mission of the zone ends the offers.
    q::GameState z;
    z.mission_progress = q::kZoneMissions[1];
    z.fares_until_mission = -1;
    CHECK_EQ(q::progression_next_mission(z), 0);
}

TEST("fare value and time limit") {
    q::GameState g;
    g.fare_rate = 15;
    g.fare_time_pct = 140;
    g.fare_limit = 35;
    q::fare_value_and_time(g, 27, 0x07);  // (r8 & 15) - 7 = 0: exactly rate * d
    CHECK_EQ(g.fare_value, 405);
    CHECK_EQ(g.fare_limit, 35 + 140 * (27 * 11 / 10) / 100);
    g.fare_limit = 30;
    q::fare_value_and_time(g, 49, 0x00);  // -7/256 of the base, C division
    CHECK_EQ(g.fare_value, 735 + (-7 * 735) / 256);
    q::fare_value_and_time(g, 8, 0x0f);   // +8/256
    CHECK_EQ(g.fare_value, 120 + (8 * 120) / 256);
    // GANG JOB and BOMB JOB keep the MISSIL payment.
    g.mission_type = 3;
    g.fare_value = 1000;
    q::fare_value_and_time(g, 20, 0);
    CHECK_EQ(g.fare_value, 1000);
    // The final mission of the WHARF: ten minutes from now.
    g.zone = 4;
    g.fares_field = 10;
    g.fare_elapsed = 17;
    q::fare_value_and_time(g, 20, 0);
    CHECK_EQ(g.fare_limit, 617);
}

TEST("ticker: scrolls in from the right, numbers park left-aligned") {
    q::Ticker t;
    t.text[8] = "ABC";
    t.text[10] = "LEFT =...";
    t.set(8);
    std::string c = t.frame(false);
    CHECK_EQ(c.size(), 19u);
    CHECK_EQ(c[18], 'A');
    for (int i = 0; i < 30 && t.id; ++i) t.frame(false);
    CHECK_EQ(t.id, 0);  // scrolled out and cleared
    t.set(10);
    t.set_number(10, 42);
    for (int i = 0; i < 40; ++i) c = t.frame(false);
    CHECK_EQ(t.id, 10);  // stays
    CHECK(c.substr(0, 6) == "LEFT =");
    CHECK_EQ(c[14], '[' + 0);
    CHECK_EQ(c[15], '[' + 4);
    CHECK_EQ(c[16], '[' + 2);
    t.set_if_idle(3);
    CHECK_EQ(t.id, 10);
}

TEST("exit terminal: the password is a prefix match") {
    CHECK(q::password_matches("ABC DEF", "ABC DEF                "));
    CHECK(q::password_matches("ABC", "ABCXYZ"));
    CHECK(!q::password_matches("ABC", "AB"));
    CHECK(!q::password_matches("ABC", "XBC"));
    CHECK(!q::password_matches("ABC", " ABC"));
}

// ---------------------------------------------------------------------------
// Headless runs of the drive scene

namespace {

// Puts the cab 5 cells before a fare spot (where the tag spawner probes),
// lets the fare appear, then drives into its cell and waits for the map.
bool hail_and_board(q::DriveScene& s, int& spot_x, int& spot_y, int skip = 0) {
    const q::Level& lv = s.level();
    q::DriveInput idle;
    for (int y = 6; y < lv.map.height; ++y)
        for (int x = 0; x < lv.map.width; ++x) {
            if (lv.map.at(x, y).tag() < 60 || skip-- > 0) continue;
            s.player().spawn(x * 512 + 256, (y - 5) * 512 + 256, 0);
            s.simulate(idle, 60);
            s.player().spawn(x * 512 + 256, y * 512 + 200, 0);
            for (int i = 0; i < 20 && !s.map(); ++i) s.simulate(idle, 1);
            if (!s.map()) continue;
            spot_x = x;
            spot_y = y;
            return true;
        }
    return false;
}

void run_map_until_closed(q::DriveScene& s, int limit = 3000) {
    q::DriveInput idle;
    for (int i = 0; i < limit && s.map(); ++i) s.simulate(idle, 1);
}

}  // namespace

TEST("headless: hail, board, accept, drive to the drop-off and get paid") {
    auto data = open_data();
    q::DriveScene s(*data, 1);
    s.new_game(1);
    q::GameState& g = s.game();
    CHECK_EQ(g.cash, 10);
    int sx = 0, sy = 0;
    CHECK(hail_and_board(s, sx, sy));
    // The offer: a regular passenger (the first three fares of a zone), a
    // destination 8..49 cells away, priced by distance.
    CHECK(g.passenger);
    CHECK_EQ(g.map_dialog_state, 2);
    CHECK_EQ(g.mission_type, 0);
    CHECK(g.fare_selector >= 1 && g.fare_selector <= 80);
    CHECK(g.fare_distance >= 8 && g.fare_distance < 50);
    CHECK(g.fare_dest_cell != sy * s.level().map.width + sx);
    CHECK(s.level().map.cells[static_cast<size_t>(g.fare_dest_cell)].tag() >= 60);
    CHECK(g.fare_value > 0);
    const int value = g.fare_value;
    s.map()->key_down(q::Key::Y);
    run_map_until_closed(s);
    CHECK(s.map() == nullptr);
    CHECK(g.passenger);
    CHECK_EQ(g.target_kind, 2);
    CHECK_EQ(g.target_label, 9);  // DROP OFF
    CHECK_EQ(g.mission_state, 0);
    // Drive there (the cab is put into the destination cell, stopped).
    const int w = s.level().map.width;
    const int dx = g.fare_dest_cell % w, dy = g.fare_dest_cell / w;
    s.player().spawn(dx * 512 + 256, dy * 512 + 256, 0);
    q::DriveInput idle;
    for (int i = 0; i < 5 && !s.map(); ++i) s.simulate(idle, 1);
    CHECK(s.map() != nullptr);
    CHECK_EQ(g.map_dialog_state, 3);  // on time
    CHECK(g.fare_value <= value);      // (a few seconds may have been lost)
    const int due = g.fare_value;
    run_map_until_closed(s);
    CHECK_EQ(g.cash, 10 + due);  // paid $5 a frame, then the rest
    CHECK(!g.passenger);
    CHECK_EQ(g.fares_until_mission, 1);  // one counted fare
    CHECK_EQ(g.fare_value, 0);
}

TEST("headless: a declined fare is not counted; skipping the payment loses the rest") {
    auto data = open_data();
    q::DriveScene s(*data, 1);
    s.new_game(1);
    q::GameState& g = s.game();
    int sx = 0, sy = 0;
    CHECK(hail_and_board(s, sx, sy));
    const int ped_slot = g.fare_ped_slot1 - 1;
    s.map()->key_down(q::Key::N);
    run_map_until_closed(s);
    CHECK(!g.passenger);
    CHECK_EQ(g.fare_selector, 0);
    CHECK_EQ(g.fares_until_mission, 2);
    CHECK(s.objects().obj(ped_slot).think != q::Think::Ped || s.objects().obj(ped_slot).type != 10);
    // The quirk of §1.8: Space during the payment ends it at once.
    q::GameState& h = g;
    h.passenger = true;
    h.mission_type = 0;
    h.fare_selector = 1;
    h.fare_value = 500;
    h.fare_limit = 100;
    h.fare_elapsed = 0;
    const q::CabState cab = s.player().cab_state();
    h.fare_dest_cell = (cab.y >> 9) * s.level().map.width + (cab.x >> 9);
    h.cash = 0;
    q::DriveInput idle;
    s.simulate(idle, 1);
    CHECK(s.map() != nullptr);
    CHECK_EQ(h.map_dialog_state, 3);
    s.simulate(idle, 10);
    s.map()->key_down(q::Key::Space);
    run_map_until_closed(s, 5);
    CHECK(s.map() == nullptr);
    CHECK(h.cash > 0 && h.cash < 500);
}

TEST("headless: E throws the passenger out") {
    auto data = open_data();
    q::DriveScene s(*data, 1);
    s.new_game(1);
    q::GameState& g = s.game();
    int sx = 0, sy = 0;
    CHECK(hail_and_board(s, sx, sy));
    s.map()->key_down(q::Key::Y);
    run_map_until_closed(s);
    CHECK(g.passenger);
    q::DriveInput e;
    e.eject = true;
    s.simulate(e, 1);
    CHECK(!g.passenger);
    CHECK_EQ(g.target_kind, 0);
    CHECK_EQ(g.ticker.id, 14);
    CHECK_EQ(g.fares_until_mission, 2);  // no progression change
}

TEST("headless: the exit terminal, the SCITY tunnel and the next zone") {
    auto data = open_data();
    q::DriveScene s(*data, 1);
    s.new_game(1);
    if (!s.ui().from_exe) SKIP("no SKIPIT.EXE: no password to type");
    q::DriveInput idle;
    // A wrong password costs an attempt.
    s.open_exit_terminal();
    CHECK(s.door_running());  // BAYL0001 and BAYLINK.KPG first
    int steps = 0;
    while (s.door_running() && steps++ < 1000) s.simulate(idle, 1);
    CHECK(steps > 136 && steps < 300);
    CHECK(s.terminal() != nullptr);
    s.simulate(idle, 70);  // the welcome text
    CHECK_EQ(s.terminal()->state(), 1);
    s.terminal()->char_input('X');
    s.simulate(idle, 1);
    s.terminal()->key_down(q::Key::Enter);
    s.simulate(idle, 1);
    CHECK_EQ(s.terminal()->state(), 3);
    CHECK_EQ(s.terminal()->failures(), 1);
    s.simulate(idle, 200);
    CHECK_EQ(s.terminal()->state(), 1);
    // The zone's password, read from the executable, opens the tunnel.
    for (char c : s.ui().password[1]) s.terminal()->char_input(c);
    s.simulate(idle, 1);
    s.terminal()->key_down(q::Key::Enter);
    s.simulate(idle, 70);
    CHECK(s.door_running());  // BAYL0033 and BAYLKREV.KPG
    steps = 0;
    while ((s.door_running() || s.fading()) && steps++ < 1000) s.simulate(idle, 1);
    CHECK(s.terminal() == nullptr);
    CHECK_EQ(s.game().zone, 5);
    CHECK_EQ(s.game().scity_from_zone, 1);
    CHECK_EQ(s.game().target_kind, 4);
    CHECK_EQ(s.level().city, 5);
    // The exit lift of the tunnel from zone 1 is at (33, 5): it leads to zone 2.
    s.player().spawn(33 * 512 + 256, 5 * 512 + 256, 0);
    s.simulate(idle, 160);
    CHECK_EQ(s.game().zone, 2);
    CHECK_EQ(s.level().city, 2);
    CHECK_EQ(s.game().fares_until_mission, 2);
    CHECK_EQ(s.game().mission_progress, 0);
    const q::CabState cab = s.player().cab_state();
    CHECK_EQ(cab.x >> 9, 15);  // the zone's start cell
    CHECK_EQ(cab.y >> 9, 45);
}

TEST("headless missions: a PACKAGE delivery and a GANG JOB") {
    auto data = open_data();
    q::DriveScene s(*data, 1);
    s.new_game(1);
    q::GameState& g = s.game();
    q::DriveInput idle;
    const int w = s.level().map.width;
    // The 4th hail of a zone is the first mission (DOWNTOWN CORE m0: a PACKAGE to (118, 13)).
    g.fares_until_mission = -1;
    int sx = 0, sy = 0;
    CHECK(hail_and_board(s, sx, sy));
    CHECK_EQ(g.fare_selector, -1);
    CHECK_EQ(g.mission_type, 7);
    CHECK_EQ(g.fares_field, 60);
    CHECK_EQ(g.fare_dest_cell, 13 * w + 118);
    s.map()->key_down(q::Key::Y);
    run_map_until_closed(s);
    s.simulate(idle, 1);
    CHECK_EQ(g.mission_state, 7);
    CHECK_EQ(g.target_label, 7);
    s.player().spawn(118 * 512 + 256, 13 * 512 + 256, 0);
    for (int i = 0; i < 5 && !s.map(); ++i) s.simulate(idle, 1);
    CHECK(s.map() != nullptr);
    CHECK_EQ(g.map_dialog_state, 3);
    run_map_until_closed(s);
    CHECK_EQ(g.mission_progress, 1);
    CHECK_EQ(g.missions_completed, 1);
    CHECK_EQ(g.fares_until_mission, 0);

    // DOWNTOWN CORE m3: a GANG JOB of three vehicles.
    g.mission_progress = 3;
    g.fares_until_mission = -1;
    CHECK(hail_and_board(s, sx, sy, 1));
    CHECK_EQ(g.mission_type, 3);
    CHECK_EQ(g.fare_value, 1000);  // the MISSIL payment, not the distance
    s.map()->key_down(q::Key::Y);
    run_map_until_closed(s);
    CHECK_EQ(g.ticker.id, 10);  // ENEMIES LEFT
    for (int i = 0; i < 400 && g.mission_state != 1; ++i) s.simulate(idle, 1);
    CHECK_EQ(g.mission_state, 1);
    CHECK_EQ(g.mission_count, 3);
    int gang = 0;
    for (int i = 0; i < q::ObjectSystem::kPoolSize; ++i) {
        const int slot = q::ObjectSystem::kPoolFirst + i;
        if (s.objects().obj(slot).mission == 2) {
            ++gang;
            s.objects().enemy_destroy(slot, s.player().cab_state());
        }
    }
    CHECK_EQ(gang, 3);
    CHECK_EQ(g.mission_count, 0);
    s.simulate(idle, 1);
    CHECK_EQ(g.mission_state, 99);
    CHECK_EQ(g.ticker.id, 5);  // MISSION COMPLETED
    for (int i = 0; i < 300 && !s.map(); ++i) s.simulate(idle, 1);
    CHECK(s.map() != nullptr);
    CHECK_EQ(g.map_dialog_state, 3);  // fare time left: success
    const int cash = g.cash;
    run_map_until_closed(s);
    CHECK_EQ(g.cash, cash + 1000);
    CHECK_EQ(g.mission_progress, 4);
}

TEST("headless missions: a BOMB JOB thrown over the target leaves rubble") {
    auto data = open_data();
    q::DriveScene s(*data, 1);
    s.new_game(1);
    q::GameState& g = s.game();
    q::DriveInput idle;
    // DOWNTOWN CORE m2: the bomb for the cell (11, 38).
    g.mission_progress = 2;
    g.fares_until_mission = -1;
    int sx = 0, sy = 0;
    CHECK(hail_and_board(s, sx, sy));
    CHECK_EQ(g.mission_type, 5);
    CHECK_EQ(g.passenger_sprite_idx, 2);  // the bomb
    s.map()->key_down(q::Key::Y);
    run_map_until_closed(s);
    s.simulate(idle, 1);
    CHECK_EQ(g.mission_state, 3);
    CHECK(!g.package_tossed);
    s.player().spawn(11 * 512 + 256, 38 * 512 + 256, 0);
    s.simulate(idle, 2);
    q::DriveInput e;
    e.eject = true;
    s.simulate(e, 1);
    CHECK(g.package_tossed);
    CHECK_EQ(g.ticker.id, 6);  // PACKAGE EJECTED.
    s.simulate(idle, 2);
    CHECK_EQ(g.drop_cell_x, 11);
    CHECK_EQ(g.drop_cell_y, 38);
    CHECK_EQ(g.mission_state, 99);
    CHECK_EQ(g.drop_result, 2);
    // The blast: one white frame with fog 300 (weapons_spec §2.7), the palette
    // back, then fog_flash_decay meets the walls' 110 and leaves one frame at 120.
    int white = 0, fog300 = 0, fog120 = 0;
    for (int i = 0; i < 400 && !s.map(); ++i) {
        s.simulate(idle, 1);
        white += s.objects().white_flash();
        fog300 += s.objects().render_fog() == 300;
        fog120 += s.objects().render_fog() == 120;
    }
    CHECK_EQ(white, 1);
    CHECK_EQ(fog300, 1);
    CHECK_EQ(fog120, 1);
    CHECK_EQ(s.objects().render_fog(), 110);
    CHECK_EQ(s.level().map.at(11, 38).block(), 0x7f);  // the rect became rubble
    CHECK_EQ(g.rubble.size(), 1u);
    CHECK(s.map() != nullptr);
    run_map_until_closed(s);
    CHECK_EQ(g.mission_progress, 3);
    CHECK_EQ(g.missions_completed, 1);
}

TEST("headless missions: the PARKLANDS mobs, toilets and the hover boss start and end") {
    auto data = open_data();
    q::DriveScene s(*data, 2);
    s.new_game(2);
    q::GameState& g = s.game();
    q::DriveInput idle;
    auto missil = data->read("missil2.img");
    struct Case { int rec, type, setup, state, count; };
    const Case cases[] = {{0, 6, -6, 6, 30}, {4, 13, -11, 10, 40}, {5, 12, -8, 8, 30}, {7, 9, -9, 9, 15}, {6, 8, -5, 5, 1}};
    for (const Case& c : cases) {
        g.missil = q::parse_missil(missil, c.rec);
        g.mission_type = c.type;
        g.passenger = true;
        g.target_x = ((g.missil.x1() + g.missil.x2()) >> 1) * 512 + 256;
        g.target_y = ((g.missil.y1() + g.missil.y2()) >> 1) * 512 + 256;
        g.mission_state = c.setup;
        s.player().spawn(g.target_x, g.target_y + 3 * 512, 0);
        s.simulate(idle, 1);
        CHECK_EQ(g.mission_state, c.state);
        CHECK_EQ(g.mission_count, c.count);
        CHECK_EQ(g.target_kind, 2);
        s.simulate(idle, 120);
        int flagged = 0;
        for (int i = 0; i < q::ObjectSystem::kPoolSize; ++i) {
            q::GameObject& o = s.objects().obj(q::ObjectSystem::kPoolFirst + i);
            if (o.state != 0 && (o.mission != 0 || o.type == 11)) {
                ++flagged;
                o.hp = 0;  // shot dead
            }
        }
        CHECK(flagged > 0);
        if (c.type == 8) {  // the boss blows up and the job completes
            s.simulate(idle, 4);
            CHECK_EQ(g.mission_count, 0);
            s.simulate(idle, 1);
            CHECK_EQ(g.mission_state, 99);
        }
        // End the job by its clock (a silent abort) to start the next one.
        g.clock_min = 0;
        g.clock_sec = 0;
        for (int i = 0; i < 80 && g.mission_state != 0; ++i) s.simulate(idle, 1);
        if (s.map()) {
            s.map()->key_down(q::Key::Space);
            run_map_until_closed(s);
        }
        CHECK_EQ(g.mission_state, 0);
        s.simulate(idle, 200);  // the spawners stop, the flags clear
    }
}
