#pragma once
// The story scroller (story_scroller 0x4a210, notes/frontend_spec.md §1.4):
// the prologue (attract, over INTRO.FLI's last frame) or the epilogue (the
// ending, over ENDSS4) scrolls up one pixel per 3 ticks in a 13-line window.
// The text is not drawn in a colour: under each ink pixel of FONT.SPR the
// background is brightened through one of four "glow" remap tables, so it
// fades in at the bottom and out at the top of the band (y 6..114).
//
// The text comes from the user's SKIPIT.EXE (UiText::prologue / epilogue).

#include <array>
#include <memory>
#include <string>

#include "assets/spr.h"
#include "core/image.h"
#include "core/palette.h"
#include "frontend/sequence.h"

namespace q {

struct GlowTables {
    std::array<std::array<uint8_t, 256>, 4> t{};  // k = 0..3: +40, +29, +18, +7 on each component
    static GlowTables build(const Palette& pal);
};

// story_scroll_draw_frame 0x4a104 onto `out` (which holds the background).
// With out == nullptr only the end test runs. Returns true when the text's
// end lies within the drawn window (or was skipped past).
bool story_draw_frame(const SpriteBank& font, const std::string& text, int scroll, const GlowTables* glow,
                      Indexed8* out);

class StoryScroller : public SequenceTask {
public:
    static constexpr int kTicksPerStep = 3;
    // variant 0: prologue (ends 111 steps after the end shows), 1: epilogue (41).
    StoryScroller(std::shared_ptr<const SpriteBank> font, std::string text, int variant);

    void begin(Sequence& seq) override;
    bool tick(Sequence& seq) override;

    // One scroll step on `out` (a copy of the background); false when done.
    bool step(Indexed8& out);
    int steps() const { return scroll_; }

private:
    std::shared_ptr<const SpriteBank> font_;
    std::string text_;
    int limit_;
    Indexed8 background_;
    GlowTables glow_;
    int scroll_ = 0, done_ = 0, ticks_ = 0;
};

}  // namespace q
