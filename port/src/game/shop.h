#pragma once
// The repair and weapon shops' rules without the drawing (bay_sequence
// 0x10df4 and the bay_shop_* routines; notes/frontend_spec.md §5.4-5.9).
// The shop state, the prices from GAME.ENC, the stock from BSTOCK.ENC,
// what each key and purchase does. One frame() is one 70 Hz retrace of the
// shop loop. Keys are latched like the original's key[] array: a press is
// kept until the routine that reads it runs (the F-keys and Up/Down wait
// while YES/NO is shown, every key waits during the purchase flash).
// Left/Right are read as held keys in quantity mode.
//
// Deviations (both are original bugs that let the player buy on credit or
// for free; the port fixes them):
// - B7: shop_wk_select_category 0x10b60 leaves the quantity flag set, so
//   F1..F6 in ammo mode followed by Enter asks YES/NO for a weapon without
//   the money check and money can go negative. The port clears the flag.
// - B8: shop_rep_fkeys 0x1236c leaves quantity mode on, so F2/F3 while
//   buying nitro or repairs turn the battery or armour row into a quantity
//   at $0 per unit (their unit price in GAME.ENC is 0): free charge or
//   armour points. The port clears quantity mode there too.

#include <array>
#include <cstdint>
#include <span>
#include <vector>

#include "assets/economy.h"
#include "game/weapons.h"

namespace q {

// BSTOCK.ENC (load_bstock_enc 0x12bb4): per zone 50 s16 flags, 6 Weapon King
// categories x 5 items, then 4 repair categories x 5 items.
struct ShopStock {
    std::array<uint8_t, 30> weapon{};  // 0x83c40[cat*5 + slot]
    std::array<uint8_t, 20> repair{};  // 0x83c7c[cat*5 + slot]
    bool weapon_at(int cat, int slot) const;
    bool repair_at(int cat, int slot) const;
};
ShopStock parse_bstock(std::span<const uint8_t> file, int zone);

// The globals a shop reads and changes, in the original's units.
struct ShopWallet {
    int money = 0;          // s16 0x93926
    Inventory inv;          // weapon_table 0x915b8 and the current weapon 0x93884
    int hull = 400;         // word 0x93920 (400 = 100 %)
    // repair_items 0x92588: {type, amount} per repair category. [1] battery
    // (0x92590 / 0x92594), [2] armour (0x92598 / 0x9259c), [3] nitro (amount
    // = nitro count 0x925a4); [0] and [4] are never read.
    std::array<int, 5> item_type{};
    std::array<int, 5> item_amount{};
};

// bay_sequence 0x10df4 before either shop opens: a fitted battery is filled
// to its capacity (word 0x9156c + 8*type = repairs[2 + type].capacity) for free.
void bay_entry_recharge(ShopWallet& w, const Economy& eco);

class Shop {
public:
    enum class Kind { Repair = 1, WeaponKing = 3 };  // word 0x83c34
    enum class Input { F1, F2, F3, F4, F5, F6, Up, Down, Left, Right, Enter, Space, Escape };
    static constexpr int kFlashFrames = 20;  // word 0x8e762 after a purchase

    // Sound ids (the 44-sample bank).
    static constexpr int kSoundClick = 5;     // CLICKER.VOC
    static constexpr int kSoundBuy = 0xb;     // HAHAHA.VOC
    static constexpr int kSoundTing = 0x21;   // TING.VOC

    // bay_sequence's shop set-up: the state cleared, category 0, and in the
    // Weapon King the owned roof gun's item if this zone stocks it.
    Shop(Kind kind, const Economy& eco, const ShopStock& stock, const ShopWallet& wallet);

    void press(Input k);  // a key went down (sets its latch)
    // One frame of the shop loop (bay_shop_frame 0x112e4 without the
    // drawing). left_held/right_held: whether the arrows are still down;
    // their latches are cleared after the frame when released.
    void frame(bool left_held, bool right_held);

    Kind kind() const { return kind_; }
    bool weapon_king() const { return kind_ == Kind::WeaponKing; }
    bool running() const { return running_; }           // word 0x8e776
    int category() const { return category_; }          // word 0x8e76e
    int slot() const { return slot_; }                  // word 0x8e75e
    int quantity() const { return quantity_; }          // word 0x83c36
    bool quantity_flag() const { return qflag_; }       // word 0x83c38
    bool quantity_mode() const { return mode_; }        // word 0x8e766 (ammo mode)
    bool confirming() const { return confirming_; }     // word 0x8e778
    int flash() const { return flash_; }                // word 0x8e762
    int categories() const { return weapon_king() ? 6 : 4; }
    // GAME.ENC record of the selected item: weapons[cat*5 + slot] or repairs[cat*3 + slot].
    int record() const;
    // shop_compute_price 0x1166c for the current state (word 0x8e76c).
    int price() const;
    // The selected item is the owned weapon (Weapon King: CYCLE/AMMO bar, Enter buys ammo).
    bool owns_selected() const;
    // shop_draw_button_bar 0x12154: BFONT4 frame 86..92.
    int button_bar_frame() const;
    const ShopWallet& wallet() const { return w_; }
    ShopWallet& wallet() { return w_; }
    const ShopStock& stock() const { return stock_; }
    std::vector<int> take_sounds() { std::vector<int> s; s.swap(sounds_); return s; }

private:
    bool stocked(int cat, int slot) const;
    void input();               // bay_shop_input 0x1135c
    void select_category(int c);  // shop_wk_select_category 0x10b60 / the repair version
    void select();              // bay_shop_select 0x1284c
    void quantity_keys();       // shop_quantity_keys 0x123e8
    void item_cycle_keys();     // shop_item_cycle_keys 0x126f0
    void cancel();
    bool& latch(Input k) { return latch_[static_cast<size_t>(k)]; }
    bool take(Input k);
    void sound(int id) { sounds_.push_back(id); }

    Kind kind_;
    const Economy& eco_;
    ShopStock stock_;
    ShopWallet w_;
    int category_ = 0, slot_ = 0, quantity_ = 0;
    bool qflag_ = false, mode_ = false, confirming_ = false, running_ = true;
    int flash_ = 0;
    int rep_delay_ = 10, rep_countdown_ = 0, rep_counter_ = 0;  // 0x8e748 / 0x8e74a / 0x84118
    std::array<bool, 13> latch_{};
    std::vector<int> sounds_;
};

}  // namespace q
