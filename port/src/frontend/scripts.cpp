#include "frontend/scripts.h"

#include "frontend/story_scroller.h"

namespace q {
namespace {

constexpr int kSoundStamp = 13;  // STAMP.VOC
const char* const kSlides[7] = {"drakess4.img", "drakess2.img", "drakess3.img", "drakess6.img",  // table 0x864bc
                                "endss2.img",   "endss3.img",   "endss4.img"};
constexpr int kShowRange[2][2] = {{0, 4}, {4, 7}};  // 0x864d8
const char* const kCredits[4] = {"cred1.img", "cred2.img", "cred3.img", "cred4.img"};  // 0x83c24

}  // namespace

std::shared_ptr<const SpriteBank> load_story_font(const GameData& data) {
    auto f = std::make_shared<SpriteBank>();
    if (data.exists("font.spr")) *f = decode_spr(data.read("font.spr"), PixelOrder::Linear);
    return f;
}

void build_slideshow(Sequence& seq, int show, const std::string& abort_label) {
    seq.no_key().fade_out();  // pal_fade_out(screen palette); ModeX_DisableSplitHUD
    const int first = kShowRange[show][0], end = show == 1 ? 6 : kShowRange[show][1];
    for (int i = first; i < end; ++i) {
        const std::string out = "slide_out_" + std::to_string(i);
        seq.mark_ticks().image(kSlides[i]).fade_in();  // timer_ticks = 0 before the load
        // A key during the fade-in is latched and seen by the hold loop.
        if (show == 0) seq.on_key(KeyFilter::Any, abort_label);
        else seq.on_key(KeyFilter::Confirm, out);  // port: skip this slide (§8.2)
        // held twice when timer_ticks > 18: 38 ticks, the fade-in included
        seq.wait_ticks_since_mark(38).no_key().label(out).fade_out();
    }
}

void build_attract(Sequence& seq, std::shared_ptr<const SpriteBank> font, const std::string& prologue, bool logos) {
    seq.blank();
    if (logos) {
        // show_gametek_logo 0x2aff4 / show_ieglow_logo 0x2b084; the
        // original reads no keys here, the port lets any key skip (§8.2).
        seq.on_key(KeyFilter::Any, "title");
        seq.image("gametek.img").fade_in().voc("explo1.voc", 180).fade_out();
        seq.blank().image("ieglow.img").fade_in().voc("hypno.voc", 180).fade_out();
        seq.no_key();
    }
    // play_title_fli 0x2b0fc: the DAC is black, the FLI's palette cuts in.
    seq.label("title").blank().clear();
    seq.on_key(KeyFilter::Any, "menu").fli("title.fli", 4, "qtitle.voc").no_key();
    build_slideshow(seq, 0, "slides_abort");
    seq.jump("story");
    seq.label("slides_abort").fade_out().jump("title");
    // story_scroller(0) 0x4a210: INTRO.FLI (a key ends only the FLI), then the prologue.
    seq.label("story").on_key(KeyFilter::Any).fli("intro.fli", 1);
    seq.on_key(KeyFilter::Any).task(std::make_unique<StoryScroller>(font, prologue, 0)).no_key();
    seq.fade_out().jump("title");
    seq.label("menu").fade_out().finish(kToMenu);
}

void build_game_over(Sequence& seq) {
    // sound_engine_stop and the game palette fade-out: the caller's picture.
    seq.clear_keys().fade_out();
    seq.image("folderf5.img").fade_in().wait_retraces(120);
    seq.image("folderf6.img").sound(kSoundStamp).wait_retraces(20);  // same palette, no fade
    seq.wait_key().fade_out().finish(kToMenu);
}

void build_level_start(Sequence& seq, std::function<void()> load) {
    // show_wait_screen 0x2c198; level_load; level_start's pal_fade_out.
    seq.image("wait.img").fade_in();
    seq.call([load = std::move(load)](Sequence&) { load(); });
    seq.fade_out().finish(kLevelReady);
}

void build_ending(Sequence& seq, std::shared_ptr<const SpriteBank> font, const std::string& epilogue) {
    // The caller fades the game palette out first.
    seq.blank().clear().on_key(KeyFilter::Confirm).fli("end.fli", 1).no_key();
    build_slideshow(seq, 1, {});
    // ENDSS4 is faded in and stays as the epilogue's background.
    seq.image(kSlides[6]).fade_in().on_key(KeyFilter::Confirm, "epilogue_out");
    seq.task(std::make_unique<StoryScroller>(font, epilogue, 1)).no_key();
    seq.label("epilogue_out").fade_out();
    for (int i = 0; i < 4; ++i) {
        const std::string out = "credit_out_" + std::to_string(i);
        seq.image(kCredits[i]).fade_in().on_key(KeyFilter::Confirm, out).wait_retraces(300).no_key();
        seq.label(out).fade_out();
    }
    seq.finish(kToMenu);
}

}  // namespace q
