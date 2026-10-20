#include "world/anim.h"

namespace q {

TextureAnimator::TextureAnimator(const std::vector<TextureAnim>& anims) : anims_(&anims) {
    frame_.fill(-1);
    for (size_t k = 0; k < anims.size() && k < frame_.size(); ++k)
        if (!anims[k].frames.empty()) frame_[k] = 0;
}

void TextureAnimator::update(double dt) {
    if (!anims_) return;
    acc_ += dt * kTickHz;
    while (acc_ >= 1.0) {
        acc_ -= 1.0;
        ++tick_;
        for (size_t k = 0; k < anims_->size() && k < frame_.size(); ++k) {
            if (frame_[k] < 0 || (tick_ & (*anims_)[k].delay_mask) != 0) continue;
            if (++frame_[k] >= static_cast<int>((*anims_)[k].frames.size())) frame_[k] = 0;
        }
    }
}

Style TextureAnimator::resolve(Style s) const {
    if (s.set < 0x80 || !anims_) return s;
    size_t k = static_cast<size_t>(0xFF - s.set);
    if (k >= anims_->size() || k >= frame_.size() || frame_[k] < 0) return s;
    return (*anims_)[k].frames[static_cast<size_t>(frame_[k])];
}

int remap_animated_styles(BlockLibrary& lib, const TextureFlags& flags) {
    // Animated textures in scan order (level_load_walls 0x2bd40).
    std::vector<Style> list;
    for (uint8_t set = 0; set < 15; ++set)
        for (uint8_t spr = 0; spr < 12; ++spr)
            if (flags.flags[set][spr] & TextureFlags::Animated) list.push_back({set, spr});
    int n = 0;
    for (auto& b : lib.blocks) {
        for (auto& variant : b.styles) {
            for (auto& st : variant) {
                if (st.set >= 15 || st.sprite >= 12 || !(flags.flags[st.set][st.sprite] & TextureFlags::Animated)) continue;
                for (size_t k = 0; k < list.size() && k < 20; ++k) {  // the game searches 0x14 entries
                    if (list[k].set == st.set && list[k].sprite == st.sprite) {
                        st.set = static_cast<uint8_t>(0xFF - k);
                        ++n;
                        break;
                    }
                }
            }
        }
    }
    return n;
}

}  // namespace q
