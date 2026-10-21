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

// ---------------------------------------------------------------------------
// Shop rules (frontend_spec §5.4-5.9)

#include "assets/exe_image.h"
#include "game/shop.h"
#include "game/ui_text.h"
#include "viewer/shop_tables.h"

namespace {

using In = q::Shop::Input;

struct ShopFixture {
    q::GameData data;
    q::Economy eco;
    explicit ShopFixture(q::GameData d) : data(std::move(d)), eco(q::parse_game_enc(data.read("game.enc"))) {}
    q::ShopStock stock(int zone) const { return q::parse_bstock(data.read("bstock.enc"), zone); }
};

ShopFixture open_shop() { return ShopFixture(open_data()); }

void tap(q::Shop& s, In k) {
    s.press(k);
    s.frame(false, false);
}

q::ShopWallet wallet(int money) {
    q::ShopWallet w;
    w.money = money;
    w.inv.reset();
    w.item_type[1] = 1;
    w.item_amount[1] = 30;
    return w;
}

}  // namespace

TEST("game: shop: BSTOCK.ENC stock per zone") {
    auto f = open_shop();
    const int wk_count[5] = {15, 8, 11, 20, 21};
    const int rep_count[5] = {7, 4, 7, 8, 8};
    for (int z = 0; z < 5; ++z) {
        const auto s = f.stock(z);
        int wk = 0, rep = 0;
        for (auto v : s.weapon) wk += v;
        for (auto v : s.repair) rep += v;
        CHECK_EQ(wk, wk_count[z]);
        CHECK_EQ(rep, rep_count[z]);
        for (int c = 0; c < 6; ++c) CHECK(s.weapon_at(c, 0));  // slot 0 is always stocked
        for (int c = 0; c < 4; ++c) CHECK(s.repair_at(c, 0));
        for (int c = 0; c < 6; ++c) CHECK(!s.weapon_at(c, 4));  // item 4 is never stocked
        CHECK(!s.weapon_at(5, 3));                              // the dummy special
    }
    const auto z0 = f.stock(0);
    CHECK(z0.weapon_at(0, 1) && z0.weapon_at(0, 2) && !z0.weapon_at(0, 3));  // 11100
    CHECK(z0.repair_at(1, 2) && !z0.repair_at(2, 2));                        // 11100, 11000
}

TEST("game: shop: Weapon King prices and a weapon purchase") {
    auto f = open_shop();
    q::Shop s(q::Shop::Kind::WeaponKing, f.eco, f.stock(3), wallet(5000));
    CHECK_EQ(s.category(), 0);
    CHECK_EQ(s.slot(), 0);
    CHECK_EQ(s.price(), f.eco.weapons[0].price);
    CHECK_EQ(s.button_bar_frame(), 86);
    tap(s, In::Right);  // next stocked item
    CHECK_EQ(s.slot(), 1);
    CHECK_EQ(s.price(), f.eco.weapons[1].price);
    tap(s, In::F3);  // missiles
    CHECK_EQ(s.category(), 2);
    CHECK_EQ(s.slot(), 0);
    CHECK_EQ(s.price(), f.eco.weapons[10].price);
    tap(s, In::Enter);
    CHECK(s.confirming());
    CHECK_EQ(s.button_bar_frame(), 87);
    tap(s, In::Enter);
    CHECK(!s.confirming());
    CHECK_EQ(s.wallet().money, 5000 - f.eco.weapons[10].price);
    CHECK_EQ(s.wallet().inv.level[2], 1);
    CHECK_EQ(s.wallet().inv.ammo[2], f.eco.weapons[10].max_ammo);
    CHECK_EQ(s.wallet().inv.current, 2);
    CHECK_EQ(s.flash(), q::Shop::kFlashFrames);
    CHECK_EQ(s.button_bar_frame(), 92);
    auto snd = s.take_sounds();
    CHECK_EQ(snd.back(), q::Shop::kSoundBuy);
    // Keys wait during the purchase flash.
    s.press(In::Escape);
    for (int i = 0; i < q::Shop::kFlashFrames; ++i) s.frame(false, false);
    CHECK(s.running());
    s.frame(false, false);
    CHECK(!s.running());
}

TEST("game: shop: not enough money only clicks") {
    auto f = open_shop();
    q::Shop s(q::Shop::Kind::WeaponKing, f.eco, f.stock(0), wallet(10));
    tap(s, In::Enter);
    CHECK(!s.confirming());
    CHECK_EQ(s.wallet().money, 10);
    CHECK_EQ(s.take_sounds().size(), size_t{1});
}

TEST("game: shop: ammo for the owned weapon, limited by the magazine and money") {
    auto f = open_shop();
    auto w = wallet(1000);
    w.inv.buy(f.eco, 1, 0);  // hood weapon level 1
    w.inv.ammo[1] = f.eco.weapons[5].max_ammo - 3;
    q::Shop s(q::Shop::Kind::WeaponKing, f.eco, f.stock(0), w);
    tap(s, In::F2);
    CHECK_EQ(s.slot(), 0);
    CHECK(s.owns_selected());
    CHECK_EQ(s.button_bar_frame(), 89);
    tap(s, In::Enter);
    CHECK(s.quantity_mode());
    CHECK_EQ(s.button_bar_frame(), 91);
    s.press(In::Right);
    for (int i = 0; i < 60; ++i) s.frame(false, true);  // held: steps until the magazine is full
    CHECK_EQ(s.quantity(), 3);
    CHECK_EQ(s.price(), 3 * f.eco.weapons[5].ammo_price);
    s.frame(false, false);
    tap(s, In::Enter);
    CHECK(s.confirming());
    tap(s, In::Enter);
    CHECK_EQ(s.wallet().inv.ammo[1], f.eco.weapons[5].max_ammo);
    CHECK_EQ(s.wallet().money, 1000 - 3 * f.eco.weapons[5].ammo_price);
    CHECK(!s.quantity_mode());
}

TEST("game: shop: front-gun rounds are sold per dollar, rounded up") {
    auto f = open_shop();
    auto w = wallet(3);
    w.inv.ammo[5] = 0;
    q::Shop s(q::Shop::Kind::WeaponKing, f.eco, f.stock(0), w);
    tap(s, In::F6);
    CHECK(s.owns_selected());  // the standard gun, level 1
    tap(s, In::Enter);
    const int per = f.eco.weapons[25].ammo_price;  // rounds per $1
    s.press(In::Right);
    for (int i = 0; i < 200; ++i) s.frame(false, true);
    CHECK_EQ(s.quantity(), 3 * per);  // $3 buys three steps
    CHECK_EQ(s.price(), 3);
    s.frame(false, false);
    tap(s, In::Left);
    CHECK_EQ(s.quantity(), 2 * per);
    CHECK_EQ(s.price(), 2);
}

TEST("game: shop: quantity repeat: a step at once, then about 20 frames, then one a frame") {
    auto f = open_shop();
    auto w = wallet(30000);
    w.hull = 0;
    q::Shop s(q::Shop::Kind::Repair, f.eco, f.stock(0), w);
    tap(s, In::Enter);  // repair %
    CHECK(s.quantity_mode());
    s.press(In::Right);
    s.frame(false, true);
    CHECK_EQ(s.quantity(), 1);
    int frames = 0;
    while (s.quantity() == 1 && frames < 100) {
        s.frame(false, true);
        ++frames;
    }
    CHECK_EQ(frames, 21);
    s.frame(false, true);
    CHECK_EQ(s.quantity(), 3);
}

TEST("game: shop: repair percent, capped at 100 %, hull += 4 per percent") {
    auto f = open_shop();
    auto w = wallet(30000);
    w.hull = 360;  // 90 %
    q::Shop s(q::Shop::Kind::Repair, f.eco, f.stock(0), w);
    CHECK_EQ(s.button_bar_frame(), 90);
    tap(s, In::Enter);
    s.press(In::Right);
    for (int i = 0; i < 80; ++i) s.frame(false, true);
    CHECK_EQ(s.quantity(), 10);
    CHECK_EQ(s.price(), 10 * f.eco.repairs[0].unit_price);
    s.frame(false, false);
    tap(s, In::Enter);
    tap(s, In::Enter);
    CHECK_EQ(s.wallet().hull, 400);
    CHECK_EQ(s.wallet().money, 30000 - 10 * f.eco.repairs[0].unit_price);
    auto snd = s.take_sounds();
    CHECK_EQ(std::count(snd.begin(), snd.end(), q::Shop::kSoundBuy), 2);  // HAHAHA twice
}

TEST("game: shop: repair percent limited by money") {
    auto f = open_shop();
    auto w = wallet(4 * f.eco.repairs[0].unit_price + 1);
    w.hull = 0;
    q::Shop s(q::Shop::Kind::Repair, f.eco, f.stock(0), w);
    tap(s, In::Enter);
    s.press(In::Right);
    for (int i = 0; i < 80; ++i) s.frame(false, true);
    CHECK_EQ(s.quantity(), 4);
}

TEST("game: shop: batteries, armour and nitro") {
    auto f = open_shop();
    q::Shop s(q::Shop::Kind::Repair, f.eco, f.stock(0), wallet(5000));
    tap(s, In::F2);  // battery
    tap(s, In::Right);
    CHECK_EQ(s.slot(), 1);  // alkaline
    CHECK_EQ(s.price(), f.eco.repairs[4].price);
    tap(s, In::Enter);
    tap(s, In::Enter);
    CHECK_EQ(s.wallet().item_type[1], 2);
    CHECK_EQ(s.wallet().item_amount[1], f.eco.repairs[4].capacity);
    int money = 5000 - f.eco.repairs[4].price;
    CHECK_EQ(s.wallet().money, money);
    for (int i = 0; i < q::Shop::kFlashFrames; ++i) s.frame(false, false);
    tap(s, In::Down);  // armour
    CHECK_EQ(s.category(), 2);
    tap(s, In::Enter);
    tap(s, In::Enter);
    CHECK_EQ(s.wallet().item_type[2], 1);
    CHECK_EQ(s.wallet().item_amount[2], f.eco.repairs[6].capacity);
    money -= f.eco.repairs[6].price;
    CHECK_EQ(s.wallet().money, money);
    for (int i = 0; i < q::Shop::kFlashFrames; ++i) s.frame(false, false);
    tap(s, In::F4);  // nitro: a quantity up to the capacity
    CHECK_EQ(s.button_bar_frame(), 89);
    s.wallet().item_amount[3] = 1;
    tap(s, In::Enter);
    CHECK(s.quantity_mode());
    s.press(In::Right);
    for (int i = 0; i < 80; ++i) s.frame(false, true);
    CHECK_EQ(s.quantity(), f.eco.repairs[9].capacity - 1);
    s.frame(false, false);
    tap(s, In::Enter);
    tap(s, In::Enter);
    CHECK_EQ(s.wallet().item_amount[3], f.eco.repairs[9].capacity);
    CHECK_EQ(s.wallet().money, money - (f.eco.repairs[9].capacity - 1) * f.eco.repairs[9].unit_price);
}

TEST("game: shop: entering a bay recharges the battery for free") {
    auto f = open_shop();
    auto w = wallet(0);
    w.item_type[1] = 3;
    w.item_amount[1] = 2;
    q::bay_entry_recharge(w, f.eco);
    CHECK_EQ(w.item_amount[1], f.eco.repairs[5].capacity);
    w.item_type[1] = 0;
    w.item_amount[1] = 0;
    q::bay_entry_recharge(w, f.eco);
    CHECK_EQ(w.item_amount[1], 0);
}

TEST("game: shop: B7 fixed: F-key out of ammo mode cannot buy on credit") {
    auto f = open_shop();
    auto w = wallet(100);
    w.inv.buy(f.eco, 0, 0);  // owns the roof gun level 1
    q::Shop s(q::Shop::Kind::WeaponKing, f.eco, f.stock(0), w);
    tap(s, In::Enter);  // ammo mode for the owned gun
    CHECK(s.quantity_mode() && s.quantity_flag());
    tap(s, In::F2);  // another category: a weapon costing more than $100
    CHECK(!s.quantity_mode());
    CHECK(!s.quantity_flag());  // the original keeps it set
    CHECK(s.price() > 100);
    tap(s, In::Enter);
    CHECK(!s.confirming());
    tap(s, In::Enter);
    CHECK_EQ(s.wallet().money, 100);
    CHECK_EQ(s.wallet().inv.level[1], 0);
}

TEST("game: shop: B8 fixed: no free armour from the nitro quantity mode") {
    auto f = open_shop();
    auto w = wallet(1000);
    w.item_type[2] = 1;
    w.item_amount[2] = 10;
    q::Shop s(q::Shop::Kind::Repair, f.eco, f.stock(0), w);
    tap(s, In::F4);
    tap(s, In::Enter);
    CHECK(s.quantity_mode());
    tap(s, In::F3);  // armour
    CHECK(!s.quantity_mode());
    s.press(In::Right);  // (the original adds points at $0 a unit here)
    for (int i = 0; i < 40; ++i) s.frame(false, true);
    CHECK_EQ(s.quantity(), 0);
    CHECK_EQ(s.slot(), 1);  // Right cycles the item instead
    s.frame(false, false);
    tap(s, In::Enter);  // armour at full price
    CHECK(s.confirming());
    CHECK_EQ(s.price(), f.eco.repairs[7].price);
}

TEST("game: shop: Esc leaves quantity mode first, then the shop") {
    auto f = open_shop();
    q::Shop s(q::Shop::Kind::Repair, f.eco, f.stock(0), wallet(100));
    tap(s, In::Enter);
    CHECK(s.quantity_mode());
    tap(s, In::Escape);
    CHECK(!s.quantity_mode());
    CHECK(s.running());
    tap(s, In::Escape);
    CHECK(!s.running());
}

// ---------------------------------------------------------------------------
// The bay scene, headless

namespace {

// Steps the bay until its shop loop runs (door, fades); returns the steps.
int until_shop(q::DriveScene& s) {
    q::DriveInput idle;
    int n = 0;
    while (s.bay() && !s.bay()->shop() && n < 2000) {
        s.simulate(idle, 1);
        ++n;
    }
    return n;
}

int until_driving(q::DriveScene& s) {
    q::DriveInput idle;
    int n = 0;
    while ((s.bay() || s.fading()) && n < 2000) {
        s.simulate(idle, 1);
        ++n;
    }
    return n;
}

void key(q::DriveScene& s, q::Key k) {
    s.key_down(k);
    s.simulate(q::DriveInput{}, 1);
}

}  // namespace

TEST("game: headless: driving into the CITY repair bay, a repair and back to the cab") {
    auto data = open_data();
    q::DriveScene s(data, 0);
    s.game().cash = 1000;
    s.player().set_hull(200);       // 50 %
    s.player().set_battery(1, 4);   // recharged for free on the way in
    s.player().spawn(31968, 4472, 0);  // in front of the repair door of cell (62, 9)
    q::DriveInput up;
    up.up = true;
    for (int i = 0; i < 120 && !s.bay(); ++i) s.simulate(up, 1);
    CHECK(s.bay() != nullptr);
    CHECK_EQ(s.bay()->type(), 1);
    CHECK_EQ(s.game().screen_request, 1);
    s.key_down(q::Key::Escape);  // ignored during the door animation
    const int door = until_shop(s);
    CHECK(door > 136 && door < 300);  // fade out, BAYS.KPG (136 retraces), fade out, fade in
    CHECK(s.bay()->shop() != nullptr);
    CHECK(s.bay()->shop()->running());
    CHECK_EQ(s.bay()->wallet().item_amount[1], 30);
    CHECK_EQ(s.bay()->shop()->category(), 0);
    key(s, q::Key::Enter);  // repair: choose the percentage
    CHECK(s.bay()->shop()->quantity_mode());
    s.bay()->key_down(q::Key::Right);
    for (int i = 0; i < 40; ++i) s.bay()->retrace(false, true);
    s.bay()->retrace(false, false);
    const int q = s.bay()->shop()->quantity();
    CHECK(q > 10 && q <= 50);
    key(s, q::Key::Enter);
    CHECK(s.bay()->shop()->confirming());
    key(s, q::Key::Enter);
    for (int i = 0; i < q::Shop::kFlashFrames; ++i) s.simulate(q::DriveInput{}, 1);
    key(s, q::Key::Escape);
    CHECK(!s.bay()->shop());  // the door closes
    const int back = until_driving(s);
    CHECK(back > 136 && back < 300);
    CHECK(s.bay() == nullptr);
    CHECK_EQ(s.game().screen_request, 0);
    CHECK_EQ(s.player().hull(), 200 + 4 * q);
    CHECK_EQ(s.game().cash, 1000 - q * s.economy().repairs[0].unit_price);
    CHECK_EQ(s.player().battery_charge(), 30);
    q::DriveInput back_up;  // driving again (still facing the door: reverse out)
    back_up.down = true;
    s.simulate(back_up, 10);
    CHECK(s.player().speed() < 0);
    CHECK(s.bay() == nullptr);
}

TEST("game: headless: the Weapon King sells a roof gun") {
    auto data = open_data();
    q::DriveScene s(data, 0);
    s.game().cash = 2000;
    s.game().target_kind = 3;  // a weapon-bay target picked on the map is dropped
    s.open_bay(3);
    until_shop(s);
    CHECK(s.bay()->shop() && s.bay()->shop()->weapon_king());
    key(s, q::Key::Enter);
    key(s, q::Key::Enter);
    const int price = s.economy().weapons[0].price;
    CHECK_EQ(s.bay()->wallet().money, 2000 - price);
    for (int i = 0; i < q::Shop::kFlashFrames; ++i) s.simulate(q::DriveInput{}, 1);
    key(s, q::Key::Escape);
    until_driving(s);
    CHECK_EQ(s.game().cash, 2000 - price);
    CHECK_EQ(s.inventory().level[0], 1);
    CHECK_EQ(s.inventory().ammo[0], s.economy().weapons[0].max_ammo);
    CHECK_EQ(s.inventory().current, 0);
    CHECK_EQ(s.game().target_kind, 0);
}

TEST("game: headless: bay type 2 opens the map after the door") {
    auto data = open_data();
    q::DriveScene s(data, 0);
    s.open_bay(2);
    q::DriveInput idle;
    for (int i = 0; i < 400 && s.bay(); ++i) s.simulate(idle, 1);
    CHECK(s.bay() == nullptr);
    CHECK(s.map() != nullptr);
}

TEST("game: shop tables and descriptions match SKIPIT.EXE") {
    auto data = open_data();
    if (!data.exists("skipit.exe")) SKIP("no SKIPIT.EXE");
    const auto exe = q::ExeImage::parse(data.read("skipit.exe"));
    CHECK(exe.has_value());
    auto u32 = [&](uint32_t a) {
        uint32_t v = 0;
        for (int b = 3; b >= 0; --b) v = (v << 8) | exe->byte(a + static_cast<uint32_t>(b));
        return v;
    };
    auto s16 = [&](uint32_t a) { return static_cast<int>(static_cast<int16_t>(exe->byte(a) | (exe->byte(a + 1) << 8))); };
    using namespace q::shop_tables;
    for (uint32_t i = 0; i < 36; ++i) {
        CHECK_EQ(s16(0x83eb8 + 2 * i), kWkName[i]);
        CHECK_EQ(s16(0x83f00 + 2 * i), kWkUnit[i]);
    }
    for (uint32_t i = 0; i < 30; ++i) {
        const uint32_t a = 0x83f48 + 8 * i;
        CHECK_EQ(s16(a), kWkIcon[i].item);
        CHECK_EQ(s16(a + 2), kWkIcon[i].ammo);
        if (kWkIcon[i].bank < 0) continue;
        const uint32_t banks[4] = {0x9339c, 0x933a4, 0x933a0, 0x933a8};  // pointers stored as object offsets
        CHECK_EQ(u32(a + 4) + 0x80000u, banks[kWkIcon[i].bank]);
    }
    for (uint32_t i = 0; i < 4; ++i) {
        CHECK_EQ(s16(0x84048 + 4 * i), kRepBatteryName[i]);
        CHECK_EQ(s16(0x84058 + 4 * i), kRepArmourName[i]);
        CHECK_EQ(s16(0x89e6c + 2 * i), kWkStyle[i]);
        CHECK_EQ(s16(0x89e7c + 2 * i), kRepStyle[i]);
    }
    for (uint32_t i = 0; i < 12; ++i) {
        CHECK_EQ(s16(0x84078 + 4 * i), kRepIcon[i]);
        CHECK_EQ(s16(0x840e8 + 4 * i), kRepQtyIcon[i]);
    }
    for (uint32_t i = 0; i < 16; ++i) CHECK_EQ(s16(0x840ac + 4 * i), kRepUnit[i]);
    for (uint32_t i = 0; i < 8; ++i) {
        CHECK_EQ(s16(0x89e50 + 4 * i), kStyleFont[i][0]);
        CHECK_EQ(s16(0x89e52 + 4 * i), kStyleFont[i][1]);
    }
    for (uint32_t r = 0; r < 13; ++r)
        for (uint32_t k = 0; k < 4; ++k) CHECK_EQ(s16(0x83df0 + 8 * r + 2 * k), kWkHighlight[r][k]);
    CHECK_EQ(s16(0x83df0 + 8 * 13), 0);  // the end of the records
    for (uint32_t r = 0; r < 10; ++r)
        for (uint32_t k = 0; k < 4; ++k) CHECK_EQ(s16(0x83e60 + 8 * r + 2 * k), kRepHighlight[r][k]);
    // The descriptions: counts and structure only.
    const auto ui = q::UiText::load(data);
    int wk = 0, ammo = 0, rep = 0, qty = 0;
    for (const auto& t : ui.wk_desc) wk += !t.empty();
    for (const auto& t : ui.wk_ammo_desc) ammo += !t.empty();
    for (const auto& t : ui.rep_desc) rep += !t.empty();
    for (const auto& t : ui.rep_qty_desc) qty += !t.empty();
    CHECK_EQ(wk, 30);
    CHECK_EQ(ammo, 30);
    CHECK_EQ(rep, 12);
    CHECK_EQ(qty, 11);  // [11] is no pointer
    CHECK(!ui.shop_blank.empty());
    CHECK_EQ(std::count(ui.shop_blank.begin(), ui.shop_blank.end(), '#'), 4);  // 5 lines
}
