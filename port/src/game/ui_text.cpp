#include "game/ui_text.h"

#include <optional>

#include "assets/exe_image.h"

namespace q {
namespace {

constexpr uint32_t kDataBase = 0x80000;  // object 3; pointers in the file are offsets into it

}  // namespace

UiText UiText::load(const GameData& data) {
    UiText t;
    for (size_t i = 0; i < t.ticker.size(); ++i) t.ticker[i] = i ? "MSG " + std::to_string(i) + "         ..." : "";
    if (!data.exists("skipit.exe")) return t;
    std::optional<ExeImage> exe = ExeImage::parse(data.read("skipit.exe"));
    if (!exe) return t;
    // Recognise the build by the first HUD label, which the port already uses.
    if (exe->cstr(0x828e8) != "FOR HIRE") return t;
    t.from_exe = true;
    auto ptr = [&](uint32_t table, size_t i) {
        uint32_t v = 0;
        for (int b = 3; b >= 0; --b) v = (v << 8) | exe->byte(table + static_cast<uint32_t>(4 * i + static_cast<size_t>(b)));
        return v + kDataBase;
    };
    auto str = [&](uint32_t a) { return exe->cstr(a); };
    for (size_t i = 0; i < t.ticker.size(); ++i) t.ticker[i] = str(ptr(0x87164, i));
    t.ticker[0].clear();
    for (size_t i = 0; i < t.password.size(); ++i) t.password[i] = str(ptr(0x8413c, i));
    for (size_t i = 1; i < t.place.size(); ++i) t.place[i] = str(ptr(0x8c7b4, i));
    for (size_t i = 0; i < t.district.size(); ++i) t.district[i] = str(ptr(0x8c7dc, i));
    const uint32_t kWelcome[5] = {0x82c5c, 0x82c70, 0x82c84, 0x82c98, 0x82cb0};
    for (size_t i = 0; i < 5; ++i) t.welcome[i] = str(kWelcome[i]);
    t.press_key = str(0x82c24);
    t.game_over = str(0x82c40);
    t.welcome_game = str(ptr(0x89e28, 0));
    t.press_start = str(ptr(0x89e28, 1));
    t.paused = str(ptr(0x89e28, 9));
    t.prologue = exe->cstr(0x8b540, 4096);
    t.epilogue = exe->cstr(0x8bd35, 4096);
    t.term_welcome = str(0x81604);
    t.term_prompt = str(0x81630);
    t.term_aborted = str(0x8165c);
    t.term_tunnel = str(0x81688);
    t.term_fail = {str(0x816b4), str(0x816e0), str(0x8170c)};
    t.term_external = str(0x81738);
    t.map_target = str(0x836d0);
    t.map_group = str(0x836e0);
    t.map_human = str(0x836f0);
    t.map_dropoff = str(0x83708);
    t.map_target_dest = str(0x83718);
    t.map_current = str(0x83734);
    t.map_km_fmt = str(0x83748);
    t.map_parcel = str(0x83754);
    t.map_rel_fmt = str(0x83768);
    t.map_time_fmt = str(0x83784);
    t.map_time0_fmt = str(0x8378c);
    t.map_cash_fmt = str(0x83730);
    t.yes_hi = str(0x836bc);
    t.yes_lo = str(0x836c0);
    t.no_hi = str(0x836c4);
    t.no_lo = str(0x836c8);
    for (size_t i = 0; i < 30; ++i) {
        t.wk_desc[i] = str(ptr(0x83ca4, i));
        t.wk_ammo_desc[i] = str(ptr(0x83d1c, i));
    }
    for (size_t i = 0; i < 12; ++i) {
        t.rep_desc[i] = str(ptr(0x83d94, i));
        t.rep_qty_desc[i] = str(ptr(0x83dc4, i));  // [11] is not a pointer (it reads into the next table): ""
    }
    t.shop_blank = str(0x800d4);
    for (size_t i = 0; i < t.save_prompt.size(); ++i) t.save_prompt[i] = str(ptr(0x8ae58, i));
    auto word = [&](uint32_t a) { return static_cast<int>(static_cast<int16_t>(exe->byte(a) | (exe->byte(a + 1) << 8))); };
    for (uint32_t i = 0; i < 60; ++i) {
        t.savefont_adv[i] = word(0x8aeb0 + 2 * i);
        t.askfont_adv[i] = word(0x8af28 + 2 * i);
    }
    return t;
}

std::string format_ints(const std::string& fmt, std::initializer_list<int> values) {
    std::string out;
    auto it = values.begin();
    for (size_t i = 0; i < fmt.size(); ++i) {
        if (fmt[i] != '%') { out.push_back(fmt[i]); continue; }
        size_t j = i + 1;
        bool zero = false;
        int width = 0;
        while (j < fmt.size() && fmt[j] == '0') { zero = true; ++j; }
        while (j < fmt.size() && fmt[j] >= '0' && fmt[j] <= '9') width = width * 10 + (fmt[j++] - '0');
        if (j < fmt.size() && fmt[j] == 'd') {
            std::string v = std::to_string(it != values.end() ? *it++ : 0);
            while (static_cast<int>(v.size()) < width) v.insert(v.begin(), zero ? '0' : ' ');
            out += v;
            i = j;
        } else if (j < fmt.size() && fmt[j] == '%') {
            out.push_back('%');
            i = j;
        } else {
            out.push_back('%');
        }
    }
    return out;
}

}  // namespace q
