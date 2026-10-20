// Entry point. Uses SDL3's callback main so the same code drives the native
// loop and the browser's requestAnimationFrame loop under Emscripten.

#define SDL_MAIN_USE_CALLBACKS 1
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#include "assets/game_data.h"
#include "platform/sdl_video.h"
#include "viewer/asset_viewer.h"

namespace {

struct App {
    std::unique_ptr<q::GameData> data;
    q::SdlVideo video;
    std::unique_ptr<q::AssetViewer> viewer;
    q::Indexed8 screen{q::kScreenW, q::kScreenH};
    q::Palette palette;
    std::string last_caption;
};

std::string arg_value(int argc, char** argv, const char* flag) {
    for (int i = 1; i + 1 < argc; ++i)
        if (std::string(argv[i]) == flag) return argv[i + 1];
    return {};
}

// Writes the indexed frame as an 8-bit BMP with its palette.
bool save_screenshot(const q::Indexed8& screen, const q::Palette& pal, const std::string& path) {
    SDL_Surface* s = SDL_CreateSurface(screen.w, screen.h, SDL_PIXELFORMAT_INDEX8);
    if (!s) return false;
    SDL_Palette* sp = SDL_CreateSurfacePalette(s);
    SDL_Color colors[256];
    for (int i = 0; i < 256; ++i) {
        uint32_t c = pal.argb(i);
        colors[i] = {static_cast<Uint8>(c >> 16), static_cast<Uint8>(c >> 8), static_cast<Uint8>(c), 255};
    }
    SDL_SetPaletteColors(sp, colors, 0, 256);
    for (int y = 0; y < screen.h; ++y)
        std::memcpy(static_cast<uint8_t*>(s->pixels) + y * s->pitch, &screen.px[static_cast<size_t>(y) * screen.w],
                    static_cast<size_t>(screen.w));
    bool ok = SDL_SaveBMP(s, path.c_str());
    SDL_DestroySurface(s);
    return ok;
}

// --data PATH, then $QUARANTINE_DATA, then a few conventional locations.
std::string find_data_dir(int argc, char** argv) {
    if (auto d = arg_value(argc, argv, "--data"); !d.empty()) return d;
    if (const char* env = std::getenv("QUARANTINE_DATA")) return env;
    const std::vector<std::string> candidates = {"/data", "data", "../extracted/Q", "../../extracted/Q",
                                                 "../../../extracted/Q"};
    for (const auto& c : candidates)
        if (std::filesystem::is_directory(c)) return c;
    return "data";
}

void fail(const std::string& msg) {
    SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "%s", msg.c_str());
    SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Quarantine", msg.c_str(), nullptr);
}

}  // namespace

SDL_AppResult SDL_AppInit(void** appstate, int argc, char** argv) {
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        fail(std::string("SDL_Init failed: ") + SDL_GetError());
        return SDL_APP_FAILURE;
    }
    auto app = std::make_unique<App>();
    std::string dir = find_data_dir(argc, argv);
    try {
        app->data = std::make_unique<q::GameData>(dir);
        app->viewer = std::make_unique<q::AssetViewer>(*app->data);
    } catch (const std::exception& e) {
        fail(std::string(e.what()) + "\nPass the game directory with --data PATH or set QUARANTINE_DATA.");
        return SDL_APP_FAILURE;
    }
    if (auto show = arg_value(argc, argv, "--show"); !show.empty() && !app->viewer->select(show)) {
        fail("--show: no such image or sprite file: " + show);
        return SDL_APP_FAILURE;
    }
    // Headless snapshot for regression checks: render one frame and exit.
    if (auto shot = arg_value(argc, argv, "--screenshot"); !shot.empty()) {
        app->viewer->render(app->screen, app->palette);
        bool ok = save_screenshot(app->screen, app->palette, shot);
        if (!ok) fail("screenshot failed: " + std::string(SDL_GetError()));
        SDL_Quit();
        std::exit(ok ? 0 : 1);
    }
    std::string err;
    if (!app->video.init("Quarantine", 3, err)) {
        fail("Video init failed: " + err);
        return SDL_APP_FAILURE;
    }
    *appstate = app.release();
    return SDL_APP_CONTINUE;
}

SDL_AppResult SDL_AppEvent(void* appstate, SDL_Event* event) {
    auto* app = static_cast<App*>(appstate);
    if (event->type == SDL_EVENT_QUIT) return SDL_APP_SUCCESS;
    if (event->type == SDL_EVENT_KEY_DOWN) {
        switch (event->key.key) {
            case SDLK_ESCAPE: return SDL_APP_SUCCESS;
            case SDLK_LEFT: app->viewer->handle(q::ViewerKey::Prev); break;
            case SDLK_RIGHT: app->viewer->handle(q::ViewerKey::Next); break;
            case SDLK_UP:
            case SDLK_PAGEUP: app->viewer->handle(q::ViewerKey::PageUp); break;
            case SDLK_DOWN:
            case SDLK_PAGEDOWN: app->viewer->handle(q::ViewerKey::PageDown); break;
            case SDLK_TAB: app->viewer->handle(q::ViewerKey::ToggleMode); break;
            default: break;
        }
    }
    return SDL_APP_CONTINUE;
}

SDL_AppResult SDL_AppIterate(void* appstate) {
    auto* app = static_cast<App*>(appstate);
    app->viewer->render(app->screen, app->palette);
    std::string caption = app->viewer->caption();
    if (caption != app->last_caption) {
        app->video.set_title("Quarantine - " + caption);
        app->last_caption = caption;
    }
    app->video.present(app->screen, app->palette);
    return SDL_APP_CONTINUE;
}

void SDL_AppQuit(void* appstate, SDL_AppResult /*result*/) {
    delete static_cast<App*>(appstate);
}
