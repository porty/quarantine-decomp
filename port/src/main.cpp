// Entry point. Uses SDL3's callback main so the same code drives the native
// loop and the browser's requestAnimationFrame loop under Emscripten.

#define SDL_MAIN_USE_CALLBACKS 1
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#endif

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <memory>
#include <optional>
#include <fstream>
#include <sstream>
#include <string>
#include <unordered_map>
#include <vector>

#include "assets/game_data.h"
#include "audio/mixer.h"
#include "audio/sound_bank.h"
#include "core/config.h"
#include "frontend/game_flow.h"
#include "platform/sdl_audio.h"
#include "platform/sdl_video.h"
#include "viewer/asset_viewer.h"
#include "viewer/city_viewer.h"
#include "viewer/drive_scene.h"

namespace {

struct App {
    std::unique_ptr<q::GameData> data;
    q::SdlVideo video;
    q::Config config;
    std::unique_ptr<q::GameFlow> flow;           // the game: attract, menus, driving
    std::unique_ptr<q::AssetViewer> asset_viewer;
    std::unique_ptr<q::CityViewer> city_viewer;  // created on first use
    q::Scene* scene = nullptr;
    bool dev_keys = false;  // F5/F6/F7 scene switching (--debug or a development option)
    std::unordered_map<SDL_Keycode, q::Key> drive_bindings;  // quarantine.ini [keys]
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
    // F7: back to the game; outside a game, a new game in zone 1 at once.
    q::Scene& game() {
        if (flow->phase() != q::GameFlow::Phase::Playing) flow->start_driving(1);
        return *flow;
    }
    bool driving() const { return scene == flow.get() && flow->driving(); }
    // The shop screens use F1..F6 (the categories): no scene switching there.
    bool in_bay() const { return scene == flow.get() && flow->drive() && flow->drive()->bay(); }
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
        case SDLK_P: return q::Key::P;
        case SDLK_C: return q::Key::C;
        case SDLK_F4: return q::Key::F4;
        default: return std::nullopt;
    }
}

bool has_flag(int argc, char** argv, const char* flag) {
    for (int i = 1; i < argc; ++i)
        if (std::string(argv[i]) == flag) return true;
    return false;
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

// quarantine.ini in the preference directory (notes/frontend_spec.md §8.3).
q::Config load_config() {
    char* pref = SDL_GetPrefPath("GameTek", "Quarantine");
    if (!pref) return {};
    const std::string path = std::string(pref) + "quarantine.ini";
    SDL_free(pref);
    std::ifstream f(path, std::ios::binary);
    if (!f) return {};
    std::stringstream ss;
    ss << f.rdbuf();
    q::Config c = q::parse_config(ss.str());
    for (const auto& w : c.warnings) SDL_Log("%s: %s", path.c_str(), w.c_str());
    return c;
}

// Driving keys from the config: SDL key name -> the action's engine key.
std::unordered_map<SDL_Keycode, q::Key> drive_bindings(const q::Config& c) {
    std::unordered_map<SDL_Keycode, q::Key> m;
    for (const q::DriveAction& a : q::kDriveActions) {
        const std::string name = c.key_name(a.name);
        SDL_Keycode k = SDL_GetKeyFromName(name.c_str());
        if (k == SDLK_UNKNOWN) {
            SDL_Log("quarantine.ini: unknown key name '%s' for %s; using %s", name.c_str(), a.name, a.default_key);
            k = SDL_GetKeyFromName(a.default_key);
        }
        if (k != SDLK_UNKNOWN) m[k] = a.key;
    }
    return m;
}

// SAVE0..4.GAM (save_format_spec §5.3): quarantine.ini save_dir, else the
// preference directory. In the browser the saves live in an IndexedDB-backed
// directory (IDBFS), loaded at start-up and written back after each save.
std::string save_directory(const q::Config& c) {
    if (!c.save_dir.empty()) return c.save_dir;
#ifdef __EMSCRIPTEN__
    return "/persist/saves";
#else
    char* pref = SDL_GetPrefPath("GameTek", "Quarantine");
    if (!pref) return {};
    std::string dir(pref);
    SDL_free(pref);
    return dir;
#endif
}

#ifdef __EMSCRIPTEN__
void web_storage_mount() {
    // The first syncfs reads IndexedDB asynchronously; the slots are read
    // only when the save/load screen opens, well after start-up.
    EM_ASM({
        FS.mkdir('/persist');
        FS.mount(IDBFS, {}, '/persist');
        FS.syncfs(true, function(err) { if (err) console.log('save storage: ' + err); });
    });
}
void web_storage_flush() {
    EM_ASM({ FS.syncfs(false, function(err) { if (err) console.log('save storage: ' + err); }); });
}
#endif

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
    app->config = load_config();
    app->drive_bindings = drive_bindings(app->config);
    app->dev_keys = has_flag(argc, argv, "--debug") || !arg_value(argc, argv, "--drive").empty() ||
                    !arg_value(argc, argv, "--city").empty() || !arg_value(argc, argv, "--show").empty();
    std::string dir = find_data_dir(argc, argv);
    try {
        app->data = std::make_unique<q::GameData>(dir);
        app->sounds = std::make_unique<q::SoundBank>(*app->data, app->mixer);
        app->asset_viewer = std::make_unique<q::AssetViewer>(*app->data);
        q::GameFlow::Options opt;
        opt.skip_intro = app->config.skip_intro || has_flag(argc, argv, "--skip-intro");
        opt.debug = has_flag(argc, argv, "--debug");
        opt.seed = static_cast<uint32_t>(std::time(nullptr));  // srand(time()) 0x101cc
#ifdef __EMSCRIPTEN__
        web_storage_mount();
        opt.on_save_written = web_storage_flush;
#endif
        opt.save_dir = save_directory(app->config);
        opt.map_base = app->config.map_base;
        // --drive N: start driving the cab in city N (zones 0-4 from their start, 5 the debug start).
        if (auto city = arg_value(argc, argv, "--drive"); !city.empty()) {
            opt.drive_city = std::stoi(city);
            opt.debug = true;
        }
        app->flow = std::make_unique<q::GameFlow>(*app->data, app->sounds.get(), opt);
        app->scene = app->flow.get();
        if (!arg_value(argc, argv, "--show").empty()) app->scene = app->asset_viewer.get();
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
    if (!app->video.init("Quarantine", app->config.scale, err, app->config.square_pixels, app->config.fullscreen)) {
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
    const SDL_Keycode kc = event->key.key;
    // Fullscreen: Alt+Enter or F11, consumed here (no horn, §8.4).
    if ((kc == SDLK_RETURN && (event->key.mod & SDL_KMOD_ALT)) || kc == SDLK_F11) {
        if (down && !event->key.repeat) app->video.toggle_fullscreen();
        return SDL_APP_CONTINUE;
    }
    if (down && kc == SDLK_ESCAPE && !app->scene->captures_escape()) return SDL_APP_SUCCESS;
    // Driving uses the remappable bindings; menus keep the fixed keys.
    std::optional<q::Key> key = map_key(kc);
    if (auto b = app->drive_bindings.find(kc); b != app->drive_bindings.end() && (app->driving() || !down)) {
        if (!down && key) app->keys.down[static_cast<size_t>(*key)] = false;  // released in either meaning
        key = b->second;
    }
    if (key) app->keys.down[static_cast<size_t>(*key)] = down;
    if (!down || event->key.repeat) return SDL_APP_CONTINUE;
    try {
        if (key) {
            const bool dev = app->dev_keys && !app->in_bay();
            if (dev && *key == q::Key::F5) app->switch_to(app->asset_viewer.get());
            else if (dev && *key == q::Key::F6) app->switch_to(&app->city());
            else if (app->dev_keys && *key == q::Key::F7) app->switch_to(&app->game());
            else app->scene->key_down(*key);
        }
        // Text entry (the exit terminal): letters (upper case), digits and space.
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
    if (app->flow->quit_requested()) return SDL_APP_SUCCESS;  // Quit Game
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
