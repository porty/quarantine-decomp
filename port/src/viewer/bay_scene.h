#pragma once
// The repair and weapon bays (bay_sequence 0x10df4, notes/frontend_spec.md
// §5): a DriveScene sub-scene like the overview map and the exit terminal.
//
//   DoorIn   fade the cockpit out, BAYS0001.IMG, BAYARM (sound 0x11) and
//            BAYS.KPG (the door opens)
//   Shop     the Weapon King (type 3, WEAPKING.IMG) or the repairman (any
//            other type, REPAIRMA.IMG), 70 frames a second; the battery is
//            recharged for free on the way in
//   DoorOut  BAYS0033.IMG, BAYARM and BAYR.KPG (the door closes), fade out
//
// Type 2 (no door in the shipped maps has it) shows the door opening and
// then asks for the overview map, without the closing door.
//
// The rules are game/shop.h; this scene draws them: the item panel, the
// lists, the money, the condition bar and the button bar from BFONT1-4,
// INAMES, CWICON1-4 and RICONS, and the selection by palette highlights.
// Keys pressed during the door animations are ignored (the original's key
// latches would keep them for the shop: a press of Esc there left the shop
// on its first frame).

#include <array>
#include <memory>
#include <vector>

#include "assets/economy.h"
#include "assets/game_data.h"
#include "assets/spr.h"
#include "core/scene.h"
#include "frontend/sequence.h"
#include "game/shop.h"
#include "game/ui_text.h"

namespace q {

class ShopPainter;

class BayScene : public Scene {
public:
    enum class Result { Running, Done, Map };

    // type = word 0x93802 (1 repair, 2 map, 3 Weapon King). drive_screen and
    // game_palette are what the cockpit showed (faded out first).
    BayScene(const GameData& data, const UiText& ui, const Economy& eco, int type, int zone, const ShopWallet& wallet,
             const Indexed8& drive_screen, const Palette& game_palette, SoundBank* sound = nullptr);
    ~BayScene() override;

    void key_down(Key key) override;
    void update(const KeyState& keys, double dt) override;
    void render(Indexed8& screen, Palette& palette) override;
    bool captures_escape() const override { return true; }

    // One retrace (headless runs).
    void retrace(bool left_held = false, bool right_held = false);
    Result result() const;
    int type() const { return type_; }
    // The shop, once its loop has begun (null during the door animation).
    Shop* shop() { return shop_open_ ? shop_.get() : nullptr; }
    // The state the shop leaves behind (money, weapons, hull, battery,
    // armour, nitro); the entry wallet until the shop has opened.
    const ShopWallet& wallet() const;
    const Sequence& sequence() const { return seq_; }

private:
    friend class ShopTask;
    void open_shop(Sequence& seq);  // the shop set-up after the door opened

    const UiText& ui_;
    const Economy& eco_;
    int type_ = 1, zone_ = 0;
    ShopWallet entry_wallet_;
    Sequence seq_;
    std::unique_ptr<Shop> shop_;
    std::unique_ptr<ShopPainter> painter_;
    bool shop_open_ = false;  // the shop loop is running: keys go to the shop
    bool left_held_ = false, right_held_ = false;
};

// The shop screen: the background picture, the per-frame drawing and the
// highlighted palette (frontend_spec §5.3). Exposed for headless renders.
class ShopPainter {
public:
    ShopPainter(const GameData& data, const UiText& ui, bool weapon_king);
    // bay_shop_frame's drawing (and shop_draw_button_bar) onto the canvas.
    void draw(const Shop& shop);
    // The screen palette with the highlight records applied (§5.3).
    Palette palette(const Shop& shop) const;
    const Indexed8& canvas() const { return canvas_; }

private:
    const Indexed8* frame(const SpriteBank& bank, int i) const;
    void put(const SpriteBank& bank, int frame, int x, int y);
    // Decimal digits, most significant first; the first is not reduced mod 10
    // unless mod_first (the condition readout's v%1000/100).
    void digits(const SpriteBank& bank, int base, int value, std::initializer_list<int> xs, int y, bool mod_first = false);
    void text(const std::string& s, int x, int y, int style);
    void draw_count(const Shop& shop, int row, int value, int style);
    void draw_wk_item(const Shop& shop);
    void draw_wk_list(const Shop& shop);
    void draw_rep_item(const Shop& shop);
    void draw_rep_list(const Shop& shop);
    void draw_status(const Shop& shop);  // bay_shop_draw 0x118a4: money, condition

    const UiText& ui_;
    bool wk_;
    Indexed8 canvas_{kScreenW, kScreenH};
    Palette base_;
    // Item icon banks by their pointer: 0x9339c CWICON1, 0x933a4 CWICON2,
    // 0x933a0 CWICON3 (Weapon King) or RICONS (repairman), 0x933a8 CWICON4.
    std::array<SpriteBank, 4> icon_;
    SpriteBank inames_;
    std::array<SpriteBank, 4> bfont_;  // BFONT1..4 (0x8f5e8..0x8f5f4)
};

}  // namespace q
