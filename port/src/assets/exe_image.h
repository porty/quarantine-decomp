#pragma once
// Read-only view of SKIPIT.EXE's LE objects (DOS/4GW linear executable), for
// the few UI strings the game keeps only in the executable: ticker messages,
// map labels, the exit terminal's prompts and the zone passwords. They are
// read from the user's own copy at run time by linear address (data object 3
// is loaded at 0x80000; notes/text_audio.md "UI strings"). No fixups are
// needed for strings.

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace q {

class ExeImage {
public:
    // nullopt if the file is not an LE executable with the expected layout.
    static std::optional<ExeImage> parse(std::span<const uint8_t> exe);

    // The NUL-terminated string at a linear address ("" if unmapped).
    std::string cstr(uint32_t linear, size_t max_len = 256) const;
    // One byte at a linear address (0 if unmapped).
    uint8_t byte(uint32_t linear) const;

private:
    struct Object {
        uint32_t base = 0, size = 0;
        std::vector<uint8_t> mem;
    };
    std::vector<Object> objects_;
};

}  // namespace q
