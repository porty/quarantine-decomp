#pragma once
// The overview map (overview_map_screen 0x50260, notes/fares_missions_spec.md
// §2): the 640x400 KEMOMAP picture with the zone's district highlighted, the
// bays, the cab and the destination, and the dialogue panel. The original
// draws into a 640-wide Mode X screen and shows a 320x160 window of it above
// the top 40 rows (the panel); text is printed in an off-screen strip of the
// same memory and copied into the panel. The port keeps that layout: vram_ is
// the 640x400 screen, and the panel's copies are rectangle copies within it.
//
// It runs at the original's 70 map frames per second (one per VGA retrace).
// The game logic (offer, answer, payment, progression) is FareSystem's.

#include <memory>
#include <string>
#include <vector>

#include "assets/fare_text.h"
#include "assets/game_data.h"
#include "assets/spr.h"
#include "core/scene.h"
#include "game/fares.h"

namespace q {

// The BODA layers of a passenger portrait drawn at (x, y) (boda_draw 0x44ee0).
class BodaArt {
public:
    explicit BodaArt(const GameData& data) : data_(data) {}
    void draw(Indexed8& dst, const PassengerLook& look, int x, int y);

private:
    const SpriteBank& bank(int n);
    const GameData& data_;
    std::vector<std::unique_ptr<SpriteBank>> banks_;  // BODA1..BODA102, loaded on use
};

// The cockpit porthole's picture (§1.9): the portrait drawn at (0,0) on a
// cleared screen, a 40x45 block from x 8, each colour turned into
// 79 - min(31, (r+g+b)/6) of the map palette.
Indexed8 build_porthole_portrait(BodaArt& boda, const PassengerLook& look, const Palette& map_palette);

class MapScreen : public Scene {
public:
    static constexpr double kFrameHz = 70.0;

    // overview_map_screen(mode): 0 browse (M key), 1 pickup / arrival / end of a job.
    MapScreen(const GameData& data, FareSystem& fares, BodaArt& boda, const CabState& cab, int mode);

    void key_down(Key key) override;
    void update(const KeyState& keys, double dt) override;
    void render(Indexed8& screen, Palette& palette) override;
    bool captures_escape() const override { return true; }

    // One map frame (the loop body, 0x50e1b).
    void step();
    bool done() const { return done_; }
    int frames() const { return frame_; }
    const Palette& palette() const { return pal_; }

private:
    struct Rect { int x, y, w, h; };
    // The VRAM copies the panel uses: grab a w x h block, put it elsewhere.
    void copy_rect(int sx, int sy, int w, int h, int dx, int dy);
    void blit640(int frame, int x, int y, bool transparent);
    void text(const std::string& s, int page, int x, int y);  // FUN_0003d500 (advances the text position)
    void start_typewriter(const std::string* s, int skip);
    void typewriter_step();     // fare_text_typewriter_step 0x4fdd8
    int map_input(int frame);   // 0x51538
    void select_icon(Key dir);  // map_select_icon_dir 0x517d4
    void draw_frame();          // map_draw_frame 0x51d38
    void draw_panel();          // map_draw_panel 0x523ac
    void scroll_to(int px, int py);  // map_scroll_to 0x4fc48
    void draw_passenger();      // the portrait and the PACK picture at entry (§1.9)
    void leave();               // §2.6
    int map_x(int world_x) const;  // world / 256 + the district offset
    int map_y(int world_y) const;

    const GameData& data_;
    FareSystem& fares_;
    GameState& game_;
    BodaArt& boda_;
    CabState cab_;
    int mode_ = 0;
    int result_ = 0;
    bool done_ = false;
    double accumulator_ = 0;

    Indexed8 vram_{640, 400};
    Palette pal_;
    SpriteBank icons_;  // MAPICONS.SPR
    std::vector<BayRecord> bays_;
    int selected_ = -1;  // a9c58: the selected bay, -1 = the cab

    int frame_ = 0;
    int scroll_x_ = 0, scroll_y_ = 100;  // a9c98 / a9c96
    int redraw_ = 1;                     // a9c8e: 1 all, 2 selection, 3 cash only
    int slide_ = 0;                      // a9c8a: the place text sliding in (140 -> 52)
    int reveal_ = 0;                     // a9c92: DIST/FARE revealed over 12 frames
    bool cursor_saved_ = false;          // a9c88
    Indexed8 cursor_bg_{20, 20};
    int cursor_x_ = 0, cursor_y_ = 0;
    int text_x_ = 0, text_y_ = 0;        // 0x9de68 / 0x9de6a (text_set_pos)
    // The typewriter (a9c54 pointer, a9c7a line x / a9c7c y, a9c7e x, a9c80 column)
    const std::string* tw_str_ = nullptr;
    size_t tw_pos_ = 0;
    int tw_line_x_ = 52, tw_x_ = 52, tw_y_ = 5, tw_col_ = 0;
    std::string place_text_;  // the strings typed from the exe (PARCEL DELIVERY.)
    // Key latches (the keyboard handler's key[] bytes)
    bool k_up_ = false, k_down_ = false, k_left_ = false, k_right_ = false;
    bool k_y_ = false, k_n_ = false, k_space_ = false, k_esc_ = false;
};

}  // namespace q
