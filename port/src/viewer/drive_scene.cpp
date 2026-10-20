#include "viewer/drive_scene.h"

#include <cstdio>

#include "audio/sound_bank.h"

#include "viewer/city_viewer.h"

namespace q {

DriveScene::DriveScene(const GameData& data, int city)
    : data_(data), enemy_(parse_enemy_enc(data.read("enemy.enc"))), cockpit_(std::make_unique<Cockpit>(data)) {
    if (data.exists("game.enc")) economy_ = parse_game_enc(data.read("game.enc"));
    inventory_.reset();  // reset_player_inventory: no weapons, the front MG with 250 rounds
    load_city(city);
}

void DriveScene::give_next_weapon() {
    // The shop order: slots 0..4 by level, then the special's types 2 and 3.
    static constexpr int kItems[][2] = {{0, 0}, {0, 1}, {0, 2}, {0, 3}, {1, 0}, {1, 1}, {1, 2}, {1, 3}, {2, 0}, {2, 1},
                                        {2, 2}, {2, 3}, {3, 0}, {3, 1}, {3, 2}, {3, 3}, {4, 0}, {4, 1}, {5, 1}, {5, 2}};
    const auto& it = kItems[give_index_++ % 20];
    Inventory& inv = objects_->weapons().inv;
    inv.buy(economy_, it[0], it[1]);
    static const char* kSlotNames[6] = {"ROOF", "HOOD", "MISSILE", "MINE", "REAR", "FRONT MG"};
    char buf[64];
    std::snprintf(buf, sizeof buf, "%s L%d", kSlotNames[it[0]], it[1] + 1);
    status_ = buf;
}

void DriveScene::load_city(int city) {
    if (objects_) inventory_ = objects_->weapons().inv;
    player_.reset();
    objects_.reset();
    art_.reset();
    renderer_.reset();
    level_ = std::make_unique<Level>(Level::load(data_, city));
    renderer_ = std::make_unique<Renderer>(*level_);
    art_ = std::make_unique<ActorArt>(data_, enemy_, city);
    objects_ = std::make_unique<ObjectSystem>(*level_, enemy_, *art_);
    objects_->set_economy(economy_);
    objects_->weapons().inv = inventory_;
    player_ = std::make_unique<Player>(*level_);
    Camera start = default_camera(*level_);
    player_->spawn(static_cast<int>(start.x), static_cast<int>(start.y), static_cast<int>(start.heading * 16));
    player_->set_nitro_count(3);  // PLACEHOLDER until the game state is ported
    accumulator_ = 0;
    status_.clear();
}

void DriveScene::key_down(Key key) {
    int k = static_cast<int>(key) - static_cast<int>(Key::Num1);
    if (k >= 0 && k < kNumCities) { load_city(k); return; }
    switch (key) {
        case Key::Tab: nitro_latch_ = true; break;
        case Key::Ctrl: ctrl_pressed_ = true; break;
        case Key::Alt: alt_pressed_ = true; break;
        case Key::B: give_next_weapon(); break;
        case Key::Z: jump_latch_ = true; break;
        case Key::F1: look_ = 90; break;
        case Key::F2: look_ = 0; break;
        case Key::F3: look_ = -90; break;
        default: break;
    }
}

// The main loop's order (actors_spec §1.2, driving_spec §0): spawn_dispatch
// sees last frame's cab, the player moves first, then the street pool reacts
// to the cab's new position; the renderer draws what the thinks queued.
void DriveScene::step_frame(const DriveInput& in) {
    if ((in.fire && !ctrl_prev_) || ctrl_pressed_) ctrl_latch_ = true;
    if ((in.alt && !alt_prev_) || alt_pressed_) alt_latch_ = true;
    ctrl_pressed_ = alt_pressed_ = false;
    ctrl_prev_ = in.fire;
    alt_prev_ = in.alt;
    WeaponKeys keys;
    keys.fire = ctrl_latch_;
    keys.cycle = alt_latch_;
    keys.special = in.special;
    objects_->spawn_dispatch(player_->cab_state());
    player_->step(in, keys, renderer_->object_hits(), objects_.get());
    ctrl_latch_ = keys.fire && in.fire;  // a consumer cleared it, or the key is up
    alt_latch_ = keys.cycle && in.alt;
    objects_->run_objects(player_->cab_state());
    for (const PlayerOp& op : objects_->take_player_ops()) player_->apply(op);
    objects_->end_frame();
}

void DriveScene::simulate(const DriveInput& in, int n) {
    for (int i = 0; i < n; ++i) {
        step_frame(in);
        renderer_->advance(1.0 / Player::kStepHz);
        // The original detects map-object contacts while rendering; keep the
        // records fresh for headless runs by rendering into a scratch buffer.
        static Indexed8 scratch(kScreenW, kScreenH);
        renderer_->render(player_->camera(), scratch, &objects_->draw_list());
    }
}

void DriveScene::update(const KeyState& keys, double dt) {
    accumulator_ += dt;
    const double step = 1.0 / Player::kStepHz;
    while (accumulator_ >= step) {
        accumulator_ -= step;
        DriveInput in;
        in.up = keys.held(Key::Up);
        in.down = keys.held(Key::Down);
        in.left = keys.held(Key::Left);
        in.right = keys.held(Key::Right);
        in.alt = keys.held(Key::Alt);
        in.fire = keys.held(Key::Ctrl);
        in.special = keys.held(Key::Space);
        in.nitro = nitro_latch_;
        in.jump = jump_latch_;
        in.look = look_;
        nitro_latch_ = jump_latch_ = false;
        step_frame(in);
        renderer_->advance(step);
        switch (player_->take_door_event()) {
            case DoorEvent::Repair: status_ = "REPAIR BAY"; break;
            case DoorEvent::WeaponKing: status_ = "WEAPON KING"; break;
            case DoorEvent::ExitTerminal: status_ = "EXIT TERMINAL"; break;
            case DoorEvent::Teleport: status_ = "TELEPORT"; break;
            case DoorEvent::None: break;
        }
        if (player_->drowned()) load_city(level_->city);
    }
    auto sounds = player_->take_sounds();
    for (int id : objects_->take_sounds()) sounds.push_back(id);
    if (sound_) {
        for (int id : sounds) sound_->play(id);
        sound_->update_engine(player_->speed());
        sound_->set_loop(0, objects_->weapons().loop_a);  // the saw (sound_loopA/B)
        sound_->set_loop(1, objects_->weapons().loop_b);
    }
}

void DriveScene::render(Indexed8& screen, Palette& palette) {
    palette = level_->palette;  // the cockpit is shown with the zone palette
    if (objects_->white_flash()) palette.vga.fill(63);  // screen_flash_white_think: the DAC all white
    CockpitMode mode = look_ > 0 ? CockpitMode::LookLeft : look_ < 0 ? CockpitMode::LookRight : CockpitMode::Forward;
    renderer_->set_view_window(Cockpit::view_window(mode));
    renderer_->render(player_->camera(), view_, &objects_->draw_list());
    cockpit_->draw_view_sprites(view_, objects_->screen_sprites());  // splats, side-gun flashes

    HudState hud;
    hud.steer = player_->steer();
    hud.nitro_count = player_->nitro_count();
    hud.nitro_active = player_->nitro_active();
    hud.hull = player_->hull();
    hud.view_heading16 = player_->view_heading16();
    hud.armour = player_->armour();
    hud.armour_type = player_->armour_level();
    hud.radar_blips = objects_->radar_blips(player_->cab_state());
    const WeaponState& w = objects_->weapons();
    hud.weapon_slot = w.inv.current;
    for (size_t i = 0; i < 5; ++i) {
        hud.weapon_level[i] = w.inv.level[i];
        hud.ammo[i] = w.inv.ammo[i];
    }
    hud.special_count = w.inv.ammo[Inventory::kSpecial];
    hud.ammo_red = w.ammo_red;
    hud.ow51_light_frame = w.ow51_light_frame;
    hud.ow51_light_x = w.ow51_light_x;
    hud.weapon_blits = objects_->hud_blits();
    cockpit_->compose(mode, view_, hud, screen);
}

void DriveScene::leave() {
    if (sound_) sound_->stop_engine();
}

std::string DriveScene::caption() const {
    char buf[260];
    Camera c = player_->camera();
    const Inventory& inv = objects_->weapons().inv;
    const int w = inv.current;
    std::snprintf(buf, sizeof buf,
                  "%s  speed %d  hull %d  nitro %d  x %.0f y %.0f z %.0f  cars %d  peds %d  weapon %d.%d ammo %d  mg %d  "
                  "shots %d  %s",
                  city_name(level_->city), player_->speed(), player_->hull(), player_->nitro_count(), c.x, c.y, c.z,
                  objects_->count_vehicles(), objects_->count_peds(), w, w >= 0 ? inv.level[static_cast<size_t>(w)] : 0,
                  w >= 0 ? inv.ammo[static_cast<size_t>(w)] : 0, inv.ammo[Inventory::kSpecial],
                  objects_->count_projectiles(), status_.c_str());
    return buf;
}

}  // namespace q
