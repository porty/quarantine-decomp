#include "viewer/bay_scene.h"

#include <algorithm>

#include "assets/img.h"
#include "audio/sound_bank.h"

namespace q {
namespace {

constexpr int kSoundDoor = 0x11;  // BAYARM.VOC
constexpr int kDimColour = 0x74;  // shop_*_highlight_off: (10,10,10)

// Small numeric tables of SKIPIT.EXE (frontend_spec §5.3, §7.4); a test
// checks them against the player's executable.
// INAMES frames of the Weapon King list: name (0x83eb8) and unit label
// (0x83f00), index cat*6 + owned level.
constexpr int kWkName[36] = {16, 13, 47, 14, 15, 99, 20, 17, 18, 19, 48, 99, 24, 21, 53, 22, 23, 99,
                             28, 25, 26, 27, 49, 99, 31, 30, 29, 99, 99, 99, 31, 50, 51, 52, 99, 99};
constexpr int kWkUnit[36] = {0, 33, 33, 33, 33, 99, 0, 35, 36, 37, 36, 99, 0, 38, 38, 38, 38, 99,
                             0, 39, 39, 39, 39, 99, 0, 40, 41, 99, 99, 99, 0, 46, 46, 46, 46, 99};
// Item icons 0x83f48 {item frame, ammo frame, bank} per cat*5 + slot; bank
// 0..3 = the icon_ banks, -1 = no item.
struct WkIcon { int item, ammo, bank; };
constexpr WkIcon kWkIcon[30] = {
    {0, 1, 0},  {6, 7, 0},   {2, 3, 0},   {4, 5, 0},   {99, 99, -1},
    {8, 9, 0},  {10, 11, 0}, {12, 13, 0}, {4, 5, 2},   {99, 99, -1},
    {0, 1, 1},  {6, 7, 1},   {2, 3, 1},   {4, 5, 1},   {99, 99, -1},
    {8, 9, 1},  {10, 11, 1}, {12, 13, 1}, {0, 1, 3},   {99, 99, -1},
    {2, 3, 2},  {0, 1, 2},   {99, 99, -1}, {99, 99, -1}, {99, 99, -1},
    {6, 7, 2},  {8, 9, 2},   {10, 11, 2}, {12, 13, 2}, {99, 99, -1},
};
// Repairman: INAMES battery names by type (0x84048), armour names (0x84058),
// RICONS item icons (0x84078) and quantity-mode icons (0x840e8) per
// cat*3 + slot, INAMES quantity units per cat*4 + slot (0x840ac).
constexpr int kRepBatteryName[4] = {20, 1, 2, 3};
constexpr int kRepArmourName[4] = {4, 8, 9, 10};
constexpr int kRepIcon[12] = {7, 7, 7, 0, 1, 2, 3, 4, 5, 6, 6, 6};
constexpr int kRepQtyIcon[12] = {7, 7, 7, 0, 0, 11, 0, 0, 0, 6, 0, 0};
constexpr int kRepUnit[16] = {0, 0, 0, 0, 40, 40, 40, 0, 38, 38, 38, 0, 35, 35, 35, 7};
// Text styles per category (0x89e6c, 0x89e7c) and style -> {half, BFONT bank} (0x89e50).
constexpr int kWkStyle[6] = {1, 3, 4, 5, 6, 2};
constexpr int kRepStyle[4] = {0, 3, 4, 1};
constexpr int kStyleFont[8][2] = {{0, 0}, {1, 0}, {0, 1}, {1, 1}, {0, 2}, {1, 2}, {0, 3}, {1, 3}};
// Highlight records {source colour, destination entries} (0x83df0, 0x83e60).
constexpr int kWkHighlight[13][4] = {
    {0xc0, 0xf0, 0xf7, 0xfd}, {0xd0, 0xf1, 0xf8, 0xfd}, {0xe8, 0xf2, 0xf9, 0xfd}, {0x01, 0xf3, 0xfa, 0xfd},
    {0x80, 0xf4, 0xfb, 0xfd}, {0x90, 0xf5, 0xfc, 0xfd}, {0x4b, 0xf6, 0xf7, 0xfd}, {0x4b, 0xfe, 0xfe, 0xfe},
    {0x4b, 0xff, 0xff, 0xff}, {0x4b, 0xdf, 0xdf, 0xdf}, {0x4b, 0xde, 0xde, 0xde}, {0x4b, 0xdd, 0xdd, 0xdd},
    {0x4b, 0xdc, 0xdc, 0xdc}};
constexpr int kRepHighlight[10][4] = {
    {0x4b, 0xf0, 0xfd, 0xfd}, {0xd0, 0xf1, 0xfd, 0xfd}, {0xe8, 0xf2, 0xfd, 0xfd}, {0xc0, 0xf3, 0xfd, 0xfd},
    {0x4b, 0xfe, 0xfe, 0xfe}, {0x4b, 0xff, 0xff, 0xff}, {0x4b, 0xdf, 0xdf, 0xdf}, {0x4b, 0xde, 0xde, 0xde},
    {0x4b, 0xdd, 0xdd, 0xdd}, {0x4b, 0xdc, 0xdc, 0xdc}};

void copy_entry(Palette& p, int src, int dst) {
    for (int c = 0; c < 3; ++c) p.vga[static_cast<size_t>(3 * dst + c)] = p.vga[static_cast<size_t>(3 * src + c)];
}

SpriteBank load_bank(const GameData& data, const std::string& name) {
    if (!data.exists(name)) return {};
    return decode_spr(data.read(name), PixelOrder::Planar);  // spr_load_raw_into: all planar
}

}  // namespace

// ---------------------------------------------------------------------------
// ShopPainter

ShopPainter::ShopPainter(const GameData& data, const UiText& ui, bool weapon_king) : ui_(ui), wk_(weapon_king) {
    const char* image = weapon_king ? "weapking.img" : "repairma.img";
    if (data.exists(image)) {
        ImgFile img = decode_img(data.read(image));
        canvas_ = img.pixels;
        base_ = img.palette;
    }
    for (int c = 0; c < 3; ++c) base_.vga[static_cast<size_t>(c)] = 0;  // dac_black_entry(0)
    icon_[0] = load_bank(data, "cwicon1.spr");
    icon_[1] = load_bank(data, "cwicon2.spr");
    icon_[2] = load_bank(data, weapon_king ? "cwicon3.spr" : "ricons.spr");
    icon_[3] = load_bank(data, "cwicon4.spr");
    inames_ = load_bank(data, "inames.spr");
    for (int i = 0; i < 4; ++i) bfont_[static_cast<size_t>(i)] = load_bank(data, "bfont" + std::to_string(i + 1) + ".spr");
}

const Indexed8* ShopPainter::frame(const SpriteBank& bank, int i) const {
    if (i < 0 || static_cast<size_t>(i) >= bank.frames.size()) return nullptr;
    return &bank.frames[static_cast<size_t>(i)];
}

// mx_blit: opaque.
void ShopPainter::put(const SpriteBank& bank, int f, int x, int y) {
    if (const Indexed8* g = frame(bank, f)) blit(canvas_, *g, x, y, false);
}

void ShopPainter::digits(const SpriteBank& bank, int base, int value, std::initializer_list<int> xs, int y, bool mod_first) {
    int div = 1;
    for (size_t i = 1; i < xs.size(); ++i) div *= 10;
    bool first = true;
    for (int x : xs) {
        int v = value / div;
        if (!first || mod_first) v %= 10;
        put(bank, base + v, x, y);
        first = false;
        div /= 10;
    }
}

// bfont_draw_text 0x3d584: '#' starts a new line 7 rows down; every other
// character is frame half*59 + (ch - 0x20) of the style's BFONT, 4 px apart.
void ShopPainter::text(const std::string& s, int x, int y, int style) {
    const int half = kStyleFont[style & 7][0];
    const SpriteBank& bank = bfont_[static_cast<size_t>(kStyleFont[style & 7][1])];
    const int x0 = x;
    for (char ch : s) {
        if (ch == '#') {
            y += 7;
            x = x0;
            continue;
        }
        put(bank, half * 59 + static_cast<unsigned char>(ch) - 0x20, x, y);
        x += 4;
    }
}

// shop_draw_count 0x3d7e4: 3 digits at x 69, 73, 77 in the row's font.
void ShopPainter::draw_count(const Shop&, int row, int value, int style) {
    const int half = kStyleFont[style & 7][0];
    const SpriteBank& bank = bfont_[static_cast<size_t>(kStyleFont[style & 7][1])];
    digits(bank, half * 59 + 16, value, {69, 73, 77}, row * 10 + 52);
}

// shop_wk_draw_item 0x11548: icon, price, description; in ammo mode the
// ammo icon and text, the unit label and the quantity.
void ShopPainter::draw_wk_item(const Shop& shop) {
    const int c = shop.category(), i = shop.record();
    const WkIcon& ic = kWkIcon[std::clamp(i, 0, 29)];
    const bool ammo = shop.quantity_mode();
    if (ic.bank >= 0) put(icon_[static_cast<size_t>(ic.bank)], ammo ? ic.ammo : ic.item, 31, 131);
    digits(bfont_[3], 59, shop.price(), {84, 90, 96, 102, 108}, 170);  // (drawn by shop_compute_price)
    text(ui_.shop_blank, 131, 132, kWkStyle[c]);
    text(ammo ? ui_.wk_ammo_desc[static_cast<size_t>(i)] : ui_.wk_desc[static_cast<size_t>(i)], 131, 132, kWkStyle[c]);
    if (ammo) {
        put(inames_, kWkUnit[c * 6 + shop.slot() + 1], 43, 172);
        digits(bfont_[3], 59, shop.quantity(), {28, 34, 40}, 170);  // shop_draw_quantity 0x3d720
    }
}

// shop_wk_draw_list 0x11450: the six categories with the owned weapon and its ammo.
void ShopPainter::draw_wk_list(const Shop& shop) {
    const Inventory& inv = shop.wallet().inv;
    for (int c = 0; c < 6; ++c) {
        const int lvl = std::clamp(inv.level[static_cast<size_t>(c)], 0, 5);
        const int y = 52 + 10 * c;
        put(inames_, kWkName[c * 6 + lvl], 22, y);
        if (lvl == 0) {
            put(inames_, 42, 78, y);
        } else {
            put(inames_, kWkUnit[c * 6 + lvl], 78, y);
            draw_count(shop, c, inv.ammo[static_cast<size_t>(c)], kWkStyle[c]);
        }
    }
}

// shop_rep_draw_item 0x11e90.
void ShopPainter::draw_rep_item(const Shop& shop) {
    const int c = shop.category(), i = std::clamp(shop.record(), 0, 11);
    const bool qty = shop.quantity_mode();
    put(icon_[2], qty ? kRepQtyIcon[i] : kRepIcon[i], 31, 131);
    digits(bfont_[3], 59, shop.price(), {84, 90, 96, 102, 108}, 170);
    text(ui_.shop_blank, 131, 132, kRepStyle[c]);
    text(qty ? ui_.rep_qty_desc[static_cast<size_t>(i)] : ui_.rep_desc[static_cast<size_t>(i)], 131, 132, kRepStyle[c]);
    if (qty) {
        if (c == 0) put(bfont_[3], 69, 46, 170);  // '%'
        else put(inames_, kRepUnit[std::clamp(c * 4 + shop.slot(), 0, 15)], 43, 172);
        digits(bfont_[3], 59, shop.quantity(), {28, 34, 40}, 170);
    }
}

// shop_rep_draw_list 0x11d38: battery, armour and nitro rows.
void ShopPainter::draw_rep_list(const Shop& shop) {
    const ShopWallet& w = shop.wallet();
    const int bt = w.item_type[1], at = w.item_type[2];
    if (bt == 0) {
        put(inames_, 0, 22, 72);
        put(inames_, 43, 68, 72);
    } else {
        put(inames_, kRepBatteryName[bt & 3], 22, 72);
        put(inames_, 12, 68, 72);
        draw_count(shop, 2, w.item_amount[1], kRepStyle[1]);
    }
    if (at == 0) {
        put(inames_, 4, 22, 82);
    } else {
        put(inames_, kRepArmourName[at & 3], 22, 82);
        put(inames_, 44, 68, 82);
        draw_count(shop, 3, w.item_amount[2], kRepStyle[2]);
    }
    put(inames_, 5, 22, 92);
    put(inames_, 7, 68, 92);
    draw_count(shop, 4, w.item_amount[3], kRepStyle[3]);
}

// bay_shop_draw 0x118a4: the money, the condition readout and its bar (with
// the pending repair in repair category 0).
void ShopPainter::draw_status(const Shop& shop) {
    const ShopWallet& w = shop.wallet();
    const SpriteBank& f4 = bfont_[3];
    digits(f4, 59, w.money, {174, 180, 186, 192, 198}, 90);
    const bool repairing = !wk_ && shop.category() == 0;
    const int q = shop.quantity();
    const int cond = w.hull >> 2;
    digits(bfont_[0], 16, repairing ? cond + q : cond, {221, 225, 229}, 78, true);  // "DAMAGE" shows the condition
    for (int i = 0; i < 13; ++i) put(f4, 70, 164 + 4 * i, 78);
    const int full = cond / 8, part = (cond % 8) / 2;
    for (int i = 0; i < full; ++i) put(f4, 74, 164 + 4 * i, 78);
    if (part != 0) put(f4, 70 + part, 164 + 4 * full, 78);
    if (!repairing || q < 2) return;
    // The pending repair: first top up a partial cell with a mixed frame.
    int rest = q, cell = full;
    if (part != 0) {
        const int qf = q / 8, qq = (q % 8) / 2;
        int mixed;
        if (part == 1) {
            if (qf == 0 && qq == 1) { mixed = 80; rest -= 2; }
            else if (qf == 0 && qq == 2) { mixed = 81; rest -= 4; }
            else { mixed = 82; rest -= 6; }
        } else if (part == 2) {
            if (qf == 0 && qq == 1) { mixed = 83; rest -= 2; }
            else { mixed = 84; rest -= 4; }
        } else {
            mixed = 85;
            rest -= 2;
        }
        put(f4, mixed, 164 + 4 * cell, 78);
        ++cell;
    }
    const int rf = rest / 8, rq = (rest % 8) / 2;
    for (int i = 0; i < rf; ++i) put(f4, 79, 164 + 4 * (cell + i), 78);
    if (rq != 0) put(f4, 75 + rq, 164 + 4 * (cell + rf), 78);
}

void ShopPainter::draw(const Shop& shop) {
    put(bfont_[3], 88, 16, 127);  // the panel clear
    if (wk_) {
        draw_wk_item(shop);
        draw_wk_list(shop);
    } else {
        draw_rep_list(shop);
        draw_rep_item(shop);
    }
    draw_status(shop);
    put(bfont_[3], shop.button_bar_frame(), 135, 113);  // shop_draw_button_bar 0x12154
}

// The highlights (§5.3): every record of the shop's table dimmed to colour
// 0x74 on entry, the category lit, record 7 while confirming (entry fe, in
// no picture) and record 9 (the frame round the car picture) during the
// purchase flash. Records 7..9 come from the Weapon King table in both shops.
Palette ShopPainter::palette(const Shop& shop) const {
    Palette p = base_;
    const int c = shop.category();
    if (wk_) {
        for (const auto& r : kWkHighlight)
            for (int d = 1; d < 4; ++d) copy_entry(p, kDimColour, r[d]);
        for (int d = 1; d < 4; ++d) copy_entry(p, kWkHighlight[c][0], kWkHighlight[c][d]);
    } else {
        for (const auto& r : kRepHighlight)
            for (int d = 1; d < 3; ++d) copy_entry(p, kDimColour, r[d]);
        for (int d = 1; d < 3; ++d) copy_entry(p, kRepHighlight[c][0], kRepHighlight[c][d]);
    }
    if (shop.confirming())
        for (int d = 1; d < 4; ++d) copy_entry(p, kWkHighlight[7][0], kWkHighlight[7][d]);
    if (shop.flash() > 0)
        for (int d = 1; d < 4; ++d) copy_entry(p, kWkHighlight[9][0], kWkHighlight[9][d]);
    return p;
}

// ---------------------------------------------------------------------------
// BayScene

// The shop loop: one bay_shop_frame per retrace; the DAC follows the
// highlights (the DAC-write flag 0x8e76a is set).
class ShopTask : public SequenceTask {
public:
    explicit ShopTask(BayScene& bay) : bay_(bay) {}
    void begin(Sequence&) override { bay_.shop_open_ = true; }
    bool retrace(Sequence& seq) override {
        Shop& shop = *bay_.shop_;
        shop.frame(bay_.left_held_, bay_.right_held_);
        if (seq.sound_bank())
            for (int id : shop.take_sounds()) seq.sound_bank()->play(id);
        else
            shop.take_sounds();
        bay_.painter_->draw(shop);
        seq.screen() = bay_.painter_->canvas();
        seq.palette() = seq.dac() = bay_.painter_->palette(shop);
        return shop.running();
    }
    void end(Sequence&) override { bay_.shop_open_ = false; }

private:
    BayScene& bay_;
};

BayScene::BayScene(const GameData& data, const UiText& ui, const Economy& eco, int type, int zone, const ShopWallet& wallet,
                   const Indexed8& drive_screen, const Palette& game_palette, SoundBank* sound)
    : ui_(ui), eco_(eco), type_(type), zone_(zone), entry_wallet_(wallet), seq_(data, sound) {
    attach_sound(sound);
    seq_.screen() = drive_screen;
    seq_.palette() = seq_.dac() = game_palette;
    const bool wk = type == 3;
    // Door in (bay_sequence 0x10df4).
    seq_.fade_out().image("bays0001.img").fade_in().sound(kSoundDoor).kpg("bays.kpg");
    if (type == 2) {  // overview_map_screen(1), no closing door
        seq_.finish(static_cast<int>(Result::Map));
        return;
    }
    const GameData* d = &data;
    seq_.call([this, d, wk](Sequence&) {
        bay_entry_recharge(entry_wallet_, eco_);  // the free battery recharge
        painter_ = std::make_unique<ShopPainter>(*d, ui_, wk);
        ShopStock stock = d->exists("bstock.enc") ? parse_bstock(d->read("bstock.enc"), zone_) : ShopStock{};
        shop_ = std::make_unique<Shop>(wk ? Shop::Kind::WeaponKing : Shop::Kind::Repair, eco_, stock, entry_wallet_);
    });
    seq_.fade_out();
    seq_.call([this](Sequence& seq) {  // bay_*_screen, bay_shop_draw, the button bar
        painter_->draw(*shop_);
        seq.screen() = painter_->canvas();
        seq.palette() = painter_->palette(*shop_);
    });
    seq_.fade_in();
    seq_.task(std::make_unique<ShopTask>(*this));
    // Door out.
    seq_.fade_out().image("bays0033.img").fade_in().sound(kSoundDoor).kpg("bayr.kpg").fade_out();
    seq_.finish(static_cast<int>(Result::Done));
}

BayScene::~BayScene() = default;

BayScene::Result BayScene::result() const {
    return seq_.done() ? static_cast<Result>(seq_.result()) : Result::Running;
}

const ShopWallet& BayScene::wallet() const { return shop_ ? shop_->wallet() : entry_wallet_; }

void BayScene::key_down(Key key) {
    if (!shop_open_ || !shop_) return;  // the door animations ignore keys
    using I = Shop::Input;
    switch (key) {
        case Key::F1: shop_->press(I::F1); break;
        case Key::F2: shop_->press(I::F2); break;
        case Key::F3: shop_->press(I::F3); break;
        case Key::F4: shop_->press(I::F4); break;
        case Key::F5: shop_->press(I::F5); break;
        case Key::F6: shop_->press(I::F6); break;
        case Key::Up: shop_->press(I::Up); break;
        case Key::Down: shop_->press(I::Down); break;
        case Key::Left: shop_->press(I::Left); break;
        case Key::Right: shop_->press(I::Right); break;
        case Key::Enter: shop_->press(I::Enter); break;
        case Key::Space: shop_->press(I::Space); break;
        case Key::Escape: shop_->press(I::Escape); break;
        default: break;
    }
}

void BayScene::update(const KeyState& keys, double dt) {
    left_held_ = keys.held(Key::Left);
    right_held_ = keys.held(Key::Right);
    seq_.update(dt);
}

void BayScene::retrace(bool left_held, bool right_held) {
    left_held_ = left_held;
    right_held_ = right_held;
    seq_.update(1.0 / RetraceClock::kRetraceHz);
}

void BayScene::render(Indexed8& screen, Palette& palette) { seq_.render(screen, palette); }

}  // namespace q
