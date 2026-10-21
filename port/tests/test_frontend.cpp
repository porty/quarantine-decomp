// Front end (notes/frontend_spec.md): clocks, fades, sequences, menus,
// the story scroller and the configuration file. Text from the user's files
// is checked by counts and structure only.

#include <algorithm>
#include <filesystem>
#include <tuple>
#include <memory>

#include "assets/game_data.h"
#include "audio/mixer.h"
#include "audio/sound_bank.h"
#include "core/config.h"
#include "core/fade.h"
#include "core/retrace_clock.h"
#include "frontend/sequence.h"
#include "test.h"

namespace {

std::unique_ptr<q::GameData> open_data() {
    std::string dir = qtest::data_dir();
    if (dir.empty() || !std::filesystem::is_directory(dir)) SKIP("QUARANTINE_DATA not set");
    return std::make_unique<q::GameData>(dir);
}

q::Palette flat(uint8_t v) {
    q::Palette p;
    p.vga.fill(v);
    return p;
}

// Steps a sequence in 1/1330 s slices until it ends or `seconds` pass.
void run_for(q::Sequence& s, double seconds) {
    const double dt = 1.0 / q::RetraceClock::kUnitsPerSecond;
    for (double t = 0; t < seconds && !s.done(); t += dt) s.update(dt);
}

}  // namespace

TEST("retrace clock: 70 retraces and 19 ticks per second, in any slicing") {
    q::RetraceClock c;
    auto n = c.advance(1.0);
    CHECK_EQ(n.retraces, 70);
    CHECK_EQ(n.ticks, 19);
    q::RetraceClock d;
    int r = 0, t = 0;
    for (int i = 0; i < 1330 * 2; ++i) {
        auto m = d.advance(1.0 / 1330);
        r += m.retraces;
        t += m.ticks;
    }
    CHECK(r >= 139 && r <= 140);
    CHECK(t >= 37 && t <= 38);
    q::RetraceClock e;
    CHECK_EQ(e.advance(1.0 / 70).retraces, 1);
    CHECK_EQ(e.advance(0.0).retraces, 0);
}

TEST("palette fade: 63 takes 7 steps, 62 takes 14, fade out mirrors it") {
    for (auto [v, steps] : {std::pair<int, int>{63, 7}, {62, 14}, {9, 1}, {8, 8}, {0, 0}}) {
        q::PaletteFade f;
        f.start_in(flat(static_cast<uint8_t>(v)));
        int n = 0;
        while (f.step()) ++n;
        CHECK_EQ(n, steps);
        CHECK_EQ(+f.current().vga[5], v);
        q::PaletteFade o;
        o.start_out(flat(static_cast<uint8_t>(v)));
        int m = 0;
        while (o.step()) ++m;
        CHECK_EQ(m, steps);
        CHECK_EQ(+o.current().vga[5], 0);
    }
    // The "fast then creeping" shape: 62 -> 9, 18, .., 54, then 55, 56, ...
    q::PaletteFade f;
    f.start_in(flat(62));
    for (int i = 0; i < 6; ++i) f.step();
    CHECK_EQ(+f.current().vga[0], 54);
    f.step();
    CHECK_EQ(+f.current().vga[0], 55);
}

TEST("fade runner: two retraces per step, the first shown after two") {
    q::FadeRunner r;
    r.start_in(flat(63));
    CHECK(r.active());
    CHECK_EQ(+r.shown().vga[0], 0);
    int retraces = 0;
    while (r.active()) {
        r.retrace();
        ++retraces;
        if (retraces == 1) CHECK_EQ(+r.shown().vga[0], 0);
        if (retraces == 2) CHECK_EQ(+r.shown().vga[0], 9);
    }
    CHECK_EQ(retraces, 14);
    CHECK_EQ(+r.shown().vga[0], 63);
    r.start_out(flat(62));
    retraces = 0;
    while (r.active()) { r.retrace(); ++retraces; }
    CHECK_EQ(retraces, 28);  // the worst case: 14 steps, 0.4 s
}

TEST("config: defaults, sections, key bindings, bad values and comments") {
    q::Config d = q::parse_config("");
    CHECK(!d.fullscreen);
    CHECK(!d.square_pixels);
    CHECK_EQ(d.scale, 3);
    CHECK(!d.skip_intro);
    CHECK(d.key_name("accelerate") == "Up");
    CHECK(d.key_name("fire") == "Left Ctrl");
    CHECK(d.key_name("nonsense").empty());
    CHECK(d.warnings.empty());

    q::Config c = q::parse_config(
        "; a comment\n[video]\r\nfullscreen = 1\naspect = 1:1  # square\nscale=5\n"
        "[keys]\naccelerate = W\nfire = Right Ctrl\nfly = F\nleft =\n"
        "[game]\nskip_intro = yes\n[sound]\nvolume = 3\n[video]\nscale = 99\naspect = 16:9\nbogus\n");
    CHECK(c.fullscreen);
    CHECK(c.square_pixels);
    CHECK_EQ(c.scale, 5);  // 99 is out of range and ignored
    CHECK(c.skip_intro);
    CHECK(c.key_name("accelerate") == "W");
    CHECK(c.key_name("fire") == "Right Ctrl");
    CHECK(c.key_name("left") == "Left");  // the empty value is rejected
    CHECK_EQ(c.keys.size(), size_t{2});
    // fly, left (empty), volume in [sound], scale 99, aspect 16:9, bogus
    CHECK_EQ(c.warnings.size(), size_t{6});
    // Every action has a default and an engine key; names are unique.
    for (size_t i = 0; i < q::kDriveActions.size(); ++i) {
        CHECK(!d.key_name(q::kDriveActions[i].name).empty());
        for (size_t j = i + 1; j < q::kDriveActions.size(); ++j)
            CHECK(std::string(q::kDriveActions[i].name) != q::kDriveActions[j].name);
    }
}

TEST("sequence: waits count retraces and ticks, fades cost two retraces a step") {
    auto data = open_data();
    q::Sequence s(*data);
    s.image("gametek.img").fade_in().wait_retraces(180).fade_out().finish(7);
    run_for(s, 10.0);
    CHECK(s.done());
    CHECK_EQ(s.result(), 7);
    // Two fades of at most 14 steps each around the 180-retrace wait.
    CHECK(s.retraces() > 180 + 2 * 6 && s.retraces() <= 180 + 2 * 28 + 1);
    q::Palette shown;
    q::Indexed8 out;
    s.render(out, shown);
    for (uint8_t v : shown.vga) CHECK_EQ(+v, 0);
}

TEST("sequence: keys jump to labels, are latched between steps, wait_key needs a press") {
    auto data = open_data();
    q::Sequence s(*data);
    s.on_key(q::KeyFilter::Any, "skipped").wait_retraces(1000).no_key()
        .wait_retraces(10)
        .on_key(q::KeyFilter::Confirm, "").wait_ticks(1000).no_key()
        .wait_key().finish(1)
        .label("skipped").finish(2);
    run_for(s, 0.5);
    CHECK(!s.done());
    s.key_down(q::Key::A);
    CHECK(s.done());
    CHECK_EQ(s.result(), 2);

    q::Sequence t(*data);
    t.wait_retraces(10).on_key(q::KeyFilter::Confirm, "").wait_ticks(1000).no_key().wait_key().finish(1);
    t.key_down(q::Key::A);  // during a step without a filter: latched, then rejected by Confirm
    run_for(t, 0.5);
    CHECK(!t.done());
    t.key_down(q::Key::Enter);  // skips the long wait only
    CHECK(!t.done());
    run_for(t, 2.0);
    CHECK(!t.done());  // still waiting for a key
    t.key_down(q::Key::Q);
    CHECK(t.done());
    CHECK_EQ(t.result(), 1);
}

TEST("sequence: slide hold is 38 ticks from before the load, fade-in included") {
    auto data = open_data();
    q::Sequence s(*data);
    s.mark_ticks().image("drakess4.img").fade_in().wait_ticks_since_mark(38).finish(0);
    run_for(s, 5.0);
    CHECK(s.done());
    CHECK_EQ(s.ticks(), 38);
}

TEST("sequence: TITLE.FLI loops four times at one tick per frame") {
    auto data = open_data();
    q::Mixer mixer(22050);
    q::SoundBank bank(*data, mixer);
    q::Sequence s(*data, &bank);
    s.clear().fli("title.fli", 4, "qtitle.voc").finish(0);
    run_for(s, 20.0);
    CHECK(s.done());
    CHECK_EQ(s.ticks(), 4 * 30);  // 30 frames, 19 fps: 6.3 s
    CHECK(!bank.stream_playing());  // voc_stream_close
    // The logo VOCs are streamed: the wait is the file's length.
    q::Sequence v(*data, &bank);
    v.voc("explo1.voc", 180).finish(0);
    run_for(v, 10.0);
    CHECK(v.retraces() >= 124 && v.retraces() <= 126);  // 1.78 s
    q::Sequence silent(*data);
    silent.voc("explo1.voc", 180).finish(0);
    run_for(silent, 10.0);
    CHECK_EQ(silent.retraces(), 180);  // sound off: wait_frames(180)
}

// ---------------------------------------------------------------------------
// Story scroller, menus and the game flow

#include "frontend/game_flow.h"
#include "frontend/options_menu.h"
#include "frontend/scripts.h"
#include "frontend/story_scroller.h"
#include "game/ui_text.h"

namespace {

void run_flow(q::GameFlow& f, double seconds, double dt = 1.0 / 70) {
    q::KeyState none;
    for (double t = 0; t < seconds; t += dt) f.update(none, dt);
}

template <class Pred>
bool run_until(q::GameFlow& f, Pred done, double max_seconds, double dt = 1.0 / 70) {
    q::KeyState none;
    for (double t = 0; t < max_seconds; t += dt) {
        if (done()) return true;
        f.update(none, dt);
    }
    return done();
}

}  // namespace

TEST("story scroller: 13-line window, the prologue ends after 687 steps, the epilogue after 345") {
    auto data = open_data();
    q::UiText ui = q::UiText::load(*data);
    if (!ui.from_exe) SKIP("SKIPIT.EXE not found");
    CHECK_EQ(std::count(ui.prologue.begin(), ui.prologue.end(), '\n'), 84);
    CHECK_EQ(std::count(ui.epilogue.begin(), ui.epilogue.end(), '\n'), 50);
    auto font = q::load_story_font(*data);
    CHECK_EQ(font->frames.size(), size_t{96});
    // The end becomes visible when the last line enters the 13-line window.
    CHECK(!q::story_draw_frame(*font, ui.prologue, 575, nullptr, nullptr));
    CHECK(q::story_draw_frame(*font, ui.prologue, 576, nullptr, nullptr));
    q::Palette pal;
    for (size_t i = 0; i < pal.vga.size(); ++i) pal.vga[i] = static_cast<uint8_t>((i * 7) % 40);
    for (auto [text, variant, steps] : {std::tuple<std::string, int, int>{ui.prologue, 0, 687}, {ui.epilogue, 1, 345}}) {
        q::Sequence seq(*data);
        seq.palette() = pal;
        q::StoryScroller s(font, text, variant);
        s.begin(seq);
        q::Indexed8 out;
        int n = 1;
        while (s.step(out)) ++n;
        CHECK_EQ(n, steps);
        CHECK_EQ(s.steps(), steps);
    }
    // Ink only brightens the band y 6..114.
    q::Sequence seq(*data);
    seq.image("endss4.img").finish(0);
    run_for(seq, 0.1);
    const q::Indexed8 bg = seq.screen();
    q::StoryScroller s(font, ui.prologue, 0);
    s.begin(seq);
    q::Indexed8 out;
    for (int i = 0; i < 200; ++i) s.step(out);  // the text starts below a few blank lines
    int changed = 0;
    for (int y = 0; y < q::kScreenH; ++y)
        for (int x = 0; x < q::kScreenW; ++x)
            if (out.at(x, y) != bg.at(x, y)) {
                CHECK(y >= 6 && y <= 114);
                ++changed;
            }
    CHECK(changed > 500);
}

TEST("story scroller: one step per 3 ticks inside a sequence") {
    auto data = open_data();
    auto font = q::load_story_font(*data);
    q::Sequence seq(*data);
    seq.task(std::make_unique<q::StoryScroller>(font, std::string("A\nB\n"), 1)).finish(0);
    run_for(seq, 60.0);
    CHECK(seq.done());
    // NUL visible from step 0: done counts 41 steps -> 41 * 3 ticks.
    CHECK_EQ(seq.ticks(), 41 * 3);
}

TEST("options menu: disabled items are skipped, Resume is the in-game default") {
    auto data = open_data();
    q::OptionsMenu fe(*data, nullptr, false);
    CHECK_EQ(fe.cursor(), int{q::OptionsMenu::NewGame});
    CHECK(!fe.enabled(q::OptionsMenu::Resume));
    CHECK(!fe.enabled(q::OptionsMenu::SaveGame));
    fe.key_down(q::Key::Down);
    CHECK_EQ(fe.cursor(), int{q::OptionsMenu::LoadGame});
    fe.key_down(q::Key::Down);
    CHECK_EQ(fe.cursor(), int{q::OptionsMenu::QuitGame});
    fe.key_down(q::Key::Down);
    CHECK_EQ(fe.cursor(), int{q::OptionsMenu::QuitGame});
    fe.key_down(q::Key::Up);
    fe.key_down(q::Key::Up);
    fe.key_down(q::Key::Up);
    CHECK_EQ(fe.cursor(), int{q::OptionsMenu::NewGame});

    q::OptionsMenu in(*data, nullptr, true);
    CHECK_EQ(in.cursor(), int{q::OptionsMenu::Resume});
    for (int i = 0; i < 3; ++i) in.key_down(q::Key::Down);
    CHECK_EQ(in.cursor(), int{q::OptionsMenu::QuitGame});
    in.key_down(q::Key::Up);
    CHECK_EQ(in.cursor(), int{q::OptionsMenu::SaveGame});
}

TEST("options menu: selections fade out first; Load and Save report at once") {
    auto data = open_data();
    q::OptionsMenu m(*data, nullptr, false);
    CHECK(m.fading());
    m.key_down(q::Key::Enter);  // ignored while fading in
    m.update(0.5);
    CHECK(!m.fading());
    CHECK_EQ(m.take_choice(), int{q::OptionsMenu::kNone});
    m.key_down(q::Key::Down);
    m.key_down(q::Key::Space);
    CHECK_EQ(m.take_choice(), int{q::OptionsMenu::LoadGame});
    CHECK(!m.fading());
    m.key_down(q::Key::Up);
    m.key_down(q::Key::Enter);
    CHECK(m.fading());
    CHECK_EQ(m.take_choice(), int{q::OptionsMenu::kNone});
    m.key_down(q::Key::Down);  // no input while fading out
    m.update(0.5);
    CHECK_EQ(m.take_choice(), int{q::OptionsMenu::NewGame});
    CHECK_EQ(m.cursor(), int{q::OptionsMenu::NewGame});
    q::Indexed8 s;
    q::Palette p;
    m.render(s, p);
    for (uint8_t v : p.vga) CHECK_EQ(+v, 0);
}

TEST("game flow: attract -> menu -> new game -> welcome -> drive -> menu -> resume") {
    auto data = open_data();
    q::GameFlow f(*data, nullptr, {});
    CHECK(f.phase() == q::GameFlow::Phase::Attract);
    run_flow(f, 1.0);
    f.key_down(q::Key::A);  // skips the logos to the title
    run_flow(f, 0.3);
    CHECK(f.sequence()->current_label() == "title");
    f.key_down(q::Key::Space);  // a key during TITLE.FLI ends the attract loop
    CHECK(run_until(f, [&] { return f.phase() == q::GameFlow::Phase::Menu; }, 2.0));
    CHECK(!f.menu()->in_game());
    run_flow(f, 0.5);
    f.key_down(q::Key::Enter);  // New Game
    CHECK(run_until(f, [&] { return f.phase() == q::GameFlow::Phase::Playing; }, 10.0));
    q::DriveScene* d = f.drive();
    CHECK(d != nullptr);
    CHECK_EQ(d->overlay(), 1);  // WELCOME TO QUARANTINE (§4.1)
    CHECK_EQ(d->player_state(), 0);
    CHECK_EQ(d->game().zone, 1);
    run_flow(f, 1.0);
    CHECK_EQ(d->player_state(), 0);  // waits for a key; the world runs on
    f.key_down(q::Key::Enter);
    CHECK_EQ(d->overlay(), 0);
    CHECK_EQ(d->player_state(), 1);  // intro camera: 25 values, 2 frames each
    run_flow(f, 1.0);
    CHECK_EQ(d->player_state(), 1);
    run_flow(f, 0.5);
    CHECK_EQ(d->player_state(), 2);
    CHECK(f.driving());
    f.key_down(q::Key::Escape);
    CHECK(run_until(f, [&] { return f.phase() == q::GameFlow::Phase::Menu; }, 2.0));
    CHECK(f.menu()->in_game());
    CHECK_EQ(f.menu()->cursor(), int{q::OptionsMenu::Resume});
    run_flow(f, 0.5);
    f.key_down(q::Key::Enter);
    CHECK(run_until(f, [&] { return f.phase() == q::GameFlow::Phase::Playing; }, 2.0));
    CHECK(f.drive() == d);
    CHECK(d->fading());
    run_flow(f, 0.5);
    CHECK(!d->fading());
}

TEST("game flow: pause freezes the game; dying shows GAME OVER, the folders, then the menu") {
    auto data = open_data();
    q::GameFlow::Options opt;
    opt.drive_city = 1;
    q::GameFlow f(*data, nullptr, opt);
    q::DriveScene* d = f.drive();
    CHECK(f.phase() == q::GameFlow::Phase::Playing);
    d->key_down(q::Key::Enter);
    run_flow(f, 2.0);
    CHECK_EQ(d->player_state(), 2);
    const int secs = d->game().game_seconds;
    f.key_down(q::Key::P);
    CHECK(d->paused());
    run_flow(f, 3.0);
    CHECK_EQ(d->game().game_seconds, secs);  // B5 fixed: the pause is not game time
    f.key_down(q::Key::X);
    CHECK(!d->paused());
    d->player().damage(100000);
    run_flow(f, 0.1);
    CHECK_EQ(d->player_state(), 3);
    CHECK_EQ(d->overlay(), 2);
    // 10 holes and 20 more counts, one per 3 frames, then 3 frames of state 4
    CHECK(run_until(f, [&] { return f.phase() == q::GameFlow::Phase::Transition; }, 4.0));
    CHECK(f.sequence() != nullptr);
    run_flow(f, 5.0);
    CHECK(f.phase() == q::GameFlow::Phase::Transition);  // FOLDERF6 waits for a key
    f.key_down(q::Key::Space);
    CHECK(run_until(f, [&] { return f.phase() == q::GameFlow::Phase::Menu; }, 2.0));
    CHECK(!f.menu()->in_game());
}

TEST("ending: the whole sequence runs about 1.5 minutes; Enter skips a piece, other keys do not") {
    auto data = open_data();
    q::UiText ui = q::UiText::load(*data);
    auto font = q::load_story_font(*data);
    q::Sequence s(*data);
    q::build_ending(s, font, ui.epilogue);
    run_for(s, 200.0);
    CHECK(s.done());
    CHECK_EQ(s.result(), int{q::kToMenu});
    const double secs = s.retraces() / 70.0;
    CHECK(secs > 80 && secs < 105);
    q::Sequence t(*data);
    q::build_ending(t, font, ui.epilogue);
    run_for(t, 2.0);
    t.key_down(q::Key::A);
    t.key_down(q::Key::Enter);  // ends END.FLI
    run_for(t, 0.6);
    CHECK(t.retraces() < 3 * 70);
    CHECK(!t.done());
}
