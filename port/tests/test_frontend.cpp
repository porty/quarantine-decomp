// Front end (notes/frontend_spec.md): clocks, fades, sequences, menus,
// the story scroller and the configuration file. Text from the user's files
// is checked by counts and structure only.

#include <filesystem>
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
