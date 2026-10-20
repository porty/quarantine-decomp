#include "assets/game_data.h"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <stdexcept>

namespace q {

std::string to_lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

GameData::GameData(std::filesystem::path dir) : dir_(std::move(dir)) {
    if (!std::filesystem::is_directory(dir_))
        throw std::runtime_error("game data directory not found: " + dir_.string());
    for (const auto& entry : std::filesystem::directory_iterator(dir_)) {
        if (!entry.is_regular_file()) continue;
        std::string name = entry.path().filename().string();
        by_lower_[to_lower(name)] = name;
    }
}

std::optional<std::filesystem::path> GameData::resolve(const std::string& name) const {
    auto it = by_lower_.find(to_lower(name));
    if (it == by_lower_.end()) return std::nullopt;
    return dir_ / it->second;
}

bool GameData::exists(const std::string& name) const { return resolve(name).has_value(); }

std::vector<uint8_t> GameData::read(const std::string& name) const {
    auto path = resolve(name);
    if (!path) throw std::runtime_error("missing game file: " + name);
    std::ifstream f(*path, std::ios::binary);
    if (!f) throw std::runtime_error("cannot open " + path->string());
    return {std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>()};
}

std::vector<std::string> GameData::list(const std::string& extension) const {
    std::string ext = to_lower(extension);
    std::vector<std::string> out;
    for (const auto& [lower, real] : by_lower_) {
        if (lower.size() >= ext.size() && lower.compare(lower.size() - ext.size(), ext.size(), ext) == 0)
            out.push_back(real);
    }
    return out;  // std::map iteration is already sorted by lowercase name
}

}  // namespace q
