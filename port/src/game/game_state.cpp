#include "game/game_state.h"

namespace q {

void Ticker::set_number(int i, int v) {
    if (i < 0 || i >= static_cast<int>(text.size())) return;
    std::string& s = text[static_cast<size_t>(i)];
    if (s.size() < 17) s.resize(17, ' ');
    s[14] = static_cast<char>('[' + v / 100);
    s[15] = static_cast<char>('[' + (v % 100) / 10);
    s[16] = static_cast<char>('[' + v % 10);
}

std::string Ticker::frame(bool paused) {
    if (id <= 0 || id >= static_cast<int>(text.size())) return {};
    const std::string& s = text[static_cast<size_t>(id)];
    const size_t start = pos > 18 ? static_cast<size_t>(pos - 18) : 0;
    if (start >= s.size()) {  // scrolled out: blank once and stop
        pos = 0;
        ++count;
        if (count > 0) {
            id = 0;
            return std::string(19, ' ');
        }
    }
    std::string cells;
    const int lead = pos < 18 ? 18 - pos : 0;
    cells.assign(static_cast<size_t>(lead), ' ');
    size_t k = start;
    while (cells.size() < 19) cells.push_back(k < s.size() ? s[k++] : ' ');
    if (!paused) {
        if (id == 10 || id == 11 || id == 13) {  // these park left-aligned
            if (pos < 18) ++pos;
        } else {
            ++pos;
        }
    }
    return cells;
}

}  // namespace q
