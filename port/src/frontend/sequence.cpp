#include "frontend/sequence.h"

#include <cmath>
#include <stdexcept>

#include "assets/img.h"
#include "audio/sound_bank.h"

namespace q {

bool key_passes(KeyFilter f, Key k) {
    switch (f) {
        case KeyFilter::None: return false;
        case KeyFilter::Any: return true;
        case KeyFilter::Confirm: return k == Key::Escape || k == Key::Enter || k == Key::Space;
    }
    return false;
}

Sequence::Sequence(const GameData& data, SoundBank* sound) : data_(data), sound_(sound) {}

Sequence::Step Sequence::mk(Kind k, const std::string& name, const std::string& voc) {
    Step s;
    s.kind = k;
    s.name = name;
    s.voc = voc;
    return s;
}

Sequence& Sequence::add(Step s) {
    s.filter = build_filter_;
    s.key_label = build_key_label_;
    steps_.push_back(std::move(s));
    return *this;
}

Sequence& Sequence::label(const std::string& name) { return add(mk(Kind::Label, name)); }
Sequence& Sequence::blank() { return add(mk(Kind::Blank)); }
Sequence& Sequence::image(const std::string& file) { return add(mk(Kind::Image, file)); }
Sequence& Sequence::clear() { return add(mk(Kind::Clear)); }
Sequence& Sequence::fade_in() { return add(mk(Kind::FadeIn)); }
Sequence& Sequence::fade_out() { return add(mk(Kind::FadeOut)); }
Sequence& Sequence::mark_ticks() { return add(mk(Kind::MarkTicks)); }
Sequence& Sequence::wait_key() { return add(mk(Kind::WaitKey)); }
Sequence& Sequence::clear_keys() { return add(mk(Kind::ClearKeys)); }
Sequence& Sequence::jump(const std::string& label) { return add(mk(Kind::Jump, label)); }

Sequence& Sequence::wait_retraces(int n) {
    Step s = mk(Kind::WaitRetraces);
    s.n = n;
    return add(std::move(s));
}

Sequence& Sequence::wait_ticks(int n) {
    Step s = mk(Kind::WaitTicks);
    s.n = n;
    return add(std::move(s));
}

Sequence& Sequence::wait_ticks_since_mark(int n) {
    Step s = mk(Kind::WaitSinceMark);
    s.n = n;
    return add(std::move(s));
}

Sequence& Sequence::voc(const std::string& file, int silent_retraces) {
    Step s = mk(Kind::Voc, file);
    s.n = silent_retraces;
    return add(std::move(s));
}

Sequence& Sequence::sound(int id) {
    Step s = mk(Kind::Sound);
    s.n = id;
    return add(std::move(s));
}

Sequence& Sequence::fli(const std::string& file, int loops, const std::string& voc) {
    Step s = mk(Kind::Fli, file, voc);
    s.n = loops;
    return add(std::move(s));
}

Sequence& Sequence::kpg(const std::string& file) { return add(mk(Kind::Kpg, file)); }

Sequence& Sequence::task(std::unique_ptr<SequenceTask> t) {
    Step s = mk(Kind::Task);
    s.task = std::move(t);
    return add(std::move(s));
}

Sequence& Sequence::call(std::function<void(Sequence&)> fn) {
    Step s = mk(Kind::Call);
    s.fn = std::move(fn);
    return add(std::move(s));
}

Sequence& Sequence::finish(int result) {
    Step s = mk(Kind::Finish);
    s.n = result;
    return add(std::move(s));
}

Sequence& Sequence::on_key(KeyFilter filter, const std::string& label) {
    build_filter_ = filter;
    build_key_label_ = label;
    return *this;
}

void Sequence::goto_label(const std::string& label) {
    for (size_t i = 0; i < steps_.size(); ++i) {
        if (steps_[i].kind == Kind::Label && steps_[i].name == label) {
            pc_ = i;
            entered_ = false;
            return;
        }
    }
    throw std::logic_error("Sequence: no label " + label);
}

bool Sequence::fli_frame() {
    if (!fli_ || !fli_->next(fli_frame_, fli_pal_)) return false;
    dac_ = fli_pal_;  // COLOR chunks write the DAC directly
    return true;
}

// Returns true if the step completed at once (pc_ already moved on).
bool Sequence::enter(Step& s) {
    auto next = [&] {
        ++pc_;
        entered_ = false;
        return true;
    };
    switch (s.kind) {
        case Kind::Label: last_label_ = s.name; return next();
        case Kind::Blank: dac_.vga.fill(0); return next();
        case Kind::Image:
            if (data_.exists(s.name)) {
                ImgFile img = decode_img(data_.read(s.name));
                screen_ = std::move(img.pixels);
                pal_ = img.palette;
            } else {
                screen_.clear();
            }
            return next();
        case Kind::Clear: screen_.clear(); return next();
        case Kind::FadeIn:
        case Kind::FadeOut:
            if (s.kind == Kind::FadeIn) fade_.start_in(pal_);
            else fade_.start_out(pal_);
            dac_ = fade_.shown();
            if (!fade_.active()) return next();
            return false;
        case Kind::WaitRetraces:
        case Kind::WaitTicks:
            left_ = s.n;
            if (left_ <= 0) return next();
            return false;
        case Kind::MarkTicks: mark_ = ticks_; return next();
        case Kind::WaitSinceMark:
            if (ticks_ - mark_ >= s.n) return next();
            return false;
        case Kind::WaitKey: return false;
        case Kind::ClearKeys: latched_.reset(); return next();
        case Kind::Voc: {
            const double secs = sound_ ? sound_->play_stream(s.name) : 0.0;
            left_ = secs > 0 ? static_cast<int>(std::ceil(secs * RetraceClock::kRetraceHz)) : s.n;
            if (left_ <= 0) return next();
            return false;
        }
        case Kind::Sound:
            if (sound_) sound_->play(s.n);
            return next();
        case Kind::Fli:
            fli_.reset();
            if (!data_.exists(s.name)) return next();
            fli_ = std::make_unique<FliDecoder>(data_.read(s.name));
            fli_pal_ = pal_;
            fli_loops_left_ = s.n;
            fli_voc_ = !s.voc.empty() && sound_;
            if (fli_voc_) sound_->play_stream(s.voc);
            if (fli_loops_left_ <= 0 || !fli_frame()) {
                finish_step(false);
                return true;
            }
            left_ = fli_->ticks_per_frame();
            return false;
        case Kind::Kpg:
            kpg_frames_.clear();
            kpg_pos_ = 0;
            if (data_.exists(s.name)) kpg_frames_ = decode_kpg(screen_, data_.read(s.name));
            // The base image on all pages, then 4 retraces and 4 more for the first delta.
            left_ = kpg_frames_.size() > 1 ? 2 * kKpgRetracesPerFrame : kKpgRetracesPerFrame;
            return false;
        case Kind::Task:
            s.task->begin(*this);
            return false;
        case Kind::Call:
            s.fn(*this);
            return next();
        case Kind::Jump: goto_label(s.name); return true;
        case Kind::Finish:
            done_ = true;
            result_ = s.n;
            return true;
    }
    return next();
}

void Sequence::finish_step(bool aborted) {
    Step& s = steps_[pc_];
    switch (s.kind) {
        case Kind::Fli:
            if (fli_voc_ && sound_) sound_->stop_stream();  // voc_stream_close
            fli_voc_ = false;
            if (fli_) screen_ = fli_frame_;  // offscreen holds the last decoded frame
            pal_ = fli_pal_;                 // screen palette = FLI palette
            fli_.reset();
            break;
        case Kind::Voc:
            if (aborted && sound_) sound_->stop_stream();
            break;
        case Kind::Kpg: kpg_frames_.clear(); break;
        case Kind::Task: s.task->end(*this); break;
        default: break;
    }
    ++pc_;
    entered_ = false;
    if (aborted && !s.key_label.empty()) goto_label(s.key_label);
}

void Sequence::take_key(Key k) {
    if (done_ || pc_ >= steps_.size() || !entered_) {
        latched_ = k;
        return;
    }
    Step& s = steps_[pc_];
    if (s.kind == Kind::WaitKey) {
        finish_step(false);
    } else if (key_passes(s.filter, k)) {
        finish_step(true);
    } else if (s.filter == KeyFilter::None) {
        latched_ = k;
    }
}

void Sequence::run() {
    for (int guard = 0; guard < 100000 && !done_; ++guard) {
        if (pc_ >= steps_.size()) {
            done_ = true;
            break;
        }
        if (entered_) break;
        entered_ = true;
        if (enter(steps_[pc_])) continue;
        Step& s = steps_[pc_];
        if (latched_ && (s.kind == Kind::WaitKey || s.filter != KeyFilter::None)) {
            const Key k = *latched_;
            latched_.reset();
            take_key(k);
            continue;
        }
        break;
    }
}

void Sequence::key_down(Key k) {
    if (done_) return;
    run();
    take_key(k);
    run();
}

void Sequence::on_retrace() {
    ++retraces_;
    if (done_ || !entered_ || pc_ >= steps_.size()) return;
    Step& s = steps_[pc_];
    bool complete = false;
    switch (s.kind) {
        case Kind::FadeIn:
        case Kind::FadeOut:
            fade_.retrace();
            dac_ = fade_.shown();
            complete = !fade_.active();
            break;
        case Kind::WaitRetraces:
        case Kind::Voc: complete = --left_ <= 0; break;
        case Kind::Kpg:
            if (--left_ > 0) break;
            if (kpg_pos_ + 1 < kpg_frames_.size()) {  // ModeX_PageFlip: the next frame shows
                screen_ = kpg_frames_[++kpg_pos_];
                left_ = kKpgRetracesPerFrame;
            } else {
                complete = true;
            }
            break;
        case Kind::Task: complete = !s.task->retrace(*this); break;
        default: break;
    }
    if (complete) finish_step(false);
}

void Sequence::on_tick() {
    ++ticks_;
    if (done_ || !entered_ || pc_ >= steps_.size()) return;
    Step& s = steps_[pc_];
    bool complete = false;
    switch (s.kind) {
        case Kind::WaitTicks: complete = --left_ <= 0; break;
        case Kind::WaitSinceMark: complete = ticks_ - mark_ >= s.n; break;
        case Kind::Fli:
            if (--left_ > 0) break;
            screen_ = fli_frame_;  // ModeX_PageFlip
            left_ = fli_->ticks_per_frame();
            if (!fli_frame()) {
                if (--fli_loops_left_ > 0) {
                    fli_->rewind();
                    complete = !fli_frame();
                } else {
                    complete = true;
                }
            }
            break;
        case Kind::Task: complete = !s.task->tick(*this); break;
        default: break;
    }
    if (complete) finish_step(false);
}

void Sequence::update(double dt) {
    run();
    clock_.advance(dt, [&](bool retrace, bool tick) {
        if (done_) return;
        if (tick) on_tick();
        if (retrace) on_retrace();
        run();
    });
}

void Sequence::render(Indexed8& out, Palette& pal) const {
    out = screen_;
    pal = dac_;
}

}  // namespace q
