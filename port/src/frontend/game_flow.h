#pragma once
// The top-level scene: game_main's state machine (notes/frontend_spec.md
// §7.2). Attract (logos, title, slides, prologue) -> options menu -> level
// start (WAIT.IMG) -> playing (DriveScene, kept alive behind the in-game
// menu) -> game over (FOLDERF5/F6) or the ending -> menu, until Quit Game.
//
// Hooks for later work:
//  - Load Game / Save Game in the menu call open_load_menu() / open_save_menu()
//    (TODO(save): the save/load screens of §3 and save_format_spec.md; a
//    loaded game goes through start_level() with loaded = true, which starts
//    paused without a welcome overlay, §4.5).
//  - The bays are DriveScene sub-scenes (§5) and need nothing here.

#include <memory>
#include <string>

#include "assets/game_data.h"
#include "assets/spr.h"
#include "core/scene.h"
#include "frontend/options_menu.h"
#include "frontend/sequence.h"
#include "game/ui_text.h"
#include "viewer/drive_scene.h"

namespace q {

class GameFlow : public Scene {
public:
    struct Options {
        bool skip_intro = false;  // --skip-intro / skip_intro = 1: start at the menu
        bool debug = false;       // --debug: DriveScene's city keys 1-6
        int drive_city = -1;      // --drive N: start driving in city N at once
        uint32_t seed = 1;        // srand(time()) 0x101cc
    };
    enum class Phase { Attract, Menu, LevelStart, Playing, Transition, Quit };

    GameFlow(const GameData& data, SoundBank* sound, Options opt);
    ~GameFlow() override;

    void key_down(Key key) override;
    void char_input(char c) override;
    void update(const KeyState& keys, double dt) override;
    void render(Indexed8& screen, Palette& palette) override;
    std::string caption() const override;
    void leave() override;
    bool captures_escape() const override { return true; }

    Phase phase() const { return phase_; }
    bool quit_requested() const { return phase_ == Phase::Quit; }
    DriveScene* drive() { return drive_.get(); }
    OptionsMenu* menu() { return menu_.get(); }
    Sequence* sequence() { return seq_.get(); }
    // True while the driving controls are live (the platform's key remapping
    // applies only then; menus keep the fixed keys).
    bool driving() const;

    // A new game from the menu: WAIT screen, zone 1, overlay 1.
    void start_new_game();
    // Development (F7, --drive): a new game in `zone` at once, no screens.
    void start_driving(int zone);
    // Load/Save Game stubs (see above).
    void open_load_menu();
    void open_save_menu();

private:
    enum class After { Menu, MenuInGame, Playing };
    void open_menu(bool in_game);
    void start_level(std::function<void()> load);
    void begin_sequence(std::unique_ptr<Sequence> seq, After after);
    std::unique_ptr<Sequence> from_driving_picture();  // a sequence starting on the current driving frame
    void ensure_drive(int city);
    void handle_drive_request();

    const GameData& data_;
    Options opt_;
    UiText ui_;
    std::shared_ptr<const SpriteBank> font_;
    Phase phase_ = Phase::Attract;
    After after_ = After::Menu;
    std::unique_ptr<Sequence> seq_;
    std::unique_ptr<OptionsMenu> menu_;
    std::unique_ptr<DriveScene> drive_;
    std::string status_;
};

}  // namespace q
