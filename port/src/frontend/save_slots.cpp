#include "frontend/save_slots.h"

#include <fstream>
#include <system_error>

#include "assets/game_data.h"
#include "game/save_game.h"

namespace q {
namespace {

std::string slot_name(int slot) { return "SAVE" + std::to_string(slot) + ".GAM"; }

bool write_file(const std::filesystem::path& path, std::span<const uint8_t> bytes) {
    std::ofstream f(path, std::ios::binary | std::ios::trunc);
    if (!f) return false;
    f.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    f.close();
    return static_cast<bool>(f);
}

}  // namespace

std::optional<std::filesystem::path> SaveSlots::find(int slot) const {
    if (dir_.empty() || slot < 0 || slot >= save::kSlots) return std::nullopt;
    std::error_code ec;
    const std::string want = to_lower(slot_name(slot));
    std::optional<std::filesystem::path> best;
    std::filesystem::file_time_type best_time{};
    for (std::filesystem::directory_iterator it(dir_, ec), end; !ec && it != end; it.increment(ec)) {
        if (!it->is_regular_file(ec) || to_lower(it->path().filename().string()) != want) continue;
        const auto t = it->last_write_time(ec);
        if (!best || t > best_time) {
            best = it->path();
            best_time = t;
        }
    }
    return best;
}

std::optional<std::vector<uint8_t>> SaveSlots::read(int slot) const {
    const auto path = find(slot);
    if (!path) return std::nullopt;
    std::ifstream f(*path, std::ios::binary);
    if (!f) return std::nullopt;
    return std::vector<uint8_t>((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
}

bool SaveSlots::write(int slot, std::span<const uint8_t> bytes, std::string* error) {
    auto fail = [&](const std::string& what) {
        if (error) *error = what;
        return false;
    };
    if (dir_.empty()) return fail("no save directory");
    if (slot < 0 || slot >= save::kSlots) return fail("bad slot");
    std::error_code ec;
    std::filesystem::create_directories(dir_, ec);
    const std::filesystem::path target = find(slot).value_or(dir_ / slot_name(slot));
    std::filesystem::path tmp = target;
    tmp += ".tmp";
    if (!write_file(tmp, bytes)) return fail("cannot write " + tmp.string());
    std::filesystem::rename(tmp, target, ec);
    if (ec) {
        std::filesystem::remove(tmp, ec);
        return fail("cannot replace " + target.string());
    }
    const auto placeholder = save::empty_slot_file();
    for (int s = 0; s < save::kSlots; ++s)
        if (s != slot && !find(s)) write_file(dir_ / slot_name(s), placeholder);
    if (on_written) on_written();
    return true;
}

}  // namespace q
