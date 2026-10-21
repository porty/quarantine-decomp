#pragma once
// The front end's fixed screen scripts (notes/frontend_spec.md §1, §4.3,
// §4.5, §6) as Sequence steps. The original's blocking loops become steps
// on the retrace/tick clocks; the port's skip keys are §8.2's.

#include <functional>
#include <memory>
#include <string>

#include "assets/spr.h"
#include "frontend/sequence.h"

namespace q {

// Sequence results.
enum ScriptResult : int {
    kToMenu = 1,      // the attract loop ended (a key during the title), game over, the ending
    kLevelReady = 2,  // the level (re)start finished
};

// game_main's start-up and attract loop (§1): the GameTek and IEGLOW logos
// (any key skips to the title, a port convenience), then forever: TITLE.FLI
// with QTITLE.VOC (a key leaves the loop: fade out, kToMenu), slide show 0
// (a key returns to the title), INTRO.FLI (a key ends the FLI only) and the
// prologue scroller (a key returns to the title).
void build_attract(Sequence& seq, std::shared_ptr<const SpriteBank> font, const std::string& prologue,
                   bool logos = true);

// slideshow(n) 0x2adfc for show 0 (attract) or 1 (ending, without ENDSS4,
// which build_ending shows as the epilogue's background). A key during a
// show-0 slide fades out and jumps to `abort_label`.
void build_slideshow(Sequence& seq, int show, const std::string& abort_label);

// Game over (§4.3): from the current picture (the caller sets it) fade
// out, FOLDERF5 for 120 retraces, FOLDERF6 with the stamp, 20 retraces, a
// fresh key, fade out; kToMenu.
void build_game_over(Sequence& seq);

// Level (re)start (§4.5): WAIT.IMG faded in, `load` (the level), WAIT faded
// out; kLevelReady. The driving screen then fades the zone palette in.
void build_level_start(Sequence& seq, std::function<void()> load);

// play_ending 0x10918 (§6): END.FLI, ENDSS2 and ENDSS3, the epilogue over
// ENDSS4, CRED1..4; kToMenu. Esc, Enter or Space skips the current piece
// (§8.2); the original cannot skip anything here.
void build_ending(Sequence& seq, std::shared_ptr<const SpriteBank> font, const std::string& epilogue);

// FONT.SPR in linear order (the scroller and the centre-screen messages).
std::shared_ptr<const SpriteBank> load_story_font(const GameData& data);

}  // namespace q
