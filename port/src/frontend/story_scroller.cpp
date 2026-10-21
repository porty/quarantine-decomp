#include "frontend/story_scroller.h"

#include <algorithm>

#include "world/colormap.h"

namespace q {
namespace {

constexpr int kInk = 0x23;  // the only glyph colour drawn

int glyph_width(const SpriteBank& font, unsigned char c) {
    const size_t g = c - 0x20u;
    return g < font.frames.size() ? font.frames[g].w : 0;
}

// story_draw_glyph 0x49fd0: which glow table a screen row uses, -1 none.
int band(int y) {
    if (y < 6 || y > 114) return -1;
    if (y <= 9 || y >= 111) return 3;
    if (y <= 13 || y >= 107) return 2;
    if (y <= 17 || y >= 103) return 1;
    return 0;
}

void draw_glyph(const SpriteBank& font, unsigned char c, int x, int y, const GlowTables& glow, Indexed8& out) {
    const size_t g = c - 0x20u;
    if (g >= font.frames.size()) return;
    const Indexed8& f = font.frames[g];
    for (int r = 0; r < f.h; ++r) {
        const int sy = y + r, k = band(sy);
        if (k < 0 || sy >= out.h) continue;
        for (int col = 0; col < f.w; ++col) {
            const int sx = x + col;
            if (f.at(col, r) != kInk || sx < 0 || sx >= out.w) continue;
            out.at(sx, sy) = glow.t[static_cast<size_t>(k)][out.at(sx, sy)];
        }
    }
}

}  // namespace

GlowTables GlowTables::build(const Palette& pal) {
    GlowTables g;
    const PaletteTree tree(pal);  // kd_build_palette
    for (int k = 0; k < 4; ++k) {
        const int add = 40 - 11 * k;
        for (int c = 0; c < 256; ++c) {
            const size_t i = static_cast<size_t>(c) * 3;
            g.t[static_cast<size_t>(k)][static_cast<size_t>(c)] =
                tree.nearest(std::min(63, pal.vga[i] + add), std::min(63, pal.vga[i + 1] + add),
                             std::min(63, pal.vga[i + 2] + add), 10);
        }
    }
    return g;
}

bool story_draw_frame(const SpriteBank& font, const std::string& text, int scroll, const GlowTables* glow,
                      Indexed8* out) {
    size_t p = 0;
    for (int skip = scroll / 8; skip > 0; --skip) {
        while (p < text.size() && text[p] != '\n') ++p;
        if (p >= text.size()) return true;  // the NUL while skipping
        ++p;
    }
    int y = 10 - (scroll & 7);
    for (int line = 0; line < 13; ++line) {
        int w = 0;
        for (size_t q = p; q < text.size() && text[q] != '\n'; ++q)
            if (static_cast<unsigned char>(text[q]) >= 0x20) w += glyph_width(font, static_cast<unsigned char>(text[q]));
        int x = 160 - w / 2;
        for (; p < text.size() && text[p] != '\n'; ++p) {
            const auto c = static_cast<unsigned char>(text[p]);
            if (c < 0x20) continue;
            if (out && glow) draw_glyph(font, c, x, y, *glow, *out);
            x += glyph_width(font, c);
        }
        if (p >= text.size()) return true;  // the NUL inside the window
        ++p;
        y += 8;
    }
    return false;
}

StoryScroller::StoryScroller(std::shared_ptr<const SpriteBank> font, std::string text, int variant)
    : font_(std::move(font)), text_(std::move(text)), limit_(variant == 0 ? 110 : 40) {}

void StoryScroller::begin(Sequence& seq) {
    background_ = seq.screen();               // INTRO.FLI's last frame, or ENDSS4
    glow_ = GlowTables::build(seq.palette());  // its palette
    scroll_ = done_ = ticks_ = 0;
}

bool StoryScroller::step(Indexed8& out) {
    out = background_;
    if (story_draw_frame(*font_, text_, scroll_, &glow_, &out)) ++done_;
    ++scroll_;
    return done_ <= limit_;
}

bool StoryScroller::tick(Sequence& seq) {
    if (text_.empty() || !font_ || font_->frames.empty()) return false;  // no exe: nothing to scroll
    if (++ticks_ < kTicksPerStep) return true;
    ticks_ = 0;
    return step(seq.screen());
}

}  // namespace q
