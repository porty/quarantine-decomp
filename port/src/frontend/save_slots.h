#pragma once
// The five save slot files SAVE0..4.GAM in one directory (save_format_spec
// §5.3). By default that is the port's preference directory; quarantine.ini
// `save_dir` can point it at the original's game directory so both programs
// share their saves. The original builds "save%d.gam" in lower case and DOS
// ignores case: reading matches the name case-insensitively (the newest file
// if several match); writing reuses an existing file's name, else SAVE%d.GAM,
// through a temporary file and a rename. Every slot without a file gets the
// 16-byte "NO GAME SAVED" placeholder, because the original opens all five
// files unchecked and crashes on a missing one (frontend_spec B3).
//
// File access only; the format is game/save_game.h.

#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace q {

class SaveSlots {
public:
    SaveSlots() = default;  // no directory: every slot is missing and saving fails
    explicit SaveSlots(std::filesystem::path dir) : dir_(std::move(dir)) {}

    const std::filesystem::path& dir() const { return dir_; }
    // The slot's file, matched case-insensitively.
    std::optional<std::filesystem::path> find(int slot) const;
    // The slot file's bytes; nullopt if there is none or it cannot be read.
    std::optional<std::vector<uint8_t>> read(int slot) const;
    // Writes the slot (creating the directory) and the placeholders of the
    // other slots that have no file. False with a message on failure.
    bool write(int slot, std::span<const uint8_t> bytes, std::string* error = nullptr);

    // Called after a successful write (the web build syncs IDBFS here).
    std::function<void()> on_written;

private:
    std::filesystem::path dir_;
};

}  // namespace q
