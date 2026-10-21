#include "viewer/drive_scene.h"

#include <algorithm>
#include <cstdio>

#include "assets/lzss.h"
#include "audio/sound_bank.h"
#include "frontend/sequence.h"

#include "viewer/city_viewer.h"

namespace q {
namespace {

constexpr int kNextZone[5] = {3, 2, 0, 4, 1};                                      // word 0x86da0 + 2z (4: the ending)
constexpr int kTunnelEntry[5][2] = {{3, 1}, {58, 7}, {85, 4}, {90, 2}, {118, 3}};  // 0x86d78
constexpr int kLiftPhaseEnd = 0x94;  // blockanim_scity_exit_lift: phase > 0x94 -> screen_request 4
// player_cam_script rows (0x88a6e, 26 words each, 99 ends): row 0 the intro
// camera (cam.z, absolute: the eye is at 0 on the zone starts' ground of 20).
constexpr int kIntroCam[] = {12, 10, 8, 6, 4, 2, 0, -2, -4, -5, -5, -4, -3, -2, -1, 0, 1, 2, 1, 0, 0, 0, 0, 0, 0, 99};
// player_death_bulletholes 0x3ee34: DAMAGE frame 30 at these points (words 0x8a004).
constexpr int kHoleFrame = 30;
constexpr int kHoles[10][2] = {{30, 100}, {50, 80},   {90, 84},   {120, 90}, {140, 100},
                               {170, 107}, {190, 120}, {210, 137}, {230, 111}, {260, 90}};
constexpr int kSfxGunshot = 0;  // 44MAG.VOC (never shipped: silent)

}  // namespace

DriveScene::DriveScene(const GameData& data, int city)
    : data_(data), enemy_(parse_enemy_enc(data.read("enemy.enc"))), ui_(UiText::load(data)),
      cockpit_(std::make_unique<Cockpit>(data)) {
    if (data.exists("game.enc")) economy_ = parse_game_enc(data.read("game.enc"));
    if (data.exists("font.spr")) font_ = decode_spr(data.read("font.spr"), PixelOrder::Linear);
    game_.ticker.text = ui_.ticker;
    if (data.exists("game.enc")) game_.cash = economy_.start_cash;
    game_.zone = std::clamp(city, 0, kNumCities - 1);
    fares_ = std::make_unique<FareSystem>(data, game_, ui_);
    fares_->set_economy(economy_);
    boda_ = std::make_unique<BodaArt>(data);
    inventory_.reset();  // reset_player_inventory: no weapons, the front MG with 250 rounds
    load_level(game_.zone);
    Camera start = default_camera(*level_);
    player_->spawn(static_cast<int>(start.x), static_cast<int>(start.y), static_cast<int>(start.heading * 16));
}

// The level's data and actors (load_level, level_start 0x2b704). The cab is
// placed by the caller.
void DriveScene::load_level(int city) {
    if (objects_) inventory_ = objects_->weapons().inv;
    const Player::Stock stock = player_ ? player_->stock() : new_game_stock();
    fares_->attach(nullptr, nullptr, nullptr);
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
    player_->set_stock(stock);  // hull, armour, nitro and battery survive the level change
    player_->set_battery_capacities({economy_.repairs[2].capacity, economy_.repairs[3].capacity,
                                     economy_.repairs[4].capacity, economy_.repairs[5].capacity});
    fares_->attach(level_.get(), objects_.get(), player_.get());
    if (city < 5) fares_->level_start();
    apply_porthole();
    accumulator_ = 0;
    lift_frames_ = 0;
    status_.clear();
}

// reset_player_inventory 0x3297c: hull 400, no armour, no nitro, dry cells
// (battery type 1) charged to their capacity (word 0x91574).
Player::Stock DriveScene::new_game_stock() const {
    Player::Stock s;
    s.battery_type = 1;
    s.battery_charge = economy_.repairs[3].capacity;
    return s;
}

void DriveScene::load_city(int city) {
    fares_->reset_level_state();
    game_.zone = std::clamp(city, 0, kNumCities - 1);
    load_level(game_.zone);
    Camera start = default_camera(*level_);
    player_->spawn(static_cast<int>(start.x), static_cast<int>(start.y), static_cast<int>(start.heading * 16));
}

void DriveScene::new_game(int zone) {
    const CRand rnd = game_.crand;
    game_ = GameState{};
    game_.crand = rnd;
    game_.ticker.text = ui_.ticker;
    game_.cash = economy_.start_cash;  // GAME.ENC word 0
    inventory_.reset();
    if (objects_) objects_->weapons().inv = inventory_;
    map_.reset();
    terminal_.reset();
    bay_.reset();
    door_.reset();
    if (player_) player_->set_stock(new_game_stock());
    enter_zone(zone);
    overlay_ = 1;  // level_start: 0x864e4 == 0 -> "WELCOME TO QUARANTINE"
}

// leave_scity's level restart and a new game: the zone's level, the cab at
// its start, the "WELCOME TO <zone>" message until a key is pressed.
void DriveScene::enter_zone(int zone) {
    fares_->reset_level_state();
    game_.zone = std::clamp(zone, 0, 4);
    load_level(game_.zone);
    player_->place_zone_start(game_.zone);
    overlay_ = 3;  // the next zone: "WELCOME TO <zone>"
    player_state_ = 0;
    paused_ = false;
    request_ = DriveRequest::None;
    holes_ = holes_div_ = death_count_ = state4_count_ = 0;
}

void DriveScene::load_game(const save::SaveImage& img, save::MapBase& b) {
    // reset_level_state / reset_player_inventory: what the save does not hold
    // is at its new-game value (crand keeps running, §3.5).
    const CRand rnd = game_.crand;
    game_ = GameState{};
    game_.crand = rnd;
    game_.ticker.text = ui_.ticker;
    game_.cash = economy_.start_cash;
    fares_->reset_level_state();
    inventory_.reset();
    if (objects_) objects_->weapons().inv = inventory_;
    map_.reset();
    terminal_.reset();
    bay_.reset();
    door_.reset();
    if (player_) player_->set_stock(new_game_stock());
    // level_load of the saved zone, then the save's blocks.
    game_.zone = save::saved_zone(img);
    load_level(game_.zone);
    save::Session s = save_session();
    save::apply(img, s, b);
    inventory_ = objects_->weapons().inv;
    // level_start with load_start_paused: no obj_clear_all, no core spawn, the
    // cab where it was; player_physics_init; the fare-scan cursor, the zone's
    // fare rate; the passenger's sprites and portrait (§3.4).
    objects_->load_reset();
    player_->physics_init();
    fares_->load_start();
    fares_->take_porthole_event();
    if (!game_.passenger) {
        cockpit_->clear_porthole();
    } else if (fares_->porthole_shows_object()) {
        apply_porthole();
    } else {
        Palette porthole;  // the screen palette is KEMOMAP1.ZZZ's at a level start
        if (data_.exists("kemomap1.zzz")) porthole = decode_zzz(data_.read("kemomap1.zzz")).palette;
        cockpit_->draw_porthole_portrait(build_porthole_portrait(*boda_, game_.look, porthole));
    }
    game_.game_seconds = 0;  // reset_level_state
    frames_ = 0;
    accumulator_ = 0;
    lift_frames_ = 0;
    look_ = 0;
    nitro_latch_ = jump_latch_ = eject_latch_ = map_latch_ = target_latch_ = false;
    ctrl_latch_ = ctrl_pressed_ = ctrl_prev_ = alt_latch_ = alt_pressed_ = alt_prev_ = false;
    overlay_ = 0;
    player_state_ = 2;  // load_start_paused: pause_flag = 1, player_state = 2
    paused_ = true;
    request_ = DriveRequest::None;
    holes_ = holes_div_ = death_count_ = state4_count_ = 0;
    status_.clear();
    // render_three_frames 0x133e4 runs obj_run_all three times to draw the
    // paused screen. DEVIATION: the port runs nothing (the loaded state stays
    // exactly the saved one until the player resumes) and only draws the
    // vehicles; peds and effects appear with the first frame.
    objects_->draw_for_viewer(player_->cab_state());
}

void DriveScene::enter_scity() {
    game_.scity_from_zone = std::clamp(game_.zone, 0, 4);
    game_.zone = 5;
    load_level(5);
    const auto& e = kTunnelEntry[game_.scity_from_zone];
    player_->place_tunnel(e[0], e[1]);
    game_.target_kind = 4;  // the compass: EXIT, at the exit lift
}

void DriveScene::leave_scity() {
    next_zone_ = kNextZone[game_.scity_from_zone];
    raise(game_.scity_from_zone == 4 ? DriveRequest::Ending : DriveRequest::NextZone);
}

// A request for the game flow. Standalone (tests, headless runs) the scene
// handles it at once: game over and the ending start a new game, the next
// zone is entered directly, the menu is ignored.
void DriveScene::raise(DriveRequest r) {
    if (sound_ && r != DriveRequest::None) sound_->stop_engine();
    if (managed_) {
        request_ = r;
        return;
    }
    switch (r) {
        case DriveRequest::GameOver: ++games_over_; new_game(1); break;
        case DriveRequest::Ending: status_ = "THE END"; new_game(1); break;
        case DriveRequest::NextZone: enter_zone(next_zone_); break;
        default: break;
    }
}

void DriveScene::begin_fade_in() {
    fade_.start_in(level_->palette);
    clock_.reset();
}

Palette DriveScene::screen_palette() const {
    Palette p = level_->palette;  // the cockpit is shown with the zone palette
    if (objects_->white_flash()) p.vga.fill(63);  // screen_flash_white_think: the DAC all white
    return p;
}

// player_think 0x31210 around the driving (state 2 runs step_frame's player
// part): the welcome wait, the intro camera, dying and the game-over count.
void DriveScene::player_state_frame() {
    switch (player_state_) {
        case 1:  // player_cam_script 0x31604, row 0
            if (kIntroCam[cam_index_] == 99) {
                player_state_ = 2;
                break;
            }
            player_->set_cam_z(kIntroCam[cam_index_]);
            if (--cam_counter_ < 1) {
                ++cam_index_;
                cam_counter_ = player_->fps_mul1();
            }
            break;
        case 3:  // dying: GAME OVER over the bullet holes
            overlay_ = 2;
            if (death_count_ > 19) {  // (the death camera row is selected but never run)
                overlay_ = 0;
                player_state_ = 4;
            }
            state4_count_ = 0;
            break;
        case 4:
            if (++state4_count_ > 2) raise(DriveRequest::GameOver);
            break;
        default: break;
    }
    if (player_state_ >= 3) {  // player_death_bulletholes 0x3ee34, from the main loop
        if (--holes_div_ < 0) holes_div_ = player_->fps_mul1();
        if (holes_div_ == 0) {
            if (holes_ < 10) {
                ++holes_;
                if (sound_) sound_->play(kSfxGunshot);
            } else {
                ++death_count_;
            }
        }
    }
}

void DriveScene::apply_porthole() {
    if (!game_.passenger) { cockpit_->clear_porthole(); return; }
    if (fares_->porthole_shows_object()) {
        if (!fares_->moni().frames.empty()) cockpit_->draw_porthole_object(fares_->moni().frames[0]);
    }
}

void DriveScene::key_down(Key key) {
    if (door_) return;  // play_kpg never reads the keyboard
    if (bay_) { bay_->key_down(key); return; }
    if (map_) { map_->key_down(key); return; }
    if (terminal_) { terminal_->key_down(key); return; }
    if (request_ != DriveRequest::None || fade_.active()) return;
    if (paused_) {  // pause_loop 0x133b0: any key resumes
        paused_ = false;
        accumulator_ = 0;  // the paused time is not game time (fixes B5)
        return;
    }
    if (player_state_ == 0) {  // kbd_any_key: start the intro camera
        overlay_ = 0;
        player_state_ = 1;
        cam_index_ = 0;
        cam_counter_ = player_->fps_mul1();
        return;
    }
    if (player_state_ != 2) return;  // game_key_commands runs in state 2 only
    int k = static_cast<int>(key) - static_cast<int>(Key::Num1);
    if (debug_keys_ && k >= 0 && k < kNumCities) { load_city(k); return; }
    switch (key) {
        case Key::Escape:  // game_key_commands 0x2ccff: not in SCITY nor during mission state 99
            if (game_.zone != 5 && game_.mission_state != 99) raise(DriveRequest::Menu);
            break;
        case Key::P:  // 0x2cea7: pause_flag
            paused_ = true;
            if (sound_) sound_->stop_engine();
            break;
        case Key::Tab: nitro_latch_ = true; break;
        case Key::Ctrl: ctrl_pressed_ = true; break;
        case Key::Alt: alt_pressed_ = true; break;
        case Key::Z: jump_latch_ = true; break;
        case Key::E: eject_latch_ = true; break;
        case Key::M: map_latch_ = true; break;
        case Key::T: target_latch_ = true; break;
        case Key::F1: look_ = 90; break;
        case Key::F2: look_ = 0; break;
        case Key::F3: look_ = -90; break;
        default: break;
    }
}

void DriveScene::char_input(char c) {
    if (terminal_ && !door_) terminal_->char_input(c);
}

// The main loop's order (actors_spec §1.2, driving_spec §0): spawn_dispatch
// sees last frame's cab, the player moves first (missions, then physics,
// then game_key_commands), then the street pool reacts to the cab's new
// position; the renderer draws what the thinks queued; hud_update and
// per_second_update close the frame.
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
    fares_->mission_update(player_->cab_state());  // player_think's first step
    if (player_state_ == 2) {
        player_->step(in, keys, renderer_->object_hits(), objects_.get());
        if (player_->hull() <= 0) player_state_ = 3;
        FareKeys fk;
        fk.eject = in.eject;
        fk.map = in.map;
        fk.target_next = in.target_next;
        fares_->key_commands(fk, player_->cab_state(), player_->knockback());
        ctrl_latch_ = keys.fire && in.fire;  // a consumer cleared it, or the key is up
        alt_latch_ = keys.cycle && in.alt;
    } else {
        player_state_frame();
    }
    objects_->run_objects(player_->cab_state());
    for (const PlayerOp& op : objects_->take_player_ops()) player_->apply(op);
    objects_->end_frame();
    const CabState cab = player_->cab_state();
    fares_->hud_frame(cab, !cab.anim_tick);
    battery_white_ = player_->battery_hud_frame();  // hud_draw_battery's flash test
    ++frames_;
    const int seconds = frames_ / static_cast<int>(Player::kStepHz);
    if (seconds != game_.game_seconds) {
        game_.game_seconds = seconds;
        fares_->per_second_update();
    }
}

void DriveScene::after_frame() {
    switch (fares_->take_porthole_event()) {
        case PortholeEvent::Clear: cockpit_->clear_porthole(); break;
        case PortholeEvent::Draw: apply_porthole(); break;
        case PortholeEvent::None: break;
    }
    if (game_.screen_request == 2) { open_map(fares_->map_mode()); return; }
    const DoorEvent door = player_->take_door_event();
    switch (door) {
        case DoorEvent::Repair:
        case DoorEvent::WeaponKing:
            // player_terrain_effects: the door's type in word 0x93802 and
            // screen_request 1; game_main case 1 runs bay_sequence 0x10df4.
            game_.screen_request = 1;
            open_bay(door == DoorEvent::Repair ? 1 : 3);
            return;
        case DoorEvent::ExitTerminal: open_exit_terminal(); return;
        case DoorEvent::Teleport: break;  // zone_teleport: no shipped door has these types
        case DoorEvent::None: break;
    }
    if (game_.zone == 5) {  // the exit lift
        const CabState cab = player_->cab_state();
        if (level_->map.at(cab.x >> 9, cab.y >> 9).block() == 8) {
            if (++lift_frames_ > kLiftPhaseEnd) { leave_scity(); return; }
        } else {
            lift_frames_ = 0;
        }
    }
    if (player_state_ == 2 && player_->hull() <= 0) player_state_ = 3;  // hit after the player's step
    if (player_->drowned() && request_ == DriveRequest::None) raise(DriveRequest::GameOver);  // game_state 2 at once
}

// The drive screen as it was shown, for the fade-out at a bay door.
Indexed8 DriveScene::current_screen(Palette& pal) {
    Indexed8 screen(kScreenW, kScreenH);
    render(screen, pal);
    return screen;
}

// baylink_exit_terminal 0x12d04: the BAYL0001/BAYLINK.KPG door, the
// terminal faded in, then (close_terminal) BAYL0033/BAYLKREV.KPG.
void DriveScene::open_exit_terminal() {
    if (sound_) sound_->stop_engine();
    Palette pal;
    Indexed8 screen = current_screen(pal);
    door_ = std::make_unique<Sequence>(data_, sound_);
    door_->screen() = screen;
    door_->palette() = door_->dac() = pal;
    door_->fade_out().image("bayl0001.img").fade_in().sound(0x11).kpg("baylink.kpg").fade_out();
    door_->call([this](Sequence& seq) {  // the terminal picture and its welcome text, faded in
        terminal_ = std::make_unique<ExitTerminal>(data_, ui_, game_.zone);
        terminal_->predraw();
        Palette tp;
        terminal_->render(seq.screen(), tp);
        seq.palette() = tp;
    });
    door_->fade_in();
}

// bay_sequence 0x10df4 (frontend_spec §5): the door, the shop, the door.
void DriveScene::open_bay(int type) {
    if (sound_) sound_->stop_engine();  // sound_engine_stop
    Palette pal;
    Indexed8 screen = current_screen(pal);
    ShopWallet w;
    w.money = game_.cash;
    w.inv = objects_->weapons().inv;
    w.hull = player_->hull();
    w.item_type[1] = player_->battery_type();
    w.item_amount[1] = player_->battery_charge();
    w.item_type[2] = player_->armour_level();
    w.item_amount[2] = player_->armour();
    w.item_amount[3] = player_->nitro_count();
    bay_ = std::make_unique<BayScene>(data_, ui_, economy_, type, game_.zone, w, screen, pal, sound_);
}

void DriveScene::close_bay() {
    const BayScene::Result r = bay_->result();
    const ShopWallet w = bay_->wallet();
    bay_.reset();
    game_.screen_request = 0;
    if (r == BayScene::Result::Map) {  // type 2: overview_map_screen(1), nothing restored
        open_map(1);
        return;
    }
    // What the shop changed.
    game_.cash = w.money;
    objects_->weapons().inv = w.inv;
    inventory_ = w.inv;
    player_->set_hull(w.hull);
    player_->set_battery(w.item_type[1], w.item_amount[1]);
    player_->set_armour(w.item_type[2], w.item_amount[2]);
    player_->set_nitro_count(w.item_amount[3]);
    // The restore: a repair/weapon/exit target picked on the map is dropped,
    // a job target kept. (The cockpit, the porthole and the weapon overlays
    // are not overwritten in the port; the bay time is not game time.)
    if (game_.target_kind != 2) game_.target_kind = 0;
    accumulator_ = 0;
    begin_fade_in();  // pal_fade_in(game palette)
}

void DriveScene::open_map(int mode) {
    if (sound_) sound_->stop_engine();
    map_ = std::make_unique<MapScreen>(data_, *fares_, *boda_, player_->cab_state(), mode);
}

void DriveScene::close_map() {
    fares_->take_porthole_event();  // (map_leave's: handled here, with the map's palette)
    if (game_.passenger && !fares_->porthole_shows_object())
        cockpit_->draw_porthole_portrait(build_porthole_portrait(*boda_, game_.look, map_->palette()));
    else
        apply_porthole();
    map_.reset();
    look_ = 0;  // hud_mode 2, look_dir 0
}

// The terminal is done: BAYL0033 and BAYLKREV.KPG, then the cockpit (in
// SCITY if the password was right) fades in.
void DriveScene::close_terminal() {
    Palette tp;
    Indexed8 screen(kScreenW, kScreenH);
    terminal_->render(screen, tp);
    door_ = std::make_unique<Sequence>(data_, sound_);
    door_->screen() = screen;
    door_->palette() = door_->dac() = tp;
    door_->fade_out().image("bayl0033.img").fade_in().sound(0x11).kpg("baylkrev.kpg").fade_out();
    door_->call([this](Sequence&) {
        const bool granted = terminal_->result() == ExitTerminal::Result::Granted;
        terminal_.reset();
        if (granted) enter_scity();  // (the original enters SCITY in the terminal's last frame)
        game_.screen_request = 0;
        accumulator_ = 0;
        begin_fade_in();
    });
}

// A door animation's retraces; when it ends the sub-scene it led to runs.
void DriveScene::step_door(double dt) {
    door_->update(dt);
    if (door_->done()) door_.reset();
}

void DriveScene::step_sub_screen() {
    if (door_) {
        step_door(1.0 / RetraceClock::kRetraceHz);
    } else if (bay_) {
        bay_->retrace();
        if (bay_->result() != BayScene::Result::Running) close_bay();
    } else if (map_) {
        map_->step();
        if (map_->done()) close_map();
    } else if (terminal_) {
        terminal_->step();
        if (terminal_->result() != ExitTerminal::Result::Running) close_terminal();
    }
}

bool DriveScene::sub_screen() const { return map_ || terminal_ || bay_ || door_; }

void DriveScene::simulate(const DriveInput& in, int n) {
    for (int i = 0; i < n; ++i) {
        if (sub_screen()) { step_sub_screen(); continue; }
        if (fade_.active()) {  // pal_fade_in after a bay blocks the game
            fade_.retrace();
            continue;
        }
        if (player_state_ == 0) {  // nobody presses a key in a headless run: drive at once
            overlay_ = 0;
            player_state_ = 2;
        }
        if (request_ != DriveRequest::None || paused_) continue;
        step_frame(in);
        renderer_->advance(1.0 / Player::kStepHz);
        // The original detects map-object contacts while rendering; keep the
        // records fresh for headless runs by rendering into a scratch buffer.
        static Indexed8 scratch(kScreenW, kScreenH);
        renderer_->render(player_->camera(), scratch, &objects_->draw_list());
        after_frame();
    }
}

void DriveScene::update(const KeyState& keys, double dt) {
    if (door_ || bay_) {
        if (door_) {
            step_door(dt);
        } else {
            bay_->update(keys, dt);
            if (bay_->result() != BayScene::Result::Running) close_bay();
        }
        accumulator_ = 0;
        return;
    }
    if (map_ || terminal_) {
        if (map_) {
            map_->update(keys, dt);
            if (map_->done()) close_map();
        } else {
            terminal_->update(keys, dt);
            if (sound_)
                for (int id : terminal_->take_sounds()) sound_->play(id);
            if (terminal_->result() != ExitTerminal::Result::Running && !door_) close_terminal();
        }
        if (sound_)
            for (int id : objects_->take_sounds()) sound_->play(id);
        accumulator_ = 0;
        return;
    }
    if (fade_.active()) {  // pal_fade_in blocks the game
        clock_.advance(dt, [&](bool retrace, bool) { if (retrace) fade_.retrace(); });
        accumulator_ = 0;
        return;
    }
    if (paused_ || request_ != DriveRequest::None) {
        accumulator_ = 0;
        return;
    }
    accumulator_ += dt;
    const double step = 1.0 / Player::kStepHz;
    while (accumulator_ >= step && !sub_screen() && !fade_.active() && request_ == DriveRequest::None) {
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
        in.eject = eject_latch_;
        in.map = map_latch_;
        in.target_next = target_latch_;
        in.look = look_;
        nitro_latch_ = jump_latch_ = eject_latch_ = map_latch_ = target_latch_ = false;
        step_frame(in);
        renderer_->advance(step);
        after_frame();
    }
    auto sounds = player_->take_sounds();
    for (int id : objects_->take_sounds()) sounds.push_back(id);
    if (sound_) {
        for (int id : sounds) sound_->play(id);
        if (!sub_screen() && request_ == DriveRequest::None && !paused_) {
            sound_->update_engine(player_->speed());
            sound_->set_loop(0, objects_->weapons().loop_a);  // the saw (sound_loopA/B)
            sound_->set_loop(1, objects_->weapons().loop_b);
        }
    }
}

// The centre-screen messages (cockpit_hud_spec §5.3): FONT.SPR glyphs drawn
// into the 3D view at (96,88) and (96,96), so they show through the windscreen.
void DriveScene::draw_centre_text(Indexed8& view) const {
    auto line = [&](const std::string& s, int x, int y) {
        for (char c : s) {
            const int f = static_cast<unsigned char>(c) - 0x20;
            if (f < 0 || static_cast<size_t>(f) >= font_.frames.size()) continue;
            const Indexed8& g = font_.frames[static_cast<size_t>(f)];
            blit(view, g, x, y, true);
            x += g.w;
            if (x > kScreenW) { x = 0; y += 8; }
        }
    };
    if (paused_) {  // draw_paused_message
        line(ui_.paused, 96, 88);
        line(ui_.press_key, 96, 96);
    } else if (overlay_ == 1) {
        line(ui_.welcome_game, 96, 88);
        line(ui_.press_start, 96, 96);
    } else if (overlay_ == 3) {
        line(ui_.welcome[static_cast<size_t>(std::clamp(game_.zone, 0, 4))], 96, 88);
        line(ui_.press_key, 96, 96);
    } else if (overlay_ == 2) {
        line(ui_.game_over, 96, 88);
    }
}

void DriveScene::render(Indexed8& screen, Palette& palette) {
    if (door_) { door_->render(screen, palette); return; }
    if (bay_) { bay_->render(screen, palette); return; }
    if (map_) { map_->render(screen, palette); return; }
    if (terminal_) { terminal_->render(screen, palette); return; }
    palette = fade_.active() ? fade_.shown() : screen_palette();
    CockpitMode mode = look_ > 0 ? CockpitMode::LookLeft : look_ < 0 ? CockpitMode::LookRight : CockpitMode::Forward;
    renderer_->set_view_window(Cockpit::view_window(mode));
    renderer_->set_fog_distance(objects_->render_fog());
    renderer_->render(player_->camera(), view_, &objects_->draw_list());
    cockpit_->draw_view_sprites(view_, objects_->screen_sprites());  // splats, side-gun flashes
    if (holes_ > 0 && mode == CockpitMode::Forward) {  // the death bullet holes, HUD mode 2 only
        std::vector<ScreenSprite> holes;
        for (int i = 0; i < holes_; ++i) holes.push_back({ScreenSprite::Damage, kHoleFrame, kHoles[i][0], kHoles[i][1], true});
        cockpit_->draw_view_sprites(view_, holes);
    }
    draw_centre_text(view_);

    HudState hud;
    hud.steer = player_->steer();
    hud.nitro_count = player_->nitro_count();
    hud.nitro_active = player_->nitro_active();
    hud.hull = player_->hull();
    hud.view_heading16 = player_->view_heading16();
    hud.armour = player_->armour();
    hud.armour_type = player_->armour_level();
    hud.battery = player_->battery_charge();
    hud.battery_white = battery_white_;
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
    const ObjectSystem::UziArm arm = objects_->uzi_arm();
    hud.uzi_arm_frame = arm.frame;
    hud.uzi_arm_x = arm.x;
    hud.uzi_arm_y = arm.y;
    // Money, the fare meter and timer, the compass, the ticker (fares.h).
    hud.money = game_.cash;
    hud.passenger = game_.passenger;
    hud.fare_value = game_.fare_value;
    hud.fare_seconds_left = game_.fare_limit - game_.fare_elapsed;
    const HudTarget& t = fares_->hud_target();
    hud.target_label = t.label;
    hud.has_target = t.active;
    hud.target_dx = t.dx;
    hud.target_dy = t.dy;
    hud.ticker = fares_->ticker_cells();
    cockpit_->compose(mode, view_, hud, screen);
}

void DriveScene::leave() {
    if (sound_) sound_->stop_engine();
}

std::string DriveScene::caption() const {
    if (bay_) return bay_->type() == 3 ? "weapon bay" : "repair bay";
    if (door_) return "bay door";
    if (map_) return "overview map";
    if (terminal_) return "exit terminal";
    char buf[320];
    Camera c = player_->camera();
    const Inventory& inv = objects_->weapons().inv;
    const int w = inv.current;
    std::snprintf(buf, sizeof buf,
                  "%s  $%d  speed %d  hull %d  x %.0f y %.0f z %.0f  cars %d  peds %d  weapon %d.%d ammo %d  "
                  "fare %s mission %d/%d state %d  %s",
                  city_name(level_->city), game_.cash, player_->speed(), player_->hull(), c.x, c.y, c.z,
                  objects_->count_vehicles(), objects_->count_peds(), w, w >= 0 ? inv.level[static_cast<size_t>(w)] : 0,
                  w >= 0 ? inv.ammo[static_cast<size_t>(w)] : 0, game_.passenger ? "aboard" : "-",
                  game_.mission_progress & 0x7f, game_.zone < 5 ? kZoneMissions[game_.zone] : 0, game_.mission_state,
                  status_.c_str());
    return buf;
}

}  // namespace q
