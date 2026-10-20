#pragma once
// Asset browser: the first "scene". Cycles through every full-screen image and
// sprite bank using the decoders, drawn with the palette the game would use.
// Independent of SDL; the platform layer feeds it keys and presents its output.

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "assets/game_data.h"
#include "assets/fli.h"
#include "assets/spr.h"
#include "core/image.h"
#include "core/palette.h"
#include "core/scene.h"

namespace q {

enum class ViewerKey { Prev, Next, PageUp, PageDown, ToggleMode };

class AssetViewer : public Scene {
public:
    explicit AssetViewer(const GameData& data);

    void handle(ViewerKey key);
    void key_down(Key key) override;
    // Jump to an asset by file name (case-insensitive). Returns false if unknown.
    bool select(const std::string& name);
    // Draws the current asset into a 320x200 screen and sets the palette.
    void update(const KeyState& keys, double dt) override;
    void render(Indexed8& screen, Palette& palette) override;
    std::string caption() const override;

private:
    enum class Mode { Images, Sprites };

    void load_current();
    const Palette& palette_for_sprite(const std::string& name);
    size_t frames_on_page(size_t first) const;
    void draw_text(Indexed8& screen, int x, int y, const std::string& text) const;

    const GameData& data_;
    Mode mode_ = Mode::Images;
    std::vector<std::string> images_;   // *.IMG (minus mission scripts) + *.ZZZ
    std::vector<std::string> sprites_;  // *.SPR
    size_t image_index_ = 0;
    size_t sprite_index_ = 0;

    // Current asset
    Indexed8 image_{kScreenW, kScreenH};
    Palette palette_;
    SpriteBank bank_;
    std::vector<size_t> page_starts_{0};
    std::string error_;

    std::optional<SpriteBank> font_;  // FONT.SPR, for captions
    std::unique_ptr<FliDecoder> fli_;  // playing animation, if an FLI is selected
    double fli_clock_ = 0;
    std::vector<std::pair<std::string, Palette>> palette_cache_;
};

}  // namespace q
