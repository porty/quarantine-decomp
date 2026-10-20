#pragma once
// Access to the original game directory. DOS filenames are case-insensitive
// and the executable asks for lowercase names ("cab.img") while the files are
// uppercase ("CAB.IMG"), so lookups go through a lowercase index.

#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace q {

class GameData {
public:
    explicit GameData(std::filesystem::path dir);

    const std::filesystem::path& dir() const { return dir_; }
    bool exists(const std::string& name) const;
    std::optional<std::filesystem::path> resolve(const std::string& name) const;
    // Throws std::runtime_error if the file is missing or unreadable.
    std::vector<uint8_t> read(const std::string& name) const;
    // Actual on-disk names with the given extension (e.g. ".IMG"), sorted.
    std::vector<std::string> list(const std::string& extension) const;

private:
    std::filesystem::path dir_;
    std::map<std::string, std::string> by_lower_;  // lowercase name -> real name
};

std::string to_lower(std::string s);

}  // namespace q
