#include "core/config.h"

#include <algorithm>
#include <cctype>

namespace q {
namespace {

std::string_view trim(std::string_view s) {
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.remove_prefix(1);
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.remove_suffix(1);
    return s;
}

std::string lower(std::string_view s) {
    std::string r(s);
    for (char& c : r) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return r;
}

bool parse_bool(std::string_view v, bool& out) {
    const std::string l = lower(v);
    if (l == "1" || l == "true" || l == "yes" || l == "on") { out = true; return true; }
    if (l == "0" || l == "false" || l == "no" || l == "off") { out = false; return true; }
    return false;
}

}  // namespace

std::string Config::key_name(std::string_view action) const {
    for (auto it = keys.rbegin(); it != keys.rend(); ++it)
        if (it->first == action) return it->second;
    for (const DriveAction& a : kDriveActions)
        if (action == a.name) return a.default_key;
    return {};
}

Config parse_config(std::string_view text) {
    Config c;
    std::string section;
    int line_no = 0;
    while (!text.empty()) {
        const size_t nl = text.find('\n');
        std::string_view line = text.substr(0, nl);
        text = nl == std::string_view::npos ? std::string_view{} : text.substr(nl + 1);
        ++line_no;
        if (const size_t cpos = line.find_first_of(";#"); cpos != std::string_view::npos) line = line.substr(0, cpos);
        line = trim(line);
        if (line.empty()) continue;
        auto warn = [&](const std::string& what) { c.warnings.push_back("line " + std::to_string(line_no) + ": " + what); };
        if (line.front() == '[') {
            if (line.back() != ']') { warn("bad section header"); continue; }
            section = lower(trim(line.substr(1, line.size() - 2)));
            continue;
        }
        const size_t eq = line.find('=');
        if (eq == std::string_view::npos) { warn("expected key = value"); continue; }
        const std::string key = lower(trim(line.substr(0, eq)));
        const std::string_view value = trim(line.substr(eq + 1));
        bool ok = true;
        if (section == "video") {
            if (key == "fullscreen") ok = parse_bool(value, c.fullscreen);
            else if (key == "aspect") {
                if (value == "4:3") c.square_pixels = false;
                else if (value == "1:1") c.square_pixels = true;
                else ok = false;
            } else if (key == "scale") {
                int n = 0;
                ok = !value.empty() && std::all_of(value.begin(), value.end(), [](char ch) { return ch >= '0' && ch <= '9'; });
                if (ok) {
                    for (char ch : value) n = std::min(100, n * 10 + (ch - '0'));
                    ok = n >= 1 && n <= 16;
                    if (ok) c.scale = n;
                }
            } else {
                warn("unknown key " + key);
                continue;
            }
        } else if (section == "keys") {
            const bool known = std::any_of(kDriveActions.begin(), kDriveActions.end(),
                                           [&](const DriveAction& a) { return key == a.name; });
            if (!known) { warn("unknown action " + key); continue; }
            ok = !value.empty();
            if (ok) c.keys.emplace_back(key, std::string(value));
        } else if (section == "game") {
            if (key == "skip_intro") ok = parse_bool(value, c.skip_intro);
            else if (key == "save_dir") c.save_dir = std::string(value);
            else if (key == "map_base") {
                const std::string v = lower(value);
                const bool hex = v.size() > 2 && v[0] == '0' && v[1] == 'x';
                const std::string digits = hex ? v.substr(2) : v;
                uint64_t n = 0;
                ok = !digits.empty() && digits.size() <= (hex ? 8u : 10u);
                for (char ch : digits) {
                    int d = ch >= '0' && ch <= '9' ? ch - '0' : hex && ch >= 'a' && ch <= 'f' ? ch - 'a' + 10 : -1;
                    if (d < 0) { ok = false; break; }
                    n = n * (hex ? 16 : 10) + static_cast<uint64_t>(d);
                }
                ok = ok && n <= 0xffffffffu && (n & 1) == 0;  // a u16 grid: B is even
                if (ok) c.map_base = static_cast<uint32_t>(n);
            } else { warn("unknown key " + key); continue; }
        } else {
            warn("unknown section " + section);
            continue;
        }
        if (!ok) warn("bad value for " + key);
    }
    return c;
}

}  // namespace q
