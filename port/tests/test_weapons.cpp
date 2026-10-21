// Weapons, projectiles, explosions and enemy fire (notes/weapons_spec.md).

#include <algorithm>
#include <filesystem>

#include "assets/economy.h"
#include "game/objects.h"
#include "test.h"
#include "viewer/drive_scene.h"

namespace {

std::unique_ptr<q::GameData> open_data() {
    std::string dir = qtest::data_dir();
    if (dir.empty() || !std::filesystem::is_directory(dir)) SKIP("QUARANTINE_DATA not set");
    return std::make_unique<q::GameData>(dir);
}

// A vehicle record written straight into a street slot (outside the ambient range).
q::GameObject& place_vehicle(q::ObjectSystem& objs, int slot, int x, int y, int z, int heading, int state) {
    q::GameObject& o = objs.obj(slot);
    o = q::GameObject{};
    o.think = q::Think::Vehicle;
    o.cls = 3;
    o.type = 8;
    o.state = state;
    o.x = x;
    o.y = y;
    o.z = z;
    o.heading = o.target_heading = o.lane_dir = heading;
    o.radius = 32;
    o.half_height = 10;
    o.mass = 12;
    o.size = 512;
    o.hp = 20;
    o.tint = -1;
    return o;
}

int count_think(const q::ObjectSystem& objs, q::Think t) {
    int n = 0;
    for (int s = 0; s < q::ObjectSystem::kSlots; ++s) n += objs.obj(s).think == t;
    return n;
}

int find_think(const q::ObjectSystem& objs, q::Think t) {
    for (int s = 0; s < q::ObjectSystem::kSlots; ++s)
        if (objs.obj(s).think == t) return s;
    return -1;
}

// Clears the street pool so that ambient traffic stays out of the way.
void clear_pool(q::ObjectSystem& objs) {
    for (int i = 0; i < q::ObjectSystem::kPoolSize; ++i) {
        q::GameObject& o = objs.obj(q::ObjectSystem::kPoolFirst + i);
        o = q::GameObject{};
        o.think = q::Think::StreetIdle;
    }
}

}  // namespace

TEST("weapons: GAME.ENC records by slot*5 + level - 1, the start inventory and shop") {
    auto data = open_data();
    const q::Economy e = q::parse_game_enc(data->read("game.enc"));
    CHECK_EQ(q::Inventory::record(0, 1), 0);
    CHECK_EQ(q::Inventory::record(2, 4), 13);
    CHECK_EQ(q::Inventory::record(5, 3), 27);
    CHECK_EQ(e.weapons[0].damage, 3);    // PUNISHER
    CHECK_EQ(e.weapons[0].max_ammo, 300);
    CHECK_EQ(e.weapons[10].damage, 20);  // REAPER
    CHECK_EQ(e.weapons[25].damage, 1);   // 22 cal MG
    q::Inventory inv;
    inv.reset();  // reset_player_inventory
    CHECK_EQ(inv.current, -1);
    for (int s = 0; s < 5; ++s) CHECK_EQ(inv.level[static_cast<size_t>(s)], 0);
    CHECK_EQ(inv.level[5], 1);
    CHECK_EQ(inv.ammo[5], 250);
    inv.buy(e, 2, 0);  // REAPER
    CHECK_EQ(inv.current, 2);
    CHECK_EQ(inv.level[2], 1);
    CHECK_EQ(inv.ammo[2], 10);
    inv.buy(e, 5, 2);  // the special does not change the selection
    CHECK_EQ(inv.current, 2);
    CHECK_EQ(inv.level[5], 3);
    CHECK_EQ(inv.ammo[5], 350);
}

TEST("weapons: Alt cycles through the owned slots; the special is never selected") {
    auto data = open_data();
    q::DriveScene s(*data, 0);
    q::Inventory& inv = s.inventory();
    CHECK_EQ(inv.current, -1);
    q::DriveInput alt;
    alt.alt = true;
    s.simulate(alt, 1);
    CHECK_EQ(inv.current, -1);  // -1 stays -1
    inv.buy(s.economy(), 0, 0);
    inv.buy(s.economy(), 3, 1);
    CHECK_EQ(inv.current, 3);
    q::DriveInput none;
    s.simulate(none, 1);
    s.simulate(alt, 3);  // one press: one step
    CHECK_EQ(inv.current, 0);
    s.simulate(none, 1);
    s.simulate(alt, 1);
    CHECK_EQ(inv.current, 3);
}

TEST("weapons: the SHOTGUN is semi-automatic with a cooldown of fps_mul[6]") {
    auto data = open_data();
    q::DriveScene s(*data, 0);
    q::Inventory& inv = s.inventory();
    inv.buy(s.economy(), 0, 1);
    CHECK_EQ(inv.ammo[0], 35);
    q::DriveInput fire;
    fire.fire = true;
    s.simulate(fire, 30);  // held: one shot
    CHECK_EQ(inv.ammo[0], 34);
    q::DriveInput none;
    s.simulate(none, 1);
    s.simulate(fire, 1);  // pressed again 31 frames later: fires
    CHECK_EQ(inv.ammo[0], 33);
    CHECK_EQ(s.objects().weapons().cooldown, 14);  // fps_mul[6] at fps 28
    CHECK(s.objects().weapons().ammo_red);  // the ammo digits flash red (one frame: ammo_flash = 1)
    s.simulate(none, 1);
    s.simulate(fire, 1);  // during the cooldown the press is lost
    CHECK_EQ(inv.ammo[0], 33);
}

TEST("weapons: PUNISHER fires every 4 frames while held, BANSHEE every frame") {
    auto data = open_data();
    q::DriveScene s(*data, 0);
    q::Inventory& inv = s.inventory();
    inv.buy(s.economy(), 0, 0);
    q::DriveInput fire;
    fire.fire = true;
    s.simulate(fire, 40);
    CHECK_EQ(300 - inv.ammo[0], 10);
    q::DriveInput none;
    s.simulate(none, 10);
    CHECK_EQ(s.objects().weapons().roofgun_busy, 0);  // the burst ended with the key
    inv.buy(s.economy(), 0, 2);
    s.simulate(fire, 40);
    CHECK(300 - inv.ammo[0] >= 38);
}

TEST("weapons: the front machine gun (Space) fires every 3 frames and counts down") {
    auto data = open_data();
    q::DriveScene s(*data, 0);
    q::DriveInput sp;
    sp.special = true;
    s.simulate(sp, 30);
    const int used = 250 - s.inventory().ammo[5];
    CHECK(used >= 9 && used <= 10);
    CHECK(count_think(s.objects(), q::Think::SpecialTracer) > 0);
}

TEST("weapons: a REAPER destroys a vehicle ahead; the explosion runs 12 frames at 12 Hz") {
    auto data = open_data();
    q::DriveScene s(*data, 0);
    q::ObjectSystem& objs = s.objects();
    q::DriveInput none;
    s.simulate(none, 1);
    clear_pool(objs);
    const auto cab = s.player().cab_state();
    const int slot = q::ObjectSystem::kPoolFirst + 19;
    q::GameObject& v = place_vehicle(objs, slot, cab.x, cab.y + 400, cab.z - 2, 0, 11);  // parked, ahead (+y)
    s.inventory().buy(s.economy(), 2, 0);  // REAPER: 20 damage, 42 units per frame
    q::DriveInput fire;
    fire.fire = true;
    bool hit = false;
    int expl = -1;
    for (int i = 0; i < 40 && !hit; ++i) {
        s.simulate(i == 0 ? fire : none, 1);
        if (v.state == 3) {
            hit = true;
            expl = find_think(objs, q::Think::Explosion);
        }
    }
    CHECK(hit);  // 20 hp, 20 damage: destroyed (wreck)
    CHECK_EQ(s.inventory().ammo[2], 9);
    CHECK(expl >= 0);  // the missile became an explosion
    // explosion_think: one BLAMMOG frame per anim tick (every 3rd frame), killed past frame 11
    int frames = 0;
    while (objs.obj(expl).think == q::Think::Explosion && frames < 100) {
        s.simulate(none, 1);
        ++frames;
    }
    CHECK(frames >= 33 && frames <= 39);
}

TEST("weapons: the wreck burns: EXPLO frames, then EXPLO 12 and the FIRE composite") {
    auto data = open_data();
    q::DriveScene s(*data, 0);
    q::ObjectSystem& objs = s.objects();
    q::DriveInput none;
    s.simulate(none, 1);
    clear_pool(objs);
    const auto cab = s.player().cab_state();
    const int slot = q::ObjectSystem::kPoolFirst + 19;
    q::GameObject& v = place_vehicle(objs, slot, cab.x, cab.y + 400, cab.z - 2, 0, 11);
    v.hp = 1;
    v.hit_cause = 3;
    v.hp = 0;  // a fatal missile hit, applied by its own think
    s.simulate(none, 1);
    CHECK_EQ(v.state, 3);
    CHECK_EQ(v.spin, 0);  // a ground wreck
    s.simulate(none, 14);
    CHECK_EQ(v.frame, 12);  // the explosion ran one EXPLO frame per frame and stays at 12
    // The draw list holds the burnt hulk (EXPLO 12) and the FIRE parts.
    bool hulk = false, fire = false;
    for (const q::RenderActor& a : objs.draw_list()) {
        if (a.nparts == 0 && a.frame == 12) hulk = true;
        if (a.nparts == 1) fire = true;
    }
    CHECK(hulk);
    CHECK(fire);
}

TEST("enemy fire: a tracer burst from a vehicle ahead hits the cab, costs hull and splats the windscreen") {
    auto data = open_data();
    q::DriveScene s(*data, 0);
    q::ObjectSystem& objs = s.objects();
    q::DriveInput none;
    s.simulate(none, 1);
    clear_pool(objs);
    const auto cab = s.player().cab_state();
    const int slot = q::ObjectSystem::kPoolFirst + 19;
    q::GameObject& v = place_vehicle(objs, slot, cab.x, cab.y + 300, cab.z - 2, 180, 11);  // facing the cab
    v.attack_mode = 4;  // enemy_front_gun_burst
    v.fire_step = 0;
    const int hull = s.player().hull();
    s.simulate(none, 10);
    CHECK(count_think(objs, q::Think::EnemyTracer) + (hull - s.player().hull()) > 0);
    s.simulate(none, 20);
    CHECK_EQ(hull - s.player().hull(), 2 * 9);  // two tracers, ENEMY.ENC tracer damage 9 in CITY
    CHECK_EQ(v.attack_mode, 0);
    CHECK_EQ(v.cooldown, 280 - 22);  // fps_mul[120], counting down
    bool splat = false;
    for (int i = 0; i < 5 && !splat; ++i) {
        splat = !objs.screen_sprites().empty();
        s.simulate(none, 1);
    }
    CHECK(splat);
}

TEST("enemy fire: armour takes the hit first (player_take_damage)") {
    auto data = open_data();
    q::DriveScene s(*data, 0);
    s.player().set_armour(2, 100);  // titanium: damage >> 2 to the hull
    s.player().apply({q::PlayerOp::Damage, 40});
    CHECK_EQ(s.player().armour(), 60);
    CHECK_EQ(s.player().hull(), 400 - 10);
}

TEST("weapons: the BANSHEE shoots a traffic vehicle on the road ahead until it is destroyed") {
    auto data = open_data();
    q::DriveScene s(*data, 0);
    q::ObjectSystem& objs = s.objects();
    q::DriveInput none;
    int slot = -1;
    for (int i = 0; i < 400 && slot < 0; ++i) {  // wait for ambient traffic
        s.simulate(none, 1);
        for (int k = 0; k < q::ObjectSystem::kPoolSize; ++k) {
            const q::GameObject& o = objs.obj(q::ObjectSystem::kPoolFirst + k);
            if (o.think == q::Think::Vehicle && o.state == 2 && o.hp > 0) slot = q::ObjectSystem::kPoolFirst + k;
        }
    }
    CHECK(slot >= 0);
    // Bring it onto the street ahead of the cab, driving away along +y.
    const auto cab = s.player().cab_state();
    q::GameObject& v = objs.obj(slot);
    v.x = cab.x;
    v.y = cab.y + 350;
    v.heading = v.target_heading = v.lane_dir = 0;
    const int hp = v.hp;
    s.inventory().buy(s.economy(), 0, 2);  // BANSHEE: 6 damage a frame
    q::DriveInput fire;
    fire.fire = true;
    bool damaged = false, destroyed = false;
    for (int i = 0; i < 200 && !destroyed; ++i) {
        s.simulate(fire, 1);
        damaged = damaged || v.hp < hp;
        destroyed = v.think != q::Think::Vehicle || v.state == 3;
    }
    CHECK(damaged);
    CHECK(destroyed);
}

TEST("weapons: the side-view uzi: gun in the window, arm on the door, frames while Space fires") {
    auto data = open_data();
    q::DriveScene s(*data, 0);
    q::DriveInput in;
    in.look = 90;  // F1
    s.simulate(in, 2);
    auto uzi = [&] {
        std::vector<q::ScreenSprite> v;
        for (const q::ScreenSprite& x : s.objects().screen_sprites())
            if (x.bank == q::ScreenSprite::Uzi) v.push_back(x);
        return v;
    };
    CHECK(uzi().empty());  // special type 1: no uzi (cockpit_overlay_think's test)
    CHECK_EQ(s.objects().uzi_arm().frame, -1);
    s.inventory().level[q::Inventory::kSpecial] = 2;
    s.simulate(in, 1);
    auto v = uzi();
    CHECK_EQ(v.size(), size_t{1});
    CHECK_EQ(v[0].frame, 0);
    CHECK_EQ(v[0].x, 127);
    CHECK_EQ(v[0].y, 130);
    CHECK(!v[0].flip);
    CHECK_EQ(s.objects().uzi_arm().frame, 0);
    CHECK_EQ(s.objects().uzi_arm().x, 54);
    // F3: mirrored, arm frames 3..5.
    in.look = -90;
    s.simulate(in, 1);
    v = uzi();
    CHECK_EQ(v.size(), size_t{1});
    CHECK(v[0].flip);
    CHECK_EQ(v[0].x, 194);
    CHECK_EQ(s.objects().uzi_arm().frame, 3);
    CHECK_EQ(s.objects().uzi_arm().x, 182);
    // Firing: the gun steps 1, 2, 0 and the wrap adds a muzzle flash (UZISPR 3..5).
    in.special = true;
    int flashes = 0;
    std::vector<int> frames;
    for (int i = 0; i < 6; ++i) {
        s.simulate(in, 1);
        for (const q::ScreenSprite& x : uzi()) {
            if (x.frame >= 3) ++flashes;
            else frames.push_back(x.frame);
        }
    }
    CHECK(flashes >= 1);
    CHECK(std::find(frames.begin(), frames.end(), 1) != frames.end());
    CHECK(std::find(frames.begin(), frames.end(), 2) != frames.end());
    // The screen: the arm lies on the door picture.
    q::Indexed8 screen(320, 200);
    q::Palette pal;
    s.render(screen, pal);
    int arm_px = 0;
    for (int y = 156; y < 200; ++y)
        for (int x = 182; x < 266; ++x) arm_px += screen.at(x, y) != 0;
    CHECK(arm_px > 0);
}
