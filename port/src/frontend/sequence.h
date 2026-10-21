#pragma once
// A scripted front-end screen sequence (notes/frontend_spec.md §7.1): the
// logos, title, slide shows, wait screen, game over and ending are lists of
// steps played on the original's clocks (RetraceClock: 70 Hz retraces for
// fades and waits, 19 Hz ticks for slides, FLIs and the scroller), never by
// blocking. The sequence owns an "offscreen" 320x200 picture, the RAM
// palette that load_img writes (the screen palette) and the DAC palette
// that is actually shown; only fades, blank and FLI colour chunks change the
// DAC, as on the VGA.
//
// Keys: a step built after on_key(filter, label) reacts to a key press that
// passes the filter by abandoning the step and jumping to the label (or
// just to the next step). A press during a step without a filter is latched
// and seen by the next step that has one, like the original's key[] latch;
// presses from before the sequence started never count (fixes B6).

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "assets/fli.h"
#include "assets/game_data.h"
#include "assets/kpg.h"
#include "core/fade.h"
#include "core/image.h"
#include "core/palette.h"
#include "core/retrace_clock.h"
#include "core/scene.h"

namespace q {

class SoundBank;
class Sequence;

enum class KeyFilter {
    None,     // keys are latched for a later step
    Any,      // kbd_any_key: every key
    Confirm,  // the port's ending skip keys: Esc, Enter, Space (§8.2)
};
bool key_passes(KeyFilter f, Key k);

// A long-running step with its own logic (the story scroller).
class SequenceTask {
public:
    virtual ~SequenceTask() = default;
    virtual void begin(Sequence&) {}
    // Return false when the task is complete.
    virtual bool retrace(Sequence&) { return true; }
    virtual bool tick(Sequence&) { return true; }
    // Called when the task ends, normally or through a key.
    virtual void end(Sequence&) {}
};

class Sequence {
public:
    explicit Sequence(const GameData& data, SoundBank* sound = nullptr);
    Sequence(const Sequence&) = delete;
    Sequence& operator=(const Sequence&) = delete;

    // ---- building
    Sequence& label(const std::string& name);
    Sequence& blank();                                      // dac_blank_range(0, 256): DAC black at once
    Sequence& image(const std::string& file);               // load_img: picture and RAM palette (DAC untouched)
    Sequence& clear();                                      // offscreen = colour 0
    Sequence& fade_in();                                    // pal_fade_in(RAM palette)
    Sequence& fade_out();                                   // pal_fade_out(RAM palette)
    Sequence& wait_retraces(int n);                         // wait_frames(n)
    Sequence& wait_ticks(int n);
    Sequence& mark_ticks();                                 // timer_ticks = 0
    Sequence& wait_ticks_since_mark(int n);
    Sequence& wait_key();                                   // "press any key": a fresh press
    Sequence& clear_keys();                                 // forget a latched press
    // voc_play_stream + voc_wait_done; without sound wait_frames(silent_retraces).
    Sequence& voc(const std::string& file, int silent_retraces);
    Sequence& sound(int id);                                // sound_play(id)
    // An FLI played `loops` times at max(1, speed*18/60) ticks per frame,
    // optionally with a streamed VOC (fli_play_with_voc 0x4b4e3). Afterwards
    // the RAM palette is the FLI's (also when abandoned by a key).
    Sequence& fli(const std::string& file, int loops, const std::string& voc = {});
    // play_kpg 0x24f3c: a KPG door animation over the current picture, 4
    // retraces before the first delta, after each and after the last (136
    // retraces for the 32 deltas of a bay door). Keys are not read.
    Sequence& kpg(const std::string& file);
    Sequence& task(std::unique_ptr<SequenceTask> t);
    Sequence& call(std::function<void(Sequence&)> fn);
    Sequence& jump(const std::string& label);
    Sequence& finish(int result);                           // ends the sequence with a result
    Sequence& on_key(KeyFilter filter, const std::string& label = {});
    Sequence& no_key() { return on_key(KeyFilter::None); }

    // ---- running
    void key_down(Key k);
    void update(double dt);
    bool done() const { return done_; }
    int result() const { return result_; }
    void render(Indexed8& out, Palette& pal) const;

    // ---- state for steps, tasks and callbacks
    Indexed8& screen() { return screen_; }
    const Indexed8& screen() const { return screen_; }
    Palette& palette() { return pal_; }   // the RAM ("screen") palette
    Palette& dac() { return dac_; }       // what is shown
    const GameData& data() const { return data_; }
    SoundBank* sound_bank() const { return sound_; }
    int retraces() const { return retraces_; }  // elapsed, for tests
    int ticks() const { return ticks_; }
    const std::string& current_label() const { return last_label_; }

private:
    enum class Kind {
        Label, Blank, Image, Clear, FadeIn, FadeOut, WaitRetraces, WaitTicks, MarkTicks, WaitSinceMark,
        WaitKey, ClearKeys, Voc, Sound, Fli, Kpg, Task, Call, Jump, Finish
    };
    struct Step {
        Kind kind = Kind::Label;
        std::string name, voc;
        int n = 0;
        KeyFilter filter = KeyFilter::None;
        std::string key_label;
        std::unique_ptr<SequenceTask> task;
        std::function<void(Sequence&)> fn;
    };
    static Step mk(Kind k, const std::string& name = {}, const std::string& voc = {});
    Sequence& add(Step s);
    void run();                       // enters instant steps until one waits
    bool enter(Step& s);              // true if the step completed at once
    void finish_step(bool aborted);   // the current step's clean-up, then the next step
    void goto_label(const std::string& label);
    void on_retrace();
    void on_tick();
    void take_key(Key k);
    bool fli_frame();                 // decodes the next FLI frame; false at the end

    const GameData& data_;
    SoundBank* sound_;
    std::vector<Step> steps_;
    KeyFilter build_filter_ = KeyFilter::None;
    std::string build_key_label_;

    RetraceClock clock_;
    size_t pc_ = 0;
    bool entered_ = false, done_ = false;
    int result_ = 0;
    std::optional<Key> latched_;
    Indexed8 screen_{kScreenW, kScreenH};
    Palette pal_, dac_;
    FadeRunner fade_;
    int left_ = 0;      // retraces/ticks left in a wait
    int mark_ = 0;
    int retraces_ = 0, ticks_ = 0;
    std::string last_label_;
    // FLI state
    std::unique_ptr<FliDecoder> fli_;
    Indexed8 fli_frame_{kScreenW, kScreenH};
    Palette fli_pal_;
    int fli_loops_left_ = 0;
    bool fli_voc_ = false;
    // KPG state
    std::vector<Indexed8> kpg_frames_;
    size_t kpg_pos_ = 0;
};

}  // namespace q
