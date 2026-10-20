#include "viewer/asset_viewer.h"

#include <algorithm>
#include <cctype>

#include "assets/img.h"
#include "assets/lzss.h"

namespace q {
namespace {

constexpr int kGap = 2;
constexpr int kCaptionH = 10;
constexpr int kAreaH = kScreenH - kCaptionH;

bool ends_with(const std::string& s, const std::string& suffix) {
    return s.size() >= suffix.size() && s.compare(s.size() - suffix.size(), suffix.size(), suffix) == 0;
}

// Which IMG's palette is in the DAC when the game shows this sprite bank
// (notes/sprites.md). Default is the zone-0 in-game palette.
std::string palette_source(const std::string& sprite_name) {
    std::string n = to_lower(sprite_name);
    auto starts = [&](const char* p) { return n.starts_with(p); };
    if (starts("cwicon") || starts("inames") || starts("ricons") || starts("bfont") || starts("boda"))
        return "weapking.img";
    if (starts("efont1")) return "bayl0001.img";
    if (starts("optionc")) return "option.img";
    if (starts("savefont") || starts("askfont")) return "savescr.img";
    if (starts("copyfont")) return "copy.img";
    // Zone wall/object banks use their own zone's floor palette.
    if (starts("kwall") || starts("kobjects")) return "kfloor.img";
    if (starts("pwall") || starts("pobject")) return "pfloor.img";
    if (starts("jwall") || starts("jobjects")) return "jfloor.img";
    if (starts("wwall") || starts("wobjects")) return "wfloor.img";
    if (starts("swall") || starts("sobjects")) return "sfloor.img";
    return "floor.img";
}

}  // namespace

AssetViewer::AssetViewer(const GameData& data) : data_(data) {
    for (const auto& n : data_.list(".img"))
        if (!to_lower(n).starts_with("missil")) images_.push_back(n);
    for (const auto& n : data_.list(".zzz")) images_.push_back(n);
    for (const auto& n : data_.list(".fli")) images_.push_back(n);
    sprites_ = data_.list(".spr");
    if (data_.exists("font.spr")) font_ = decode_spr(data_.read("font.spr"), PixelOrder::Linear);
    load_current();
}

void AssetViewer::handle(ViewerKey key) {
    auto step = [](size_t& i, size_t n, int d) {
        if (n == 0) return;
        i = (i + n + static_cast<size_t>(d + static_cast<int>(n))) % n;
    };
    std::vector<std::string>& list = mode_ == Mode::Images ? images_ : sprites_;
    size_t& index = mode_ == Mode::Images ? image_index_ : sprite_index_;
    switch (key) {
        case ViewerKey::Prev: step(index, list.size(), -1); load_current(); break;
        case ViewerKey::Next: step(index, list.size(), +1); load_current(); break;
        case ViewerKey::ToggleMode:
            mode_ = mode_ == Mode::Images ? Mode::Sprites : Mode::Images;
            load_current();
            break;
        case ViewerKey::PageDown:
            if (mode_ == Mode::Sprites) {
                size_t next = page_starts_.back() + frames_on_page(page_starts_.back());
                if (next < bank_.frames.size()) page_starts_.push_back(next);
            }
            break;
        case ViewerKey::PageUp:
            if (page_starts_.size() > 1) page_starts_.pop_back();
            break;
    }
}

void AssetViewer::update(const KeyState&, double dt) {
    if (!fli_ || mode_ != Mode::Images) return;
    fli_clock_ += dt;
    while (fli_clock_ >= fli_->seconds_per_frame()) {
        fli_clock_ -= fli_->seconds_per_frame();
        if (!fli_->next(image_, palette_)) {  // loop
            fli_->rewind();
            fli_->next(image_, palette_);
        }
    }
}

void AssetViewer::key_down(Key key) {
    switch (key) {
        case Key::Left: handle(ViewerKey::Prev); break;
        case Key::Right: handle(ViewerKey::Next); break;
        case Key::Up:
        case Key::PageUp: handle(ViewerKey::PageUp); break;
        case Key::Down:
        case Key::PageDown: handle(ViewerKey::PageDown); break;
        case Key::Tab: handle(ViewerKey::ToggleMode); break;
        default: break;
    }
}

bool AssetViewer::select(const std::string& name) {
    std::string want = to_lower(name);
    auto find = [&](const std::vector<std::string>& list, size_t& index) {
        for (size_t i = 0; i < list.size(); ++i)
            if (to_lower(list[i]) == want) { index = i; return true; }
        return false;
    };
    if (find(images_, image_index_)) mode_ = Mode::Images;
    else if (find(sprites_, sprite_index_)) mode_ = Mode::Sprites;
    else return false;
    load_current();
    return true;
}

const Palette& AssetViewer::palette_for_sprite(const std::string& name) {
    std::string src = palette_source(name);
    for (const auto& [k, p] : palette_cache_)
        if (k == src) return p;
    Palette p;
    if (data_.exists(src)) p = decode_img(data_.read(src)).palette;
    palette_cache_.emplace_back(src, p);
    return palette_cache_.back().second;
}

void AssetViewer::load_current() {
    error_.clear();
    fli_.reset();
    page_starts_ = {0};
    bank_ = {};
    image_.clear();
    try {
        if (mode_ == Mode::Images) {
            if (images_.empty()) return;
            const std::string& name = images_[image_index_];
            if (ends_with(to_lower(name), ".fli")) {
                fli_ = std::make_unique<FliDecoder>(data_.read(name));
                fli_clock_ = 0;
                fli_->next(image_, palette_);
            } else if (ends_with(to_lower(name), ".zzz")) {
                auto z = decode_zzz(data_.read(name));
                image_ = std::move(z.pixels);
                palette_ = z.palette;
            } else {
                auto img = decode_img(data_.read(name));
                image_ = std::move(img.pixels);
                palette_ = img.palette;
            }
        } else {
            if (sprites_.empty()) return;
            const std::string& name = sprites_[sprite_index_];
            bank_ = decode_spr(data_.read(name), spr_pixel_order(name));
            palette_ = palette_for_sprite(name);
        }
    } catch (const std::exception& e) {
        error_ = e.what();
    }
}

// Frames are laid out left to right, wrapping rows, until the area is full.
size_t AssetViewer::frames_on_page(size_t first) const {
    int x = 0, y = 0, row_h = 0;
    size_t i = first;
    for (; i < bank_.frames.size(); ++i) {
        const auto& f = bank_.frames[i];
        if (x > 0 && x + f.w > kScreenW) { x = 0; y += row_h + kGap; row_h = 0; }
        if (y > 0 && y + f.h > kAreaH) break;
        x += f.w + kGap;
        row_h = std::max(row_h, f.h);
    }
    return std::max<size_t>(1, i - first);
}

void AssetViewer::draw_text(Indexed8& screen, int x, int y, const std::string& text) const {
    if (!font_) return;
    for (char ch : text) {
        int c = std::toupper(static_cast<unsigned char>(ch));
        size_t glyph = static_cast<size_t>(c - 0x20);
        if (c < 0x20 || glyph >= font_->frames.size()) continue;
        const auto& g = font_->frames[glyph];
        blit(screen, g, x, y, true);
        x += g.w;
    }
}

void AssetViewer::render(Indexed8& screen, Palette& palette) {
    palette = palette_;
    screen.clear(0);
    if (mode_ == Mode::Images) {
        blit(screen, image_, 0, 0, false);
    } else {
        size_t first = page_starts_.back();
        size_t n = frames_on_page(first);
        int x = 0, y = 0, row_h = 0;
        for (size_t i = first; i < first + n && i < bank_.frames.size(); ++i) {
            const auto& f = bank_.frames[i];
            if (x > 0 && x + f.w > kScreenW) { x = 0; y += row_h + kGap; row_h = 0; }
            blit(screen, f, x, y, true);
            x += f.w + kGap;
            row_h = std::max(row_h, f.h);
        }
        // Caption strip over the bottom rows.
        for (int yy = kAreaH; yy < kScreenH; ++yy)
            for (int xx = 0; xx < kScreenW; ++xx) screen.at(xx, yy) = 0;
        draw_text(screen, 2, kAreaH + 2, caption());
    }
}

std::string AssetViewer::caption() const {
    if (mode_ == Mode::Images) {
        if (images_.empty()) return "NO IMAGES";
        std::string extra = fli_ ? "  FRAME " + std::to_string(fli_->current()) + "/" + std::to_string(fli_->frame_count()) : "";
        return images_[image_index_] + extra + (error_.empty() ? "" : "  ERROR: " + error_);
    }
    if (sprites_.empty()) return "NO SPRITES";
    std::string s = sprites_[sprite_index_];
    if (!error_.empty()) return s + "  ERROR: " + error_;
    size_t first = page_starts_.back();
    size_t last = std::min(bank_.frames.size(), first + frames_on_page(first));
    return s + "  FRAMES " + std::to_string(first) + "-" + std::to_string(last ? last - 1 : 0) +
           " OF " + std::to_string(bank_.frames.size());
}

}  // namespace q
