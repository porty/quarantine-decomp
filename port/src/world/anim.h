#pragma once
// Animated wall textures (anim_textures_think 0x3609c; renderer_spec §4.0).
// Every (set, sprite) flagged animated in texture%d.dat gets an index k in
// scan order; line k of anim%d.dat is its frame list. Block styles that use
// such a texture are rewritten at load to set 0xFF - k.

#include <array>
#include <cstdint>
#include <vector>

#include "assets/city.h"

namespace q {

class TextureAnimator {
public:
    TextureAnimator() = default;
    explicit TextureAnimator(const std::vector<TextureAnim>& anims);

    // GUESS: the game ticks through a frame-rate dependent divider (0x8f792);
    // ticks are paced here at the PIT base rate.
    static constexpr double kTickHz = 18.2;
    void update(double dt);
    // Resolves an animated style (set >= 0x80) to its current frame.
    Style resolve(Style s) const;

private:
    const std::vector<TextureAnim>* anims_ = nullptr;
    std::array<int8_t, 30> frame_{};
    uint32_t tick_ = 0;
    double acc_ = 0;
};

// Rewrites animated styles in a block library to the 0xFF - k form, as
// load_city_blk_build_bsp (0x4289c) does. Returns the number rewritten.
int remap_animated_styles(BlockLibrary& lib, const TextureFlags& flags);

}  // namespace q
