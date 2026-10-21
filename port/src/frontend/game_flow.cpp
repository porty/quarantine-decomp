#include "frontend/game_flow.h"

#include "audio/sound_bank.h"
#include "frontend/scripts.h"

namespace q {

GameFlow::GameFlow(const GameData& data, SoundBank* sound, Options opt)
    : data_(data), opt_(opt), ui_(UiText::load(data)), font_(load_story_font(data)) {
    attach_sound(sound);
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
    if (zone >= 0 && zone < 5) drive_->new_game(zone);  // SCITY (5): the debug start
    else if (!fresh) drive_->load_city(zone);
    phase_ = Phase::Playing;
}

void GameFlow::open_menu(bool in_game) {
    if (sound_) sound_->stop_engine();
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
        drive_->new_game(1);
    });
}

void GameFlow::open_load_menu() {
    // TODO(save): save_load_menu(1) (§3) and load_game (save_format_spec.md);
    // on success: start_level with the loaded state, paused, player_state 2.
    status_ = "Load Game is not ported yet";
}

void GameFlow::open_save_menu() {
    // TODO(save): save_load_menu(0) (§3) and save_game (save_format_spec.md).
    status_ = "Save Game is not ported yet";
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
    return phase_ == Phase::Playing && drive_ && !drive_->map() && !drive_->terminal();
}

void GameFlow::key_down(Key key) {
    switch (phase_) {
        case Phase::Attract:
        case Phase::LevelStart:
        case Phase::Transition:
            if (seq_) seq_->key_down(key);
            break;
        case Phase::Menu:
            if (menu_) menu_->key_down(key);
            break;
        case Phase::Playing:
            if (drive_) drive_->key_down(key);
            break;
        case Phase::Quit: break;
    }
}

void GameFlow::char_input(char c) {
    if (phase_ == Phase::Playing && drive_) drive_->char_input(c);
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
        case Phase::Menu: menu_->render(screen, palette); break;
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
        case Phase::Menu: return status_.empty() ? "options" : "options - " + status_;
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
