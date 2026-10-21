#include "game/shop.h"

#include <algorithm>

namespace q {

bool ShopStock::weapon_at(int cat, int slot) const {
    if (cat < 0 || cat > 5 || slot < 0 || slot > 4) return false;
    return weapon[static_cast<size_t>(cat * 5 + slot)] != 0;
}

bool ShopStock::repair_at(int cat, int slot) const {
    if (cat < 0 || cat > 3 || slot < 0 || slot > 4) return false;
    return repair[static_cast<size_t>(cat * 5 + slot)] != 0;
}

// load_bstock_enc 0x12bb4: word zone*50 + cat*5 + slot for the Weapon King,
// zone*50 + 30 + cat*5 + slot for the repairman. (The game asks for 1000
// bytes of the 500-byte file; words past the end are treated as 0.)
ShopStock parse_bstock(std::span<const uint8_t> file, int zone) {
    auto word = [&](int i) -> int {
        const size_t o = static_cast<size_t>(i) * 2;
        if (i < 0 || o + 1 >= file.size()) return 0;
        return static_cast<int16_t>(file[o] | (file[o + 1] << 8));
    };
    ShopStock s;
    const int base = std::clamp(zone, 0, 4) * 50;
    for (int i = 0; i < 30; ++i) s.weapon[static_cast<size_t>(i)] = word(base + i) != 0;
    for (int i = 0; i < 20; ++i) s.repair[static_cast<size_t>(i)] = word(base + 30 + i) != 0;
    return s;
}

void bay_entry_recharge(ShopWallet& w, const Economy& eco) {
    const int t = w.item_type[1];
    if (t != 0) w.item_amount[1] = eco.repairs[static_cast<size_t>(std::clamp(2 + t, 0, 11))].capacity;
}

Shop::Shop(Kind kind, const Economy& eco, const ShopStock& stock, const ShopWallet& wallet)
    : kind_(kind), eco_(eco), stock_(stock), w_(wallet) {
    // bay_sequence: Weapon King only, the owned roof gun if this zone stocks it.
    if (weapon_king()) {
        const int lvl = w_.inv.level[0];
        slot_ = lvl >= 1 && stock_.weapon_at(0, lvl - 1) ? lvl - 1 : 0;
    }
}

bool Shop::stocked(int cat, int slot) const {
    return weapon_king() ? stock_.weapon_at(cat, slot) : stock_.repair_at(cat, slot);
}

int Shop::record() const { return weapon_king() ? category_ * 5 + slot_ : category_ * 3 + slot_; }

int Shop::price() const {
    const size_t i = static_cast<size_t>(std::clamp(record(), 0, weapon_king() ? 29 : 11));
    if (weapon_king()) {
        const WeaponRecord& r = eco_.weapons[i];
        if (!mode_) return r.price;
        if (category_ == 5) {  // ammo_price = rounds per $1: round up
            if (r.ammo_price == 0) return 0;
            return quantity_ / r.ammo_price + (quantity_ % r.ammo_price != 0 ? 1 : 0);
        }
        return quantity_ * r.ammo_price;
    }
    if (category_ == 0) return quantity_ * eco_.repairs[0].unit_price;  // $ per % of a general repair
    if (!mode_) return eco_.repairs[i].price;
    return quantity_ * eco_.repairs[i].unit_price;
}

bool Shop::owns_selected() const {
    return weapon_king() && w_.inv.level[static_cast<size_t>(category_)] == slot_ + 1;
}

int Shop::button_bar_frame() const {
    if (flash_ != 0) return 92;     // blank
    if (confirming_) return 87;     // YES / NO
    if (weapon_king()) {
        if (qflag_) return 91;      // ADD / BUY / BACK
        if (owns_selected()) return 89;  // CYCLE / AMMO / EXIT
    } else {
        if (category_ == 0) return 90;   // FIX % / BUY / EXIT
        if (qflag_) return 91;
        if (category_ == 3) return 89;
    }
    return 86;                      // CYCLE / BUY / EXIT
}

void Shop::press(Input k) { latch(k) = true; }

bool Shop::take(Input k) {
    const bool v = latch(k);
    latch(k) = false;
    return v;
}

void Shop::frame(bool left_held, bool right_held) {
    if (running_) {
        if (flash_ != 0) --flash_;  // (record 9 is dimmed at 0; the scene derives the palette)
        else input();
    }
    // kbd_isr: a released key's entry is cleared.
    if (!left_held) latch(Input::Left) = false;
    if (!right_held) latch(Input::Right) = false;
}

// shop_wk_select_category 0x10b60 and the repairman's inline version in
// shop_updown_keys 0x12264 / shop_rep_fkeys 0x1236c.
void Shop::select_category(int c) {
    sound(kSoundClick);
    category_ = c;
    if (weapon_king()) {
        const int lvl = w_.inv.level[static_cast<size_t>(c)];
        slot_ = lvl != 0 ? lvl - 1 : 0;  // (the stock is not checked: how owned ammo is bought)
        mode_ = false;
        quantity_ = 0;
        qflag_ = false;  // B7 fixed: the original leaves the quantity flag set
    } else {
        slot_ = 0;
        qflag_ = false;
        quantity_ = 0;
    }
}

// bay_shop_input 0x1135c.
void Shop::input() {
    if (!confirming_) {
        constexpr Input kF[6] = {Input::F1, Input::F2, Input::F3, Input::F4, Input::F5, Input::F6};
        auto fkeys = [&](int n) {  // the first latched key wins, one per frame
            for (int i = 0; i < n; ++i) {
                if (take(kF[i])) {
                    select_category(i);
                    // B8 fixed: shop_rep_fkeys leaves quantity mode on.
                    if (!weapon_king()) mode_ = false;
                    return;
                }
            }
        };
        auto updown = [&] {  // shop_updown_keys: one step per press, no wrap
            if (take(Input::Up) && category_ != 0) select_category(category_ - 1);
            if (take(Input::Down) && category_ < categories() - 1) select_category(category_ + 1);
        };
        if (weapon_king()) {
            fkeys(6);
            if (!mode_) updown();
        } else {
            if (!mode_) updown();
            fkeys(4);
        }
    }
    if (take(Input::Escape)) {
        if (!mode_ && !confirming_) running_ = false;
        else cancel();
    } else if (latch(Input::Enter) || latch(Input::Space)) {
        latch(Input::Enter) = latch(Input::Space) = false;
        select();
    }
    if (mode_) quantity_keys();
    else item_cycle_keys();
}

// Esc in ammo/quantity mode or while confirming (records 7 and 8 dimmed).
void Shop::cancel() {
    quantity_ = 0;
    confirming_ = false;
    qflag_ = false;
    mode_ = false;
}

// bay_shop_select 0x1284c.
void Shop::select() {
    if (qflag_ && !confirming_) {
        sound(kSoundClick);
        if (price() == 0) {  // nothing chosen: leave quantity mode
            qflag_ = false;
            mode_ = false;
            return;
        }
        confirming_ = true;  // shop_confirm_begin 0x12aa8 (no money check: the quantity limits ensure it)
        return;
    }
    if (!confirming_) {
        sound(kSoundClick);
        if (weapon_king()) {
            if (owns_selected()) {  // the owned weapon: buy ammo
                quantity_ = 0;
                mode_ = true;
                qflag_ = true;
                return;
            }
        } else if (category_ == 0 || category_ == 3) {  // repair %, nitro: choose a quantity
            mode_ = true;
            quantity_ = 0;
            qflag_ = true;
            return;
        }
        if (price() <= w_.money) confirming_ = true;  // else only the click
        return;
    }
    // Confirmed: pay and apply.
    w_.money -= price();
    sound(kSoundBuy);
    const size_t cat = static_cast<size_t>(category_);
    if (weapon_king()) {
        if (!mode_) {
            w_.inv.buy(eco_, category_, slot_);  // shop_buy_weapon 0x1200c
        } else {
            w_.inv.ammo[cat] += quantity_;
            quantity_ = 0;
        }
    } else {
        sound(kSoundBuy);  // the repairman's second HAHAHA (restarts the sample)
        if (category_ == 0) {
            w_.hull += 4 * quantity_;
            quantity_ = 0;
        } else if (!mode_) {  // shop_buy_repair_item 0x12060: battery or armour, full
            w_.item_type[cat] = slot_ + 1;
            w_.item_amount[cat] = eco_.repairs[static_cast<size_t>(record())].capacity;
        } else {  // nitro
            w_.item_amount[cat] += quantity_;
            quantity_ = 0;
        }
    }
    flash_ = kFlashFrames;  // record 9 lit (grey) until the flash runs out
    confirming_ = false;
    qflag_ = false;
    mode_ = false;
}

// shop_quantity_keys 0x123e8: Left/Right held, with an accelerating repeat.
void Shop::quantity_keys() {
    const bool right = latch(Input::Right), left = latch(Input::Left);
    bool acted = false;
    if (rep_countdown_ == 0) {
        const size_t cat = static_cast<size_t>(category_);
        if (right) {
            if (weapon_king()) {
                const WeaponRecord& r = eco_.weapons[static_cast<size_t>(record())];
                int step = category_ == 5 ? r.ammo_price : 1;  // category 5: rounds per $1
                int total = quantity_ + step + w_.inv.ammo[cat];
                if (total > r.max_ammo) {  // shrink the step to the magazine
                    step -= total - r.max_ammo;
                    step = std::max(step, 0);  // (port: never negative when ammo exceeds the maximum)
                    total = w_.inv.ammo[cat] + quantity_ + step;
                }
                if (total <= r.max_ammo) {
                    int p = 0;
                    if (category_ == 5) {
                        if (r.ammo_price != 0) {
                            p = (quantity_ + step) / r.ammo_price;
                            if ((quantity_ + step) % r.ammo_price != 0) ++p;
                        }
                    } else {
                        p = r.ammo_price * (quantity_ + step);
                    }
                    if (p <= w_.money) {
                        acted = true;
                        quantity_ += step;
                    }
                }
            } else {
                const RepairRecord& r = eco_.repairs[static_cast<size_t>(record())];
                int total, cap;
                if (category_ == 0) {
                    total = quantity_ + 1 + (w_.hull >> 2);
                    cap = 100;
                } else {
                    total = w_.item_amount[cat] + quantity_ + 1;
                    cap = r.capacity;
                }
                const int next = quantity_ + (total <= cap ? 1 : 0);
                if (r.unit_price * next <= w_.money) {
                    quantity_ = next;
                    if (total <= cap) acted = true;
                }
            }
        }
        if (left) {
            int step = 1;
            if (quantity_ > 0) {
                acted = true;
                if (weapon_king() && category_ == 5) step = eco_.weapons[static_cast<size_t>(25 + slot_)].ammo_price;
                quantity_ -= step;
            }
            if (quantity_ < 0) quantity_ = 0;
        }
    }
    if (!left && !right) {
        rep_delay_ = 10;
        rep_countdown_ = 0;
        rep_counter_ = 0;
        return;
    }
    if (--rep_countdown_ < 1) {
        rep_delay_ = std::max(0, rep_delay_ - 2);
        rep_countdown_ = rep_delay_;
        if (rep_delay_ < 2) {
            if (++rep_counter_ > 2) {
                rep_counter_ = 0;
                if (acted) sound(kSoundTing);
            }
        } else if (acted) {
            sound(kSoundTing);
        }
    }
}

// shop_item_cycle_keys 0x126f0: Left/Right to the previous/next stocked item.
void Shop::item_cycle_keys() {
    if (confirming_) return;
    if (take(Input::Left)) {
        for (int s = slot_ - 1; s >= 0; --s)
            if (stocked(category_, s)) {
                sound(kSoundClick);
                slot_ = s;
                break;
            }
    }
    if (take(Input::Right)) {
        for (int s = slot_ + 1; s <= 4; ++s)
            if (stocked(category_, s)) {
                sound(kSoundClick);
                slot_ = s;
                break;
            }
    }
}

}  // namespace q
