#pragma once
// Presents the game's 320x200 indexed framebuffer through SDL3. The DOS mode
// 13h / Mode X image is shown stretched to 4:3 (320x240), as on a CRT, or
// with square pixels at an integer scale (quarantine.ini aspect = 1:1).

#include <SDL3/SDL.h>

#include <string>

#include "core/image.h"
#include "core/palette.h"

namespace q {

class SdlVideo {
public:
    SdlVideo() = default;
    SdlVideo(const SdlVideo&) = delete;
    SdlVideo& operator=(const SdlVideo&) = delete;
    ~SdlVideo();

    // Returns false and fills error on failure.
    bool init(const char* title, int scale, std::string& error, bool square_pixels = false,
              bool fullscreen = false);
    void toggle_fullscreen();
    void set_title(const std::string& title);
    void present(const Indexed8& screen, const Palette& palette);

private:
    SDL_Window* window_ = nullptr;
    SDL_Renderer* renderer_ = nullptr;
    SDL_Texture* texture_ = nullptr;
    int display_w_ = 320, display_h_ = 240;
    bool fullscreen_ = false;
};

}  // namespace q
