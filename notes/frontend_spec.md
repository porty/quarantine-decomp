# Quarantine front end: implementation spec

This covers everything outside the driving loop: the logos and attract sequence, the options menu, the
save/load menu (UI only), the in-game overlays, pause, game over, the level (re)start screens, the repair and
weapon bays with their shops, and the ending. Section 7 maps it onto the port, section 8 lists the modern
conveniences the owner approved, section 9 corrects earlier notes.

- Addresses are linear addresses in SKIPIT.EXE (code 0x10000+, data 0x80000+). "word X" is the s16 at X.
  Ghidra often shows word X as `DAT_(X-2)._2_2_` or `dword(X-2) >> 16`; the control flow below was checked
  against the disassembly (`tools/core_funcs.py dis`).
- New names: `tools/names_frontend.txt`. Related specs: `engine.md` §2 (startup, state machine, main loop),
  `images.md` §3 (KPG), `sprites.md` (SPR, planar vs linear), `driving_spec.md` §0 (player_state) and §6.1
  (bay doors), `cockpit_hud_spec.md` §5.3 (centre-screen messages), `fares_missions_spec.md` §4 (exit terminal,
  progression, game over), `text_audio.md` (GAME.ENC, BSTOCK.ENC, CD audio), `save_format_spec.md` (the save
  file layout, specced separately; not repeated here).
- Story and dialogue text is **not** copied here; it is identified by address and read from the player's
  SKIPIT.EXE at run time. Short UI labels (menu prompts, file names) are quoted.
- **GUESS** marks things not proven from code. **BUG** marks original behaviour a port must decide on.

---------------------------------------------------------------------------------------------------
## 0. Shared primitives

### 0.1 Clocks

| clock | rate | source |
|---|---|---|
| retrace | 70 Hz | `wait_vretrace` 0x35e98 (VGA mode 13h/Mode X vertical retrace) |
| tick | 19 Hz | `timer_tick_cb` 0x308fc, an SOS timer event registered at 0x13 Hz (`engine.md` §3). It increments `timer_ticks` (word 0x937ce) and `ticks_this_window` (word 0x937d4, read as `dword 0x937d2 >> 16`). |

Front-end screens use both: fades and `wait_frames` count retraces, the slide show, the FLI player and the
story scroller count ticks. `wait_frames(n)` 0x35434 = n × (`wait_vretrace`; 0x35eaa) = n/70 s.

### 0.2 Palettes

Two 768-byte 6-bit palette buffers are used throughout:

| buffer | name in this spec | holds |
|---|---|---|
| 0x92ac0 | screen palette | the palette of the last full-screen IMG/FLI (menus, slides, wait screen, bays). `load_img(name, buf, pal)` 0x33c3c writes the IMG palette (component >> 2) to `pal`. FLI players copy their final palette (0xa95f4) here. |
| 0x92dc0 | game palette | the zone palette while driving; the logos and FOLDERF5/F6 also use it. |

### 0.3 Fades (`pal_fade_in` 0x35204, `pal_fade_out` 0x35320)

Arguments: palette, first index, count (always 0, 256). Fade step = word 0x88c56 = **9** (never written).

```
fade_in(target):   cur = all 0
    repeat:
        changed = false
        for each component c:  d = target[c] - cur[c]
            if d > 0: cur[c] += (d < 9 ? 1 : 9); changed = true
        if !changed: break
        wait_vretrace; write first half of the DAC; wait_vretrace; write second half
fade_out(from):    cur = from
    repeat:
        for each component c:
            if cur[c] >= 9: cur[c] -= 9; changed
            elif cur[c] > 0: cur[c] -= 1; changed
        (same DAC write with two retraces)
```

So one fade step costs **2 retraces**. A component of 63 takes 7 steps, the worst case (e.g. 62: 6×9 then
8×1) takes 14 steps = 28 retraces = 0.4 s. A port should implement exactly this stepping (it is visible as
the characteristic "fast then creeping" fade) at one step per 2/70 s.

`dac_blank_range(0, 256)` 0x351b0 sets the DAC to black immediately (one retrace wait).

### 0.4 Keyboard

`kbd_isr` 0x2ca64 keeps `key[scancode]` (0x91458, 0x80 bytes): set on make, cleared on break. For a
scancode with the "once" flag (0x8fba0[sc] != 0) the key is set only on the first make until it is released
(latch 0x914d8). `kbd_arrows_autorepeat_off` 0x2ca24 sets the once flag for Up 0x48, Down 0x50, Left 0x4b and
Right 0x4d; `kbd_arrows_autorepeat_on` 0x2c9e4 clears them. Other keys follow the BIOS typematic repeat
(each repeat make sets `key[sc]` again).

`kbd_any_key` 0x2caf8 scans `key[0..0x7f]`, **clears the first set entry** and returns 1, else 0. It is the
"press any key" test everywhere. Consequences:
- Any key counts, modifiers included, and a key that is **still held** from before the screen counts too
  (its entry is still set, or set again by typematic repeat). **BUG** (B6): holding e.g. Up when the cab dies
  can skip the FOLDERF6 wait. The port should require a key press that started after the screen appeared.
- Screens that both call `kbd_any_key` and read specific keys can lose presses (B1, §2.3).

Menus also call `joy_poll_buttons_menu` 0x30604: with a joystick configured it turns stick up/down/left/right
into `key[0x48/0x50/0x4b/0x4d]` (with a 2-tick repeat guard) and, **GUESS**, the buttons into Enter. The port
maps gamepads separately (§8).

### 0.5 Sounds used by the front end

| id | file | used by |
|---|---|---|
| 5 | CLICKER.VOC | every menu cursor move and confirm, text entry keys |
| 13 | STAMP.VOC | FOLDERF6 "case closed" stamp |
| 15 | HORN.VOC | Enter while driving (not front end; listed because Enter is a menu key) |

Full-length VOCs are streamed, not taken from the 44-sample bank: `voc_play_stream(name)` 0x4b010 opens the
file, skips its 0x20-byte header, reads the rate from the time constant at offset 0x1e (rate =
1000000/(256−tc)) and plays the rest as raw 8-bit PCM; `voc_stream_service` 0x4b17c refills the double
buffer; `voc_wait_done` 0x4b27c spins until it ends; `voc_stream_close` 0x4b2cc stops it. With sound off
(`sound_enabled` 0xa9556 = 0) they do nothing.

| file | rate | length |
|---|---|---|
| EXPLO1.VOC | 11111 Hz | 1.78 s |
| HYPNO.VOC | 22222 Hz | 4.02 s |
| QTITLE.VOC | 11111 Hz | 5.31 s |

### 0.6 FLI playback

All FLIs are loaded whole (up to 1 500 000 bytes) into `[0x93318]`, decoded into `offscreen_buf`
(`[0x8c2f8]` = offscreen) and blitted to the back page; COLOR chunks write the DAC directly (no fade) and the
palette copy 0xa95f4. Per frame (`fli_play_frames*` 0x4b5a0 / 0x4b639 / 0x4b6ea):

```
read the 128-byte header (frames at +6, speed at +16)
ticks_this_window = 0
for f in 0 .. frames-1:                      // the ring frame is not played
    [voc variant: voc_stream_service()]
    fli_decode_frame
    [skippable variants: if kbd_any_key(): (voc variant: voc_stream_close) return 0]
    blit offscreen -> back page
    while ticks_this_window < speed*18/60: spin
    ticks_this_window = 0
    ModeX_PageFlip
return 1
```

All three shipped FLIs have speed 5 (5/70 s), so the delay is `5*18/60 = 1` tick: they play at **19 fps**,
not at the 14 fps the header asks for. The port's `FliDecoder::seconds_per_frame()` returns speed/70; the
front end must pace by ticks instead (`max(1, speed*18/60)` ticks per frame).

| FLI | frames | at 19 fps | player |
|---|---|---|---|
| TITLE.FLI | 30 | 1.58 s | `fli_play_with_voc` 0x4b4e3, skippable, with a streamed VOC |
| INTRO.FLI | 258 | 13.6 s | `fli_play_intro` 0x4b42f, skippable, starts CD music |
| END.FLI | 201 | 10.6 s | `fli_play_once` 0x4b398, **not** skippable |

---------------------------------------------------------------------------------------------------
## 1. Startup and attract sequence

`game_main` 0x1015c, after the hardware setup of `engine.md` §2 steps 1..12:

```
dac_blank_range(0, 256); word 0x864e2 = 0 (loaded-game flag); word 0x864e4 = 0 (next-zone flag)
if !copy_protection_check(): quit                          // 0x47c44; SKIPPED in the port (§8.1)
load_effect_sprites                                         // 0x2c328
show_gametek_logo; show_ieglow_logo
loop:
    if play_title_fli() == 0: break                         // a key during TITLE.FLI
    if slideshow(0) == 0: continue                          // a key during the slides: back to the title
    story_scroller(0)                                       // INTRO.FLI + prologue; then back to the title
pal_fade_out(screen palette)
zone = 1 (word 0x9391a); cam_pos = -1; reset_level_state; reset_player_inventory
options_menu(0)                                             // §2
```

The attract loop only ends through a key during TITLE.FLI. Unused by SKIPIT.EXE: TITLE.IMG, QCREDIT2.IMG and
CABINTRO.IMG (no references).

### 1.1 Logos (`show_gametek_logo` 0x2aff4, `show_ieglow_logo` 0x2b084)

```
[gametek only: word 0x88cbe = 1; view_ymax = 0xc6 — renderer view-window defaults, no visible effect here]
dac_blank_range(0, 256)
load_img("gametek.img" | "ieglow.img", offscreen, game palette 0x92dc0); blit to back page
pal_fade_in(game palette)
if sound: voc_play_stream("explo1.voc" | "hypno.voc"); voc_wait_done
else:     wait_frames(180)                                   // 2.57 s
pal_fade_out(game palette)
```

Neither checks the keyboard. Durations: GAMETEK fade-in + 1.78 s + fade-out; IEGLOW fade-in + 4.02 s + fade-out.
No page flip is needed: `blit_screenbuf_to_backpage` 0x3481e (despite its name) copies `offscreen_buf` to all
three Mode X pages. The same holds for every "load_img; blit; fade in" screen below (WAIT, FOLDERF5/F6,
CRED*). `blit_buf_to_backpage` 0x34b7a, used by the FLI player, menus and scroller, writes the back page only.

### 1.2 Title (`play_title_fli` 0x2b0fc)

`fli_play_with_voc("title.fli", "qtitle.voc", loops 4)`:

```
load TITLE.FLI; clear offscreen and blit it (black); voc_play_stream("qtitle.voc")
r = 1; repeat 4 times while r: r = fli_play_frames_voc()     // restarts at frame 1 each time
voc_stream_close; screen palette = FLI palette
return r                                                       // 0 = a key was pressed
```

4 × 30 frames = 6.3 s; the 5.3 s VOC ends about a second before the last loop. The palette comes from the
FLI's first-frame COLOR chunk, set directly (the DAC is black after the IEGLOW fade-out, so the title cuts in).

### 1.3 Slide show (`slideshow(n)` 0x2adfc)

Slide file table at 0x864bc (7 pointers) and a range table at 0x864d8 (`{first, end}` words per show):

| show | range | files |
|---|---|---|
| 0 (attract) | 0..3 | DRAKESS4, DRAKESS2, DRAKESS3, DRAKESS6 |
| 1 (ending) | 4..6 | ENDSS2, ENDSS3, ENDSS4 |

```
pal_fade_out(screen palette); ModeX_DisableSplitHUD
for i in first .. end-1:
    timer_ticks = 0
    load_img(slide[i], offscreen, screen palette); blit; page flip; pal_fade_in(screen palette)
    if n == 1 && i == 6: return 1                      // ENDSS4 stays up, not faded: the epilogue's background
    held = 0
    while held < 2:
        if timer_ticks > 18: held++; timer_ticks = 0    // i.e. every 19 ticks
        if n == 0 && kbd_any_key(): pal_fade_out(screen palette); return 0
    pal_fade_out(screen palette)
return 1
```

Each slide is up for 38 ticks = **2.0 s measured from just before the load**, so the fade-in is part of it;
then a fade-out. Only show 0 can be interrupted.

### 1.4 Story scroller (`story_scroller(n)` 0x4a210)

n = 0 is the prologue (attract), n = 1 the epilogue (ending, §6).

**Set-up.**
```
font = FONT.SPR loaded raw (linear pixel order) into [0x9331c]
if n == 0: fli_play_intro("intro.fli", loops 1)    // cd_music_start, then INTRO.FLI; return value ignored
pal = copy of screen palette                       // INTRO.FLI's last palette, or ENDSS4's for n == 1
background = copy of offscreen_buf                 // INTRO.FLI's last frame, or ENDSS4
kd_build_palette(pal)
for k in 0..3:                                    // four "glow" remap tables
    add = 40 - 11*k                               // +40, +29, +18, +7
    glow[k][c] = kd_nearest_colour(min(63, r+add), min(63, g+add), min(63, b+add), range 10) for c in 0..255
```
The tables live on the stack; pointers 0xa9268 (k=0), 0xa9260 (k=1), 0xa9264 (k=2), 0xa926c (k=3). The port
already has the nearest-colour search (`world/colormap.h` `PaletteTree::nearest`, range 10).

A key during INTRO.FLI only ends the FLI (the key is consumed); the scroller still runs and needs a second
key.

**Loop.** `scroll` starts at 0, `done` at 0:
```
t0 = ticks_this_window
repeat:
    wait until ticks_this_window - t0 >= 3; t0 = now              // one scroll step per 3 ticks
    offscreen = background
    if story_scroll_draw_frame(font, text, scroll): done++
    scroll++
    ModeX_PageFlip; blit offscreen -> back page                   // shown one flip later
    if n == 0: joy_poll_buttons_menu; if kbd_any_key(): break
until done > (n == 0 ? 110 : 40)
pal_fade_out(pal); cd_audio_stop
```

**Text.** n = 0: the prologue at **0x8b540** (2036 bytes, 84 lines); n = 1: the epilogue at **0x8bd35** (502
bytes, 50 lines). Plain NUL-terminated ASCII, lines separated by `\n`, at most 45 characters per line.
Characters below 0x20 are skipped when drawing. Read them from the exe at run time.

**`story_scroll_draw_frame(font, text, scroll)` 0x4a104:**
```
skip floor(scroll/8) lines; if the NUL is reached while skipping: return 1
y = 10 - (scroll & 7)
for 13 lines:
    w = sum of glyph widths of the line's chars >= 0x20      // glyph = char - 0x20
    x = 160 - w/2
    for each char >= 0x20 (NUL: return 1):
        story_draw_glyph(font, ch, x, y); x += width(ch)
    y += 8
return 0
```
So the first screen of text is visible immediately (lines 0..12 at y = 10..106) and scrolls up 1 pixel per
step. `done` starts counting on the first step where the NUL lies within the 13 drawn lines.

**`story_draw_glyph` 0x49fd0.** FONT.SPR has 96 glyphs, 7 rows high, ink colour **0x23** (`'#'`); other colours
in the glyph are ignored. For each glyph row at screen row y (no x clipping):

| y | effect on background pixels under ink |
|---|---|
| < 6 or > 114 | not drawn |
| 6..9, 111..114 | `glow[3]` (+7) |
| 10..13, 107..110 | `glow[2]` (+18) |
| 14..17, 103..106 | `glow[1]` (+29) |
| 18..102 | `glow[0]` (+40) |

The text brightens the picture beneath it and fades in at the bottom and out at the top of the 109-row band.

**Timing.** One step = 3 ticks = 0.158 s (6.3 px/s, a line every 1.26 s).
- Prologue: the NUL becomes visible at scroll 576; 111 more steps → 687 steps ≈ **108 s** (plus INTRO.FLI).
- Epilogue: (50 − 13 + 1) × 8 = 304, + 41 → 345 steps ≈ **54 s**, not skippable.

---------------------------------------------------------------------------------------------------
## 2. Options menu (`options_menu(in_game)` 0x2aa7c)

### 2.1 Layout

OPTION.IMG (320×200, its own palette into the screen palette) shows all five items in plain text; they are
never greyed out. OPTIONC.SPR (planar, 5 frames) holds the highlighted ("glowing") version of each item and is
drawn with `mx_blit_t` (colour 0 transparent) over the selected item only (`options_menu_draw` 0x2aba8):

| item | label | OPTIONC frame (w×h) | x | y (word 0x864b0 + 2·item) | enabled (word 0x8e880 + 2·item) |
|---|---|---|---|---|---|
| 0 | New Game | 0 (136×31) | 88 | 8 | always |
| 1 | Resume | 1 (96×30) | 88 | 48 | in game only |
| 2 | Load Game | 2 (136×36) | 88 | 82 | always |
| 3 | Save Game | 3 (136×35) | 88 | 122 | in game only |
| 4 | Quit Game | 4 (128×32) | 88 | 163 | always |

### 2.2 Flow

```
cursor (word 0x8e88c) = in_game ? 1 : 0; enabled[] as above; word 0x8e890 = in_game
load_img("option.img", offscreen, screen palette); kbd_arrows_autorepeat_off
OPTIONC.SPR raw into [0x9331c] (pointer [0x9339c])
blit; ModeX_DisableSplitHUD; draw highlight; flip; pal_fade_in(screen palette)
exit (word 0x8e892) = 0
while !exit:                                                     // no retrace wait: runs flat out
    if kbd_any_key(): timer_ticks = 0 else if timer_ticks > 17: timer_ticks = 0   // idle timer, unused
    blit OPTION.IMG; draw highlight; options_menu_input; flip
kbd_arrows_autorepeat_on
```

### 2.3 Keys (`options_menu_input` 0x2ac00)

| key | action |
|---|---|
| Up (0x48) | cursor−1 (clamped at 0), repeated while the item is disabled; sound 5 if it moved |
| Down (0x50) | cursor+1 (clamped at 4), repeated while disabled; sound 5 if it moved |
| Enter (0x1c) or Space (0x39) | `options_menu_select` |

There is no Esc: in game, Resume is the way back. Up/Down do not repeat while held (once flags).

**BUG** (B1): the loop calls `kbd_any_key` (which clears the first set key) before `options_menu_input`
reads Up/Down/Enter, so a press that arrives before the `kbd_any_key` call of an iteration is eaten. Most
presses arrive during the long blit and survive, but some are lost. The port does not reproduce this.

### 2.4 Selection (`options_menu_select` 0x2ad04)

| item | action |
|---|---|
| 0 New Game | pal_fade_out(screen palette); zone = 1; cam_pos = −1; `reset_level_state`; `reset_player_inventory`; exit; `game_state` = 3 |
| 1 Resume | `sound_engine_loop`; `options_resume_game` 0x2aefc (below); exit |
| 2 Load Game | `save_load_menu(1)`; if it returns 1: word 0x864e2 = 1 (start paused), `game_state` = 3, exit. Otherwise stay in the menu (the save/load menu redrew OPTION.IMG). |
| 3 Save Game | `save_load_menu(0)`; stay in the menu |
| 4 Quit Game | game palette = screen palette (so the shutdown fade uses the menu's); `game_state` = 0; exit |

`options_resume_game` 0x2aefc rebuilds the driving screen: fade out; read KEMOMAP1.ZZZ's palette into the
screen palette (the porthole/map palette); clear the HUD page; redraw the passenger portrait if one is aboard;
`load_cab_screen`; `load_passenger_sprites`; `cockpit_draw_porthole`; `build_view_mask_spans(2)`;
`hud_reset_caches`; `hud_reset_target_caches`; `ModeX_ReenableSplitHUD`; `render_three_frames`;
`pal_fade_in(game palette)`. In the port: return to the DriveScene, whose renderer redraws everything, with a
fade-in of the zone palette.

### 2.5 Where the menu is entered from

- **Front end** (`options_menu(0)`, after the attract loop and after game over / the ending). After it
  returns: `game_state` 0 → shutdown (quit to DOS); 3 → level (re)start (§4.5).
- **In game**: Esc (scancode 0x01) while driving (`game_key_commands` 0x2ccff) sets `menu_request_flag` (word 0x9393c) = 1 and
  stops the engine sound, unless `hud_redraw_count` (word 0x93918, the 3 frames after F1/F2/F3) is nonzero,
  the zone is 5 (SCITY) or `mission_state` (word 0x9390a) is 99. The main loop (0x104cc) then does
  `pal_fade_out(game palette); menu_request_flag = 0; options_menu(1)` and afterwards: `game_state` 3 → level
  (re)start; 0 → shutdown; 1 (Resume, Save) → continue the main loop.

---------------------------------------------------------------------------------------------------
## 3. Save/load menu UI (`save_load_menu(mode)` 0x46fc0)

mode 0 = save, 1 = load (word 0xa924a). The file layout, what is saved and how a load is applied
(`save_game` 0x479b0, `load_game` 0x47a4c) are in `save_format_spec.md`; this section is the screen only.

### 3.1 Set-up and state

```
pal_fade_out(screen palette)
load_img(mode == 0 ? "savescr.img" : "loadscr.img", offscreen, screen palette)
clear_save_descriptions(-1); read_save_descriptions(-1)
SAVEFONT.SPR raw -> [0x8f5e8] (font 0); ASKFONT.SPR raw -> [0x8f5ec] (font 1)    // both in the [0x93344] pool
state words = 0; blit; text_input_clear; draw slots; draw prompts; flip; pal_fade_in(screen palette)
```

| word | meaning |
|---|---|
| 0xa924e | selected slot 0..4 |
| 0xa9250 | editing a description (save) |
| 0xa9252 | "restore this game?" confirmation (load) |
| 0xa924c | message id shown until any key (7 or 11), 0 none |
| 0xa9248 | load requested |
| 0xa9254 | save countdown: 0 idle, 1 = save now, then counts frames up to 31 |
| 0xa9246 | leave the menu |

The descriptions are five 41-byte buffers at 0x82ee0, 0x82f0c, 0x82f38, 0x82f64, 0x82f90 (pointer table
0x8ae44). `read_save_descriptions(slot | −1)` 0x476d8 opens `<install dir>\save<n>.gam`, reads byte 0 and then
40 bytes into the buffer, and replaces every character outside 0x20..0x5A with a space.
`save_slot_first_byte` 0x478e8 returns byte 0 of the selected slot's file; `'0'` means empty. The shipped
SAVE0..4.GAM are 16-byte placeholders `"0NO GAME SAVED\r\n"`, so empty slots list as "NO GAME SAVED".
**BUG** (B3): both functions `fread` from a NULL `FILE*` if the file is missing; the port treats a missing
file as empty.

### 3.2 Main loop

```
loop:
    if leave (0xa9246):
        pal_fade_out; load_img("option.img", offscreen, screen palette); blit; options_menu_draw; flip
        pal_fade_in; return 0
    mode == 0 ? save_menu_input : load_menu_input
    save_menu_draw_slots; save_menu_draw_prompts; wait_vretrace; flip        // 70 Hz
    if load requested: load_game; game_state = 3; pal_fade_out(screen palette); return 1
    if countdown: if countdown == 1: { save_game; message = 11 }
                  countdown++; if countdown > 30: leave = 1
```

### 3.3 Drawing

**Slots** (`save_menu_draw_slots` 0x4756c), for slot i = 0..4:
- Bullet: SAVEFONT frame 0x77 (selected) or 0x76 at (12, 45 + 23·i) with `mx_blit` (opaque, 20×18).
- Description: font 0 at (30, 44 + 23·i), highlighted when i is the selected slot.
- While editing slot i: first a blank line (prompt 0, 37 spaces) unhighlighted, then the input buffer
  (`text_input_buf` 0x8e710) highlighted, then the cursor: SAVEFONT frame 0x3e (highlighted `#`) or 0x03
  (plain `#`), alternating every 8 draws (counter word 0x8e746 & 8), at x = 28 + width of the first
  `cursor` characters (`text_input_width` 0x47c0c), same y.

**Text** (`copyprot_draw_text_line(str, highlight, font)` 0x474cc, shared with the copy-protection screen;
x at word 0x8e75c, y at word 0x8e75a): for each char, `mx_blit` frame `highlight·59 + (ch − 0x20)` of the
font, then x += advance; stops after the char that takes x past 300. Advance tables (words, chars 0x20..0x5b):
font 0 at 0x8aeb0 (17 for digits/space/punctuation, 10..23 for letters), font 1 at 0x8af28 (8, and 3..13 for
letters). SAVEFONT has 120 frames (59 plain, 59 highlighted, 2 bullets); ASKFONT 59 (ASKFONT is only ever
drawn plain).

**Prompts** (`save_menu_draw_prompts` 0x4779c): two lines in ASKFONT, each centred
(`text_center_x` 0x47bd0: x = (320 − width)/2 with the font-1 table), at y = 170 and y = 180. Both lines are
first erased by drawing prompt 0 (spaces). Prompt table 0x8ae58 (12 pointers):

| id | text |
|---|---|
| 0 | (37 spaces) |
| 1 | UP/DOWN ARROW KEYS SELECT GAME |
| 2 | ENTER TO SELECT / ESCAPE TO EXIT |
| 3 | RESTORE THIS GAME Y/N ? |
| 4 | PLEASE WAIT / GAME LOADING OFF DISK (unused) |
| 5 | PLEASE ENTER A BRIEF GAME DESCRIPTION |
| 6 | SAVE THIS GAME Y/N ? (unused: save mode never asks) |
| 7 | SORRY THERE IS NO GAME SAVED HERE |
| 8 | PLEASE HIT ANY KEY TO CONTINUE |
| 9 | PLEASE WAIT / SAVING GAME TO DISK |
| 10 | PRESS ESCAPE TO ABORT |
| 11 | FILE SAVE SUCCESSFUL! |

Which pair is shown, first match wins:

| condition | line 1 | line 2 |
|---|---|---|
| editing | 5 | 10 |
| load requested | – | – |
| save countdown running | 9 | – |
| message set | message | 8 |
| no confirmation | 1 | 2 |
| confirmation | mode 0 ? 6 : 3 | – |

**BUG** (B2): the save sets message 11 in the same step that starts the countdown, and the countdown is
tested first, so "FILE SAVE SUCCESSFUL!" is never shown: the screen shows prompt 9 for 30 frames (0.43 s) and
returns to the options menu. Keys pressed meanwhile are swallowed by the message state. The port may show
message 11 instead (deviation, document it).

### 3.4 Keys

**Load** (`load_menu_input` 0x471b4):

| state | key | action |
|---|---|---|
| message shown | any (`kbd_any_key`) | clear the message |
| browsing | Up / Down | move within 0..4, sound 5 if moved (no wrap) |
| browsing | Enter | sound 5; empty slot → message 7; else confirmation |
| browsing | Esc | leave |
| confirmation | Y (0x15) | sound 5; load requested |
| confirmation | N (0x31) | sound 5; back to browsing |

**Save** (`save_menu_input` 0x47308):

| state | key | action |
|---|---|---|
| message shown | any | clear the message |
| browsing | Up / Down | as for load |
| browsing | Enter | sound 5; blank the slot's description (`clear_save_descriptions(slot)`); `text_input_clear` 0x13344 (40 spaces, cursor 0); editing |
| browsing | Esc | sound 5; leave |
| editing | Enter | sound 5; copy the 40-byte input buffer to the slot's description; countdown = 1; stop editing |
| editing | Esc | sound 5; stop editing; re-read the slot's description from its file |
| editing | other | `text_input_edit(mode 0, max 15)` |

There is no overwrite confirmation, and saving over a slot happens on Enter even with an empty description.

`text_input_edit(mode, max)` 0x13250 (shared with the exit terminal and copy protection): for every scancode
0..0x3f whose key is set, clear it and look it up in the keymap 0x84150 (digits, A..Z, space; −1 for
Backspace 0x0e). Backspace: if cursor > 0: `buf[cursor] = ' '; cursor--; buf[cursor] = ' '`. A character
(mode 0: any; mode 1: digits only): `buf[cursor] = ch`; `if cursor <= max: cursor++`. Each accepted key plays
sound 5. With max 15 the cursor stops at 16, so a description holds **17** characters (the last one is
overwritten by further typing); with 17-pixel glyphs that fills the line to x ≈ 319.

---------------------------------------------------------------------------------------------------
## 4. In-game overlays, pause, game over and level (re)start

### 4.1 Overlay messages (`overlay_message_id` word 0x9392a)

Drawn into `offscreen_buf` (the 3D view, so they show through the windscreen) by `draw_start_message`
0x3d2c0 / `draw_game_over_message` 0x3d340 with FONT.SPR (`text_set_pos` 0x3d404, `font_draw_string` 0x3d418;
`cockpit_hud_spec.md` §5.3), line 1 at (96, 88), line 2 at (96, 96). Pointer table 0x89e28:

| id | line 1 | line 2 | set by |
|---|---|---|---|
| 1 | [0x89e28] → 0x82bf4 "WELCOME TO QUARANTINE" | [0x89e2c] → 0x82c0c "PRESS ANY KEY TO START" | level start after New Game |
| 2 | [0x89e34] → 0x82c40 "GAME OVER" (18 leading spaces) | – | `player_think` when the cab dies (player_state 3) |
| 3 | [0x89e38 + 4·zone] → 0x82c5c.. "WELCOME TO <zone>" (5 entries) | [0x89e30] → 0x82c24 "PRESS ANY KEY TO CONTINUE" | level start after `leave_scity` |
| (pause) | [0x89e4c] → 0x82cc8 "GAME PAUSED" (18 leading spaces) | [0x89e30] | `pause_loop` |

`player_think` 0x31210 with player_state 0 waits for `kbd_any_key`, then sets overlay 0 and starts the intro
camera (player_state 1; `driving_spec.md` §0, §5). In state 3 it sets overlay 2 and runs the death camera;
state 4 then sets `game_state` = 2 (`fares_missions_spec.md` §4.6). **Port deviation to fix:** the port uses
overlay 3 for a new game; the original shows overlay 1.

### 4.2 Pause (`pause_loop` 0x133b0)

P (scancode 0x19, `game_key_commands` 0x2cea7) sets `pause_flag` (word 0x93938) = 1 and stops the engine
sound, unless `hud_redraw_count` is nonzero. The main loop, after the frame's thinks, calls:

```
draw_paused_message (into offscreen_buf); (*fp_blit_view)(); ModeX_PageFlip
while !kbd_any_key(): spin
sound_engine_loop; pause_flag = 0
```

A loaded game also starts with `pause_flag` = 1 (and player_state 2, no welcome overlay). The cockpit and
HUD stay as they were; only the 3D view area is re-blitted with the message.

**BUG** (B5): neither the pause nor the in-game menu resets the tick window, so the next fps sample includes
the whole pause: `fps_measure` drops for up to 4 frames (bigger per-frame steps), and `game_seconds`
(total ticks × 5/91) jumps by the paused time, which advances mission clocks and the fare timer. **GUESS** on
how visible this is. The port counts game seconds from simulated frames and does not reproduce it.

### 4.3 Game over (`game_main` 0x10704, `game_state` 2)

```
sound_engine_stop; pal_fade_out(game palette); ModeX_DisableSplitHUD
load_img("folderf5.img", offscreen, game palette); blit; pal_fade_in(game palette)
wait_frames(120)                                               // 1.7 s
load_img("folderf6.img", offscreen, game palette); blit        // same palette as F5 (verified), no fade
sound_play(13)                                                 // stamp
wait_frames(20)
while !kbd_any_key(): spin                                     // B6: a held key passes at once
pal_fade_out(game palette); game_state = 0
-> zone 1, reset_level_state, reset_player_inventory, options_menu(0)
```

FOLDERF5 is the "most wanted" folder, FOLDERF6 the same folder with the "case closed" stamp.

### 4.4 Shutdown (`game_state` 0)

`engine.md` §2 "Shutdown". In the port: close the window / return to the platform; no video-mode work.

### 4.5 Level (re)start (`game_main` 0x102d5)

Entered with `game_state` 3 (New Game, Load Game) or after `leave_scity` (word 0x864e4 = 1):

```
load_ldoor35_screen 0x2bba8        // NOT a visible screen: builds the side-view cockpit images (below)
show_wait_screen 0x2c198           // load_img("wait.img", offscreen, screen palette); blit; pal_fade_in
level_load 0x2b530                 // the zone's files (engine.md §2); the WAIT screen is up meanwhile
level_start 0x2b704                // starts with pal_fade_out(screen palette): the WAIT screen fades out
init_animated_blocks 0x45340
if loaded (0x864e2): pause_flag = 1; player_state = 2
elif 0x864e4 == 0: overlay = 1     // new game
else:              overlay = 3     // next zone
0x864e2 = 0x864e4 = 0
screen palette = KEMOMAP1.ZZZ palette (porthole); clear offscreen and the back page
passenger portrait if aboard; load_passenger_sprites; cockpit_draw_porthole; ldoor_restore_from_mirror
set_view_angle; render_three_frames 0x133e4; reset the fps window
pal_fade_in(game palette); game_state = 1; sound_engine_loop; cd_music_start; cd_music_next_track
```

`load_ldoor35_screen` loads LDOOR35.IMG into `[0x93340]` (with the game palette), makes the mirrored copy in
`[0x93344]` and builds the view-mask spans for HUD modes 0 and 1 (`cockpit_hud_spec.md` §2: the F1/F3 side
views). It blits both to the back page while the DAC is black, so nothing shows. The port already loads
LDOOR35 in `game/cockpit`.

The WAIT screen ("PLEASE WAIT", WAIT.IMG) is visible for its fade-in, the loading time and its fade-out
(≈ 0.8 s of fades plus load time on the original, **GUESS** several seconds on a 1994 machine).

---------------------------------------------------------------------------------------------------
## 5. Bays and shops

(section pending)

---------------------------------------------------------------------------------------------------
## 6. Ending (`play_ending` 0x10918)

Triggered by `screen_request` 4 when `scity_from_zone` (byte 0x9313e) is 4, i.e. leaving the WHARF's SCITY
tunnel (`fares_missions_spec.md` §4.3). `game_main` then jumps straight to the front-end reset (zone 1,
`reset_level_state`, `reset_player_inventory`, `options_menu(0)`).

```
if cdtype (0x8e700) == 0: cd_audio_stop
pal_fade_out(game palette); ModeX_DisableSplitHUD
fli_play_once("end.fli")          // 201 frames at 19 fps, 10.6 s, not skippable; screen palette = FLI's
slideshow(1)                      // fade END.FLI out; ENDSS2, ENDSS3 2 s each; ENDSS4 faded in and left up
story_scroller(1)                 // epilogue 0x8bd35 over ENDSS4, ~54 s, not skippable; fade out; cd_audio_stop
for i in 0..3:                    // CRED1..4.IMG (table 0x83c24), all with the same palette
    load_img(cred[i], offscreen, screen palette); blit; pal_fade_in
    wait_frames(300)              // 4.3 s
    pal_fade_out
```

Nothing in the ending reads the keyboard except the scroller's key test, which is disabled for n = 1. Total
≈ 10.6 + 3 × ~2.2 + 54 + 4 × ~4.7 s ≈ 1.5 minutes. The run's cash, score and statistics are not shown
anywhere.

---------------------------------------------------------------------------------------------------
## 7. Port design

(section pending)

---------------------------------------------------------------------------------------------------
## 8. Modern conveniences

(section pending)

---------------------------------------------------------------------------------------------------
## 9. Corrections to earlier notes

(section pending)
