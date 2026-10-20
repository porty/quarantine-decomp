#include "assets/city.h"

#include <cctype>
#include <cmath>
#include <cstdlib>
#include <string>

#include "assets/byte_reader.h"

namespace q {
namespace {

CityFiles make_files(const char* map, const char* blk, const char* floor, const char* sky,
                     const char* wall_fmt, int nwalls, const char* objects) {
    CityFiles f{map, blk, floor, sky, {}};
    char buf[32];
    for (int i = 0; i < 15; ++i) {
        std::snprintf(buf, sizeof buf, wall_fmt, i < nwalls ? i + 1 : nwalls);
        f.sprite_sets[static_cast<size_t>(i)] = buf;
    }
    f.sprite_sets[15] = objects;
    return f;
}

}  // namespace

// Tables 0x866b0 (.map), 0x8adac (.blk), 0x86668 (floor), 0x86698 (sky),
// 0x864e8 (16 sprite sets per city).
const CityFiles& city_files(int city) {
    static const std::array<CityFiles, kNumCities> files = [] {
        std::array<CityFiles, kNumCities> f{
            make_files("city.map", "city.blk", "floor.img", "sky.img", "wall%d.spr", 15, "objects.spr"),
            make_files("kcity.map", "kcity.blk", "kfloor.img", "ksky.img", "kwall%d.spr", 15, "kobjects.spr"),
            make_files("pcity.map", "pcity.blk", "pfloor.img", "psky.img", "pwall%d.spr", 6, "pobject9.spr"),
            make_files("jcity.map", "jcity.blk", "jfloor.img", "jsky.img", "jwall%d.spr", 15, "jobjects.spr"),
            make_files("wcity.map", "wcity.blk", "wfloor.img", "wsky.img", "wwall%d.spr", 15, "wobjects.spr"),
            make_files("scity.map", "scity.blk", "sfloor.img", "sky.img", "swall%d.spr", 15, "sobjects.spr"),
        };
        // PCITY: sets 6..14 are POBJECT1..9 (objects pick their page from these).
        for (int i = 6; i < 15; ++i)
            f[2].sprite_sets[static_cast<size_t>(i)] = "pobject" + std::to_string(i - 5) + ".spr";
        return f;
    }();
    return files.at(static_cast<size_t>(city));
}

const char* city_name(int city) {
    static const char* names[kNumCities] = {"CITY", "KCITY", "PCITY", "JCITY", "WCITY", "SCITY"};
    return names[city];
}

CityMap parse_map(std::span<const uint8_t> file) {
    ByteReader r(file);
    CityMap m;
    m.width = r.u16();
    m.height = r.u16();
    m.cells.resize(static_cast<size_t>(m.width) * m.height);
    for (auto& c : m.cells) c.raw = r.u16();
    return m;
}

Style Block::wall_style(const Wall& w, int variant, int k) const {
    const auto& list = styles[static_cast<size_t>(variant)];
    size_t i = static_cast<size_t>(w.style_index + (w.per_segment_styles() ? k : 0));
    return i < list.size() ? list[i] : Style{};
}

BlockLibrary parse_blk(std::span<const uint8_t> file) {
    ByteReader r(file);
    if (r.u16() != 1) throw ParseError("BLK: unsupported version");
    int n = r.u16();
    struct Header { int floors, walls, style_field, objects; };
    std::vector<Header> hdr(static_cast<size_t>(n));
    for (auto& h : hdr) {
        h.floors = r.u16();
        h.walls = r.u16();
        h.style_field = r.u16();
        h.objects = r.u16();
    }

    BlockLibrary lib;
    lib.blocks.resize(static_cast<size_t>(n));
    for (size_t bi = 0; bi < hdr.size(); ++bi) {
        const Header& h = hdr[bi];
        Block& b = lib.blocks[bi];
        for (int i = 0; i < h.floors; ++i) {
            Floor f;
            f.tex_scale = static_cast<int8_t>(r.u8());
            f.tile = r.u8();
            f.rotation = r.u8();
            f.height = static_cast<int8_t>(r.u8());
            int nverts = r.u8();
            r.skip(1);
            if (nverts != 4) throw ParseError("BLK: floor with " + std::to_string(nverts) + " vertices");
            for (int k = 0; k < 4; ++k) {
                f.verts[static_cast<size_t>(2 * k)] = static_cast<int8_t>(r.u8());
                f.verts[static_cast<size_t>(2 * k + 1)] = static_cast<int8_t>(r.u8());
                r.skip(1);  // vertex flag (always 1)
            }
            b.floors.push_back(f);
        }
        for (int i = 0; i < h.walls; ++i) {
            Wall w;
            w.len = r.u8();
            r.skip(1);  // copy of len
            w.dx = r.s16();
            w.dy = r.s16();
            w.height = r.s16();
            w.x = r.s16();
            w.y = r.s16();
            w.z = r.s16();
            w.style_or_set = r.s16();
            w.sprite = r.s16();
            b.walls.push_back(w);
        }
        // Style index counter as in the loader: floors first, then one style
        // per wall or one per segment.
        int idx = h.floors;
        for (auto& w : b.walls) {
            w.style_index = idx;
            idx += w.per_segment_styles() ? w.len : 1;
        }
        b.styles_per_variant = h.style_field / 16;
        int per_table = h.style_field / 4;
        for (int t = 0; t < 4; ++t) {
            for (int k = 0; k < per_table; ++k) {
                Style s;
                s.set = r.u8();
                s.sprite = r.u8();
                if (t == 0) b.styles[static_cast<size_t>(k / std::max(1, b.styles_per_variant))].push_back(s);
            }
        }
        if (b.styles_per_variant && idx != b.styles_per_variant)
            throw ParseError("BLK: style count mismatch in block " + std::to_string(bi));
        for (int i = 0; i < h.objects; ++i) {
            BlockObject o;
            o.x = r.s16();
            o.y = r.s16();
            o.z = r.s16();
            o.page = r.s16();
            o.sprite = r.u8();
            r.skip(1);
            o.size = r.s16();
            b.objects.push_back(o);
        }
    }
    if (!r.eof()) throw ParseError("BLK: trailing data");
    return lib;
}

TextureFlags parse_texture_dat(std::span<const uint8_t> file) {
    TextureFlags t;
    for (size_t set = 0; set < 15; ++set) {
        for (size_t s = 0; s < 12; ++s) {
            size_t off = set * 14 + s;
            if (off >= file.size()) return t;
            int c = file[off];
            t.flags[set][s] = std::isxdigit(c) ? static_cast<uint8_t>(std::stoi(std::string(1, static_cast<char>(c)), nullptr, 16)) : 0;
        }
    }
    return t;
}

FloorFlags parse_floor_dat(std::span<const uint8_t> file) {
    FloorFlags f;
    for (size_t i = 0; i < 15 && i < file.size(); ++i)
        f.flags[i] = static_cast<uint8_t>(file[i] >= '0' ? file[i] - '0' : 0);
    return f;
}

std::vector<std::vector<uint8_t>> parse_obj_dat(std::span<const uint8_t> file) {
    std::vector<std::vector<uint8_t>> pages;
    std::string text(file.begin(), file.end());
    size_t pos = 0;
    while (pos < text.size()) {
        size_t eol = text.find('\n', pos);
        std::string line = text.substr(pos, eol == std::string::npos ? std::string::npos : eol - pos);
        pos = eol == std::string::npos ? text.size() : eol + 1;
        if (!line.empty() && (line[0] == 'O' || line[0] == 'E')) break;
        std::vector<uint8_t> page;
        for (char c : line)
            if (std::isdigit(static_cast<unsigned char>(c))) page.push_back(static_cast<uint8_t>(c - '0'));
        if (!page.empty()) pages.push_back(std::move(page));
    }
    return pages;
}

// load_anim_dat 0x35ed0: up to 30 lines; numbers are two decimal digits.
std::vector<TextureAnim> parse_anim_dat(std::span<const uint8_t> file) {
    std::vector<TextureAnim> out;
    std::string text(file.begin(), file.end());
    size_t pos = 0;
    while (pos < text.size() && out.size() < 30) {
        size_t eol = text.find('\n', pos);
        std::string line = text.substr(pos, eol == std::string::npos ? std::string::npos : eol - pos);
        pos = eol == std::string::npos ? text.size() : eol + 1;
        if (line.empty() || line[0] != 's') continue;
        TextureAnim a;
        a.delay_mask = static_cast<uint8_t>(std::atoi(line.c_str() + 1));
        for (size_t c = line.find(':'); c != std::string::npos && a.frames.size() < 10; c = line.find(':', c + 1)) {
            int set = std::atoi(line.c_str() + c + 1);
            if (set == 99) break;
            size_t comma = line.find(',', c);
            if (comma == std::string::npos) break;
            a.frames.push_back({static_cast<uint8_t>(set), static_cast<uint8_t>(std::atoi(line.c_str() + comma + 1))});
        }
        out.push_back(std::move(a));
    }
    return out;
}

DepthShade parse_data_dat(std::span<const uint8_t> file) {
    std::string text(file.begin(), file.end());
    std::vector<float> nums;
    for (size_t i = 0; i < text.size() && nums.size() < 6; ++i) {
        if (text[i] != ':') continue;
        nums.push_back(std::strtof(text.c_str() + i + 1, nullptr));
    }
    nums.resize(6, 0.0f);
    DepthShade d;
    for (size_t k = 0; k < 3; ++k) {
        d.fog_vga[k] = static_cast<uint8_t>(static_cast<int>(nums[k] * 63.0f));  // trunc(atof*63)
        d.poly_man_rgb[k] = nums[3 + k];
    }
    return d;
}

std::array<std::array<uint8_t, 128>, kNumCities> parse_block_table(std::span<const uint8_t> file) {
    std::array<std::array<uint8_t, 128>, kNumCities> t{};
    size_t n = 0;
    for (size_t i = 0; i < file.size() && file[i] != ':'; ++i) {
        if (file[i] != ',') continue;
        int v = 0;
        while (i + 1 < file.size() && std::isdigit(file[i + 1])) v = v * 10 + (file[++i] - '0');
        if (n < kNumCities * 128) t[n / 128][n % 128] = static_cast<uint8_t>(v);
        ++n;
    }
    return t;
}

}  // namespace q
