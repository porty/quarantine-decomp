// Entry point. Uses SDL3's callback main so the same code drives the native
// loop and the browser's requestAnimationFrame loop under Emscripten.

#define SDL_MAIN_USE_CALLBACKS 1
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "assets/game_data.h"
#include "audio/mixer.h"
#include "audio/sound_bank.h"
#include "platform/sdl_audio.h"
#include "platform/sdl_video.h"
#include "viewer/asset_viewer.h"
#include "viewer/city_viewer.h"
#include "viewer/drive_scene.h"

namespace {

struct App {
    std::unique_ptr<q::GameData> data;
    q::SdlVideo video;
    std::unique_ptr<q::AssetViewer> asset_viewer;
    std::unique_ptr<q::CityViewer> city_viewer;  // created on first use
    std::unique_ptr<q::DriveScene> drive_scene;  // created on first use
    q::Scene* scene = nullptr;
    q::SdlAudio audio;
    q::Mixer mixer{q::SdlAudio::kRate};
    std::unique_ptr<q::SoundBank> sounds;
    q::KeyState keys;
    uint64_t last_ticks = 0;
    q::Indexed8 screen{q::kScreenW, q::kScreenH};
    q::Palette palette;
    std::string last_caption;

    q::CityViewer& city() {
        if (!city_viewer) city_viewer = std::make_unique<q::CityViewer>(*data, 0);
        return *city_viewer;
    }
    q::DriveScene& drive() {
        if (!drive_scene) {
            drive_scene = std::make_unique<q::DriveScene>(*data, 1);
            drive_scene->game().crand.seed(static_cast<uint32_t>(std::time(nullptr)));  // srand(time()) 0x101cc
            drive_scene->new_game(1);  // a new game starts in zone 1 (DOWNTOWN CORE)
            drive_scene->attach_sound(sounds.get());
        }
        return *drive_scene;
    }
    void switch_to(q::Scene* s) {
        if (s == scene) return;
        if (scene) scene->leave();
        scene = s;
    }
};

std::optional<q::Key> map_key(SDL_Keycode k) {
    switch (k) {
        case SDLK_LEFT: return q::Key::Left;
        case SDLK_RIGHT: return q::Key::Right;
        case SDLK_UP: return q::Key::Up;
        case SDLK_DOWN: return q::Key::Down;
        case SDLK_PAGEUP: return q::Key::PageUp;
        case SDLK_PAGEDOWN: return q::Key::PageDown;
        case SDLK_TAB: return q::Key::Tab;
        case SDLK_SPACE: return q::Key::Space;
        case SDLK_LSHIFT:
        case SDLK_RSHIFT: return q::Key::Shift;
        case SDLK_W: return q::Key::W;
        case SDLK_A: return q::Key::A;
        case SDLK_S: return q::Key::S;
        case SDLK_D: return q::Key::D;
        case SDLK_Q: return q::Key::Q;
        case SDLK_E: return q::Key::E;
        case SDLK_R: return q::Key::R;
        case SDLK_F: return q::Key::F;
        case SDLK_Z: return q::Key::Z;
        case SDLK_X: return q::Key::X;
        case SDLK_1: return q::Key::Num1;
        case SDLK_2: return q::Key::Num2;
        case SDLK_3: return q::Key::Num3;
        case SDLK_4: return q::Key::Num4;
        case SDLK_5: return q::Key::Num5;
        case SDLK_6: return q::Key::Num6;
        case SDLK_F1: return q::Key::F1;
        case SDLK_F2: return q::Key::F2;
        case SDLK_F3: return q::Key::F3;
        case SDLK_F5: return q::Key::F5;
        case SDLK_F6: return q::Key::F6;
        case SDLK_F7: return q::Key::F7;
        case SDLK_LALT:
        case SDLK_RALT: return q::Key::Alt;
        case SDLK_LCTRL:
        case SDLK_RCTRL: return q::Key::Ctrl;
        case SDLK_RETURN: return q::Key::Enter;
        case SDLK_M: return q::Key::M;
        case SDLK_B: return q::Key::B;
        case SDLK_Y: return q::Key::Y;
        case SDLK_N: return q::Key::N;
        case SDLK_T: return q::Key::T;
        case SDLK_ESCAPE: return q::Key::Escape;
        case SDLK_BACKSPACE: return q::Key::Backspace;
        default: return std::nullopt;
    }
}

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
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO)) {
        fail(std::string("SDL_Init failed: ") + SDL_GetError());
        return SDL_APP_FAILURE;
    }
    auto app = std::make_unique<App>();
    std::string dir = find_data_dir(argc, argv);
    try {
        app->data = std::make_unique<q::GameData>(dir);
        app->sounds = std::make_unique<q::SoundBank>(*app->data, app->mixer);
        app->asset_viewer = std::make_unique<q::AssetViewer>(*app->data);
        app->scene = app->asset_viewer.get();
        // --city N [--camera x,y,z,heading]: start in the city viewer.
        if (auto city = arg_value(argc, argv, "--city"); !city.empty()) {
            app->city_viewer = std::make_unique<q::CityViewer>(*app->data, std::stoi(city));
            if (auto cam = arg_value(argc, argv, "--camera"); !cam.empty()) {
                q::Camera c{};
                if (std::sscanf(cam.c_str(), "%lf,%lf,%lf,%lf", &c.x, &c.y, &c.z, &c.heading) != 4) {
                    fail("--camera expects x,y,z,heading");
                    return SDL_APP_FAILURE;
                }
                app->city_viewer->set_camera(c);
            }
            app->scene = app->city_viewer.get();
        }
        // --drive N: start driving the cab in city N.
        if (auto city = arg_value(argc, argv, "--drive"); !city.empty()) {
            const int n = std::stoi(city);
            app->drive_scene = std::make_unique<q::DriveScene>(*app->data, n);
            app->drive_scene->game().crand.seed(static_cast<uint32_t>(std::time(nullptr)));
            if (n >= 0 && n < 5) app->drive_scene->new_game(n);  // from the zone's start (SCITY: the debug start)
            app->drive_scene->attach_sound(app->sounds.get());
            app->scene = app->drive_scene.get();
        }
    } catch (const std::exception& e) {
        fail(std::string(e.what()) + "\nPass the game directory with --data PATH or set QUARANTINE_DATA.");
        return SDL_APP_FAILURE;
    }
    if (auto show = arg_value(argc, argv, "--show"); !show.empty() && !app->asset_viewer->select(show)) {
        fail("--show: no such image or sprite file: " + show);
        return SDL_APP_FAILURE;
    }
    // Headless snapshot for regression checks: render one frame and exit.
    if (auto shot = arg_value(argc, argv, "--screenshot"); !shot.empty()) {
        app->scene->render(app->screen, app->palette);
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
    if (!app->audio.init()) SDL_Log("No audio device: %s", SDL_GetError());
    *appstate = app.release();
    return SDL_APP_CONTINUE;
}

SDL_AppResult SDL_AppEvent(void* appstate, SDL_Event* event) {
    auto* app = static_cast<App*>(appstate);
    if (event->type == SDL_EVENT_QUIT) return SDL_APP_SUCCESS;
    if (event->type != SDL_EVENT_KEY_DOWN && event->type != SDL_EVENT_KEY_UP) return SDL_APP_CONTINUE;
    bool down = event->type == SDL_EVENT_KEY_DOWN;
    if (down && event->key.key == SDLK_ESCAPE && !app->scene->captures_escape()) return SDL_APP_SUCCESS;
    auto key = map_key(event->key.key);
    if (key) app->keys.down[static_cast<size_t>(*key)] = down;
    if (!down || event->key.repeat) return SDL_APP_CONTINUE;
    try {
        if (key) {
            if (*key == q::Key::F5) app->switch_to(app->asset_viewer.get());
            else if (*key == q::Key::F6) app->switch_to(&app->city());
            else if (*key == q::Key::F7) app->switch_to(&app->drive());
            else app->scene->key_down(*key);
        }
        // Text entry (the exit terminal): letters (upper case), digits and space.
        const SDL_Keycode kc = event->key.key;
        if (kc >= SDLK_A && kc <= SDLK_Z) app->scene->char_input(static_cast<char>('A' + (kc - SDLK_A)));
        else if (kc >= SDLK_0 && kc <= SDLK_9) app->scene->char_input(static_cast<char>('0' + (kc - SDLK_0)));
        else if (kc == SDLK_SPACE) app->scene->char_input(' ');
        else if (!key) app->scene->key_down(q::Key::Count);  // any other key ("press any key")
    } catch (const std::exception& e) {
        fail(e.what());
        return SDL_APP_FAILURE;
    }
    return SDL_APP_CONTINUE;
}

SDL_AppResult SDL_AppIterate(void* appstate) {
    auto* app = static_cast<App*>(appstate);
    uint64_t now = SDL_GetTicksNS();
    double dt = app->last_ticks ? static_cast<double>(now - app->last_ticks) * 1e-9 : 0.0;
    app->last_ticks = now;
    app->scene->update(app->keys, std::min(dt, 0.1));
    app->scene->render(app->screen, app->palette);
    std::string caption = app->scene->caption();
    if (caption != app->last_caption) {
        app->video.set_title("Quarantine - " + caption);
        app->last_caption = caption;
    }
    app->video.present(app->screen, app->palette);
    app->audio.pump(app->mixer);
    return SDL_APP_CONTINUE;
}

void SDL_AppQuit(void* appstate, SDL_AppResult /*result*/) {
    delete static_cast<App*>(appstate);
}
