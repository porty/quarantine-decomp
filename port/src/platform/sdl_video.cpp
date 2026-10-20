#include "platform/sdl_video.h"

#include <array>
#include <cstring>

namespace q {

namespace {
constexpr int kDisplayW = 320;
constexpr int kDisplayH = 240;  // 4:3 aspect for a 320x200 mode
}  // namespace

SdlVideo::~SdlVideo() {
    if (texture_) SDL_DestroyTexture(texture_);
    if (renderer_) SDL_DestroyRenderer(renderer_);
    if (window_) SDL_DestroyWindow(window_);
}

bool SdlVideo::init(const char* title, int scale, std::string& error) {
    if (!SDL_CreateWindowAndRenderer(title, kDisplayW * scale, kDisplayH * scale,
                                     SDL_WINDOW_RESIZABLE, &window_, &renderer_)) {
        error = SDL_GetError();
        return false;
    }
    SDL_SetRenderVSync(renderer_, 1);
    SDL_SetRenderLogicalPresentation(renderer_, kDisplayW, kDisplayH,
                                     SDL_LOGICAL_PRESENTATION_LETTERBOX);
    texture_ = SDL_CreateTexture(renderer_, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING,
                                 kScreenW, kScreenH);
    if (!texture_) {
        error = SDL_GetError();
        return false;
    }
#if SDL_VERSION_ATLEAST(3, 4, 0)
    // Sharp pixels without uneven rows from the non-integer 200->240 stretch.
    SDL_SetTextureScaleMode(texture_, SDL_SCALEMODE_PIXELART);
#else
    SDL_SetTextureScaleMode(texture_, SDL_SCALEMODE_NEAREST);
#endif
    return true;
}

void SdlVideo::set_title(const std::string& title) {
    if (window_) SDL_SetWindowTitle(window_, title.c_str());
}

void SdlVideo::present(const Indexed8& screen, const Palette& palette) {
    std::array<uint32_t, 256> lut;
    for (int i = 0; i < 256; ++i) lut[static_cast<size_t>(i)] = palette.argb(i);

    void* pixels = nullptr;
    int pitch = 0;
    if (SDL_LockTexture(texture_, nullptr, &pixels, &pitch)) {
        for (int y = 0; y < kScreenH; ++y) {
            auto* row = reinterpret_cast<uint32_t*>(static_cast<uint8_t*>(pixels) + y * pitch);
            const uint8_t* src = &screen.px[static_cast<size_t>(y) * kScreenW];
            for (int x = 0; x < kScreenW; ++x) row[x] = lut[src[x]];
        }
        SDL_UnlockTexture(texture_);
    }
    SDL_SetRenderDrawColor(renderer_, 0, 0, 0, 255);
    SDL_RenderClear(renderer_);
    SDL_FRect dst{0, 0, kDisplayW, kDisplayH};
    SDL_RenderTexture(renderer_, texture_, nullptr, &dst);
    SDL_RenderPresent(renderer_);
}

}  // namespace q
