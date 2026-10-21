#include "frontend/game_flow.h"

#include "audio/sound_bank.h"
#include "frontend/scripts.h"

namespace q {

GameFlow::GameFlow(const GameData& data, SoundBank* sound, Options opt)
    : data_(data), opt_(opt), ui_(UiText::load(data)), font_(load_story_font(data)), slots_(opt_.save_dir) {
    attach_sound(sound);
    slots_.on_written = opt_.on_save_written;
    if (opt_.map_base) map_base_ = {*opt_.map_base, true};
    if (opt_.drive_city >= 0) {
        start_driving(opt_.drive_city);
    } else if (opt_.skip_intro) {
        open_menu(false);
    } else {
        auto seq = std::make_unique<Sequence>(data_, sound_);
        build_attract(*seq, font_, ui_.prologue);
        seq_ = std::move(seq);
        phase_ = Phase::Attract;
    }
}

GameFlow::~GameFlow() = default;

void GameFlow::ensure_drive(int city) {
    if (drive_) return;
    drive_ = std::make_unique<DriveScene>(data_, city);
    drive_->game().crand.seed(opt_.seed);
    drive_->attach_sound(sound_);
    drive_->set_managed(true);
    drive_->set_debug_keys(opt_.debug);
}

void GameFlow::start_driving(int zone) {
    seq_.reset();
    menu_.reset();
    const bool fresh = !drive_;
    ensure_drive(zone);
    save_base_ = save::new_game_base();
    if (zone >= 0 && zone < 5) drive_->new_game(zone);  // SCITY (5): the debug start
    else if (!fresh) drive_->load_city(zone);
    phase_ = Phase::Playing;
}

void GameFlow::open_menu(bool in_game) {
    if (sound_) sound_->stop_engine();
    save_menu_.reset();
    menu_ = std::make_unique<OptionsMenu>(data_, sound_, in_game);
    seq_.reset();
    phase_ = Phase::Menu;
}

void GameFlow::begin_sequence(std::unique_ptr<Sequence> seq, After after) {
    seq_ = std::move(seq);
    after_ = after;
    phase_ = Phase::Transition;
}

std::unique_ptr<Sequence> GameFlow::from_driving_picture() {
    auto seq = std::make_unique<Sequence>(data_, sound_);
    Indexed8 frame(kScreenW, kScreenH);
    Palette pal;
    if (drive_) drive_->render(frame, pal);
    seq->call([frame, pal](Sequence& s) {
        s.screen() = frame;
        s.palette() = pal;
        s.dac() = pal;
    });
    return seq;
}

// game_state 3 (§4.5): the WAIT screen while the level loads, then the
// driving screen fades the zone palette in.
void GameFlow::start_level(std::function<void()> load) {
    auto seq = std::make_unique<Sequence>(data_, sound_);
    build_level_start(*seq, std::move(load));
    menu_.reset();
    begin_sequence(std::move(seq), After::Playing);
    phase_ = Phase::LevelStart;
}

void GameFlow::start_new_game() {
    // options_menu_select: zone 1, reset_level_state, reset_player_inventory.
    start_level([this] {
        ensure_drive(1);
        save_base_ = save::new_game_base();
        drive_->new_game(1);
    });
}

void GameFlow::open_load_menu() { open_save_load(SaveLoadMenu::Mode::Load); }
void GameFlow::open_save_menu() { open_save_load(SaveLoadMenu::Mode::Save); }

// save_load_menu(mode) 0x46fc0 over the options menu.
void GameFlow::open_save_load(SaveLoadMenu::Mode mode) {
    if (!menu_) return;
    SaveLoadMenu::Host host;
    host.read = [this](int slot) { return slots_.read(slot); };
    host.save = [this](int slot, const std::string& desc) { return save_to_slot(slot, desc); };
    Indexed8 shown(kScreenW, kScreenH);
    Palette pal;
    menu_->render(shown, pal);
    save_menu_ = std::make_unique<SaveLoadMenu>(data_, ui_, sound_, mode, std::move(host), shown, pal);
    status_.clear();
}

bool GameFlow::save_to_slot(int slot, const std::string& description) {
    if (!drive_ || drive_->game().zone > 4) return false;  // (the menu cannot open in SCITY)
    const save::SaveImage img = save::capture(drive_->save_session(), save_base_, map_base_, description);
    std::string err;
    const bool ok = slots_.write(slot, save::serialise(img), &err);
    status_ = ok ? "saved to " + slots_.dir().string() : "save failed: " + err;
    return ok;
}

bool GameFlow::load_from_slot(int slot) {
    const std::optional<std::vector<uint8_t>> file = slots_.read(slot);
    if (!file) return false;
    std::optional<save::SaveImage> img = save::parse(*file);
    if (!img) return false;
    // game_state 3 with load_start_paused (§4.5): the WAIT screen while the
    // saved zone loads, then the game, paused.
    start_level([this, image = *img] {
        ensure_drive(save::saved_zone(image));
        drive_->load_game(image, map_base_);
        save_base_ = image;
    });
    return true;
}

void GameFlow::handle_drive_request() {
    switch (drive_->take_request()) {
        case DriveRequest::None: return;
        case DriveRequest::Menu: {  // main loop 0x104cc: pal_fade_out(game palette); options_menu(1)
            auto seq = from_driving_picture();
            seq->fade_out();
            begin_sequence(std::move(seq), After::MenuInGame);
            break;
        }
        case DriveRequest::GameOver: {  // game_main 0x10704
            auto seq = from_driving_picture();
            build_game_over(*seq);
            begin_sequence(std::move(seq), After::Menu);
            break;
        }
        case DriveRequest::NextZone: {  // leave_scity: the level restart with overlay 3
            auto seq = from_driving_picture();
            seq->fade_out();
            const int zone = drive_->next_zone();
            build_level_start(*seq, [this, zone] { drive_->enter_zone(zone); });
            begin_sequence(std::move(seq), After::Playing);
            break;
        }
        case DriveRequest::Ending: {  // play_ending 0x10918
            auto seq = from_driving_picture();
            seq->fade_out();
            build_ending(*seq, font_, ui_.epilogue);
            begin_sequence(std::move(seq), After::Menu);
            break;
        }
    }
}

bool GameFlow::driving() const {
    return phase_ == Phase::Playing && drive_ && !drive_->sub_screen();
}

void GameFlow::key_down(Key key) {
    switch (phase_) {
        case Phase::Attract:
        case Phase::LevelStart:
        case Phase::Transition:
            if (seq_) seq_->key_down(key);
            break;
        case Phase::Menu:
            if (save_menu_) save_menu_->key_down(key);
            else if (menu_) menu_->key_down(key);
            break;
        case Phase::Playing:
            if (drive_) drive_->key_down(key);
            break;
        case Phase::Quit: break;
    }
}

void GameFlow::char_input(char c) {
    if (phase_ == Phase::Playing && drive_) drive_->char_input(c);
    if (phase_ == Phase::Menu && save_menu_) save_menu_->char_input(c);
}

void GameFlow::update(const KeyState& keys, double dt) {
    switch (phase_) {
        case Phase::Attract:
            seq_->update(dt);
            if (seq_->done()) open_menu(false);
            break;
        case Phase::LevelStart:
        case Phase::Transition:
            seq_->update(dt);
            if (!seq_->done()) break;
            seq_.reset();
            if (after_ == After::Playing) {
                drive_->begin_fade_in();
                phase_ = Phase::Playing;
            } else {
                open_menu(after_ == After::MenuInGame);
            }
            break;
        case Phase::Menu: {
            if (save_menu_) {
                save_menu_->update(dt);
                switch (save_menu_->result()) {
                    case SaveLoadMenu::Result::Running: break;
                    case SaveLoadMenu::Result::Leave:  // back to OPTION.IMG, faded in
                        save_menu_.reset();
                        menu_->reshow();
                        break;
                    case SaveLoadMenu::Result::Load: {
                        const int slot = save_menu_->slot();
                        save_menu_.reset();
                        if (!load_from_slot(slot)) {
                            status_ = "the save could not be read";
                            menu_->reshow();
                        }
                        break;
                    }
                }
                break;
            }
            menu_->update(dt);
            switch (menu_->take_choice()) {
                case OptionsMenu::NewGame: start_new_game(); break;
                case OptionsMenu::Resume:  // options_resume_game 0x2aefc
                    menu_.reset();
                    drive_->begin_fade_in();
                    phase_ = Phase::Playing;
                    break;
                case OptionsMenu::LoadGame: open_load_menu(); break;
                case OptionsMenu::SaveGame: open_save_menu(); break;
                case OptionsMenu::QuitGame: phase_ = Phase::Quit; break;
                default: break;
            }
            break;
        }
        case Phase::Playing:
            drive_->update(keys, dt);
            handle_drive_request();
            break;
        case Phase::Quit: break;
    }
}

void GameFlow::render(Indexed8& screen, Palette& palette) {
    switch (phase_) {
        case Phase::Menu:
            if (save_menu_) save_menu_->render(screen, palette);
            else menu_->render(screen, palette);
            break;
        case Phase::Playing: drive_->render(screen, palette); break;
        case Phase::Quit:
            screen.clear();
            palette.vga.fill(0);
            break;
        default:
            if (seq_) seq_->render(screen, palette);
            break;
    }
}

std::string GameFlow::caption() const {
    switch (phase_) {
        case Phase::Attract: return "title";
        case Phase::Menu: {
            const std::string what = !save_menu_ ? "options"
                                     : save_menu_->mode() == SaveLoadMenu::Mode::Save ? "save game" : "load game";
            return status_.empty() ? what : what + " - " + status_;
        }
        case Phase::LevelStart: return "please wait";
        case Phase::Transition: return "";
        case Phase::Playing: return drive_ ? drive_->caption() : "";
        case Phase::Quit: return "quit";
    }
    return {};
}

void GameFlow::leave() {
    if (drive_) drive_->leave();
    if (sound_) sound_->stop_stream();
}

}  // namespace q
