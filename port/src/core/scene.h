#pragma once
// A screen of the game (asset viewer, city viewer, later menus and gameplay).
// Scenes see engine-level keys only; the platform layer maps real input.

#include <bitset>
#include <string>

#include "core/image.h"
#include "core/palette.h"

namespace q {

class SoundBank;

enum class Key {
    Left, Right, Up, Down, PageUp, PageDown, Tab, Space, Shift,
    W, A, S, D, Q, E, R, F, Z, X,
    Num1, Num2, Num3, Num4, Num5, Num6,
    F1, F2, F3, F5, F6, F7,
    Alt, Ctrl, Enter, M, B, Y, N, T, Escape, Backspace,
    P, C, F4,
    Count
};

struct KeyState {
    std::bitset<static_cast<size_t>(Key::Count)> down;
    bool held(Key k) const { return down[static_cast<size_t>(k)]; }
};

class Scene {
public:
    virtual ~Scene() = default;
    virtual void key_down(Key) {}
    // Printable characters typed (letters upper-cased), for text entry.
    virtual void char_input(char) {}
    // Esc normally quits the program; a scene showing a game screen that uses
    // Esc (the overview map, the exit terminal) takes it instead.
    virtual bool captures_escape() const { return false; }
    virtual void update(const KeyState&, double /*dt_seconds*/) {}
    virtual void render(Indexed8& screen, Palette& palette) = 0;
    virtual std::string caption() const { return {}; }
    // Called when another scene becomes active (stop loops, etc.).
    virtual void leave() {}

    void attach_sound(SoundBank* s) { sound_ = s; }

protected:
    SoundBank* sound_ = nullptr;  // may be null (no audio)
};

}  // namespace q
