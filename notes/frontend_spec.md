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
(total ticks × 5/91) jumps by the paused time. `per_second_update` and the mission clock act once per change
of `game_seconds` (`fares_missions_spec.md` units), so the jump costs them only one second; anything that
reads `game_seconds` as a value sees the whole pause. **GUESS**: the visible effect is a short lurch after
resuming. The bay restores the window (§5.2 Restore step 10); pause and menu do not. The port counts game
seconds from simulated frames and does not reproduce it.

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

### 5.1 Entry from driving, and what 0x1101c is

- **Trigger.** `player_terrain_effects` 0x26514 (`driving_spec.md` §6.1) matches the wall the cab hits against
  `bay_door_tables[zone]` 0x8625c and stores the entry's type in word 0x93802. Types 10..14 teleport, type 4
  sets `screen_request` = 3 (exit terminal, `fares_missions_spec.md` §4.2), any other type sets
  `screen_request` = 1. The shipped door tables contain only types 1 (repair), 3 (Weapon King) and 4.
- **Main loop.** `game_main` case 1: `target_label_drawn = 0xffff`, `sound_engine_stop`, `bay_sequence()`,
  `sound_engine_loop`. CD music keeps playing.
- **0x1101c is not a function.** It is the `jmp 0x11023` inside `bay_sequence` right after
  `call bay_weaponking_screen` (0x11017). The entry point is **`bay_sequence` 0x10df4** (to 0x11223). The
  comment "bay_sequence 0x1101c" in `port/src/viewer/drive_scene.cpp` (`after_frame`) should cite 0x10df4.
- **Bay type.** `bay_sequence` copies word 0x93802 to the shop type, word 0x83c34: 2 calls
  `overview_map_screen(1)` right after the opening door animation and returns (no closing animation, no
  restore; dead code, no door has type 2); 3 is the Weapon King; anything else (in practice 1) the repairman.

### 5.2 `bay_sequence` 0x10df4, step by step

**Door in:**
1. `pal_fade_out(game palette)`, `ModeX_DisableSplitHUD`.
2. `load_img("bays0001.img", offscreen, screen palette)`; `blit_screenbuf_to_backpage` (all three pages).
3. `pal_fade_in(screen palette)`.
4. `sound_play(0x11)` (BAYARM.VOC).
5. `play_kpg("bays.kpg", offscreen, speed 15)` (`images.md` §3, three-page ring): 32 deltas, each followed by
   4 retraces, ≈ 1.9 s, not skippable (`play_kpg` 0x24f3c never reads the keyboard). The last frame equals
   BAYS0033.IMG.

**Bay type 2:** `overview_map_screen(1)`, return.

**Shop set-up:**
1. If `battery_type` (word 0x92590) ≠ 0: `battery_charge` (word 0x92594) = capacity of that battery (word
   0x9156c + 8·type = capacity field of repair record 3 + type − 1). **Entering either shop recharges the
   battery for free.**
2. `pal_fade_out(screen palette)`; `kbd_arrows_autorepeat_off` 0x2ca24 (a held arrow is not re-latched).
3. Clear the shop variables (§5.4).
4. Load the sprites with `spr_load_raw_into` (all planar) into pools borrowed from the game (the scratch
   buffer 0x93340, the floor textures `floor_tex_base`, the pools at 0x93344 and 0x9331c):

| bank pointer | file |
|---|---|
| 0x9339c | CWICON1.SPR |
| 0x8e738 | INAMES.SPR |
| 0x933a4 | CWICON2.SPR |
| 0x933a0 | RICONS.SPR (repair) or CWICON3.SPR (Weapon King) |
| 0x8f5e8 / 0x8f5ec / 0x8f5f0 / 0x8f5f4 | BFONT1 / BFONT2 / BFONT3 / BFONT4 |
| 0x933a8 | CWICON4.SPR |

5. Draw the shop: type 3 `bay_weaponking_screen` 0x11224 (WEAPKING.IMG), otherwise `bay_repairman_screen`
   0x11284 (REPAIRMA.IMG). Both load the image with its palette into the screen palette and blit it to the
   three pages, set palette entry 0 to black (`dac_black_entry`), dim every highlight record (§5.3), light the
   current category, and draw the item panel and the list.
6. `load_bstock_enc` 0x12bb4 (§5.8).
7. Weapon King only: if `weapon_table[0].level` ≥ 1 and stock[0][level − 1] is set, slot = level − 1, else 0.
8. DAC-write flag 0x8e76a = 1: from now on `pal_copy_entry` 0x34e94 also writes the DAC (before, it only edits
   the RAM palette).
9. `bay_shop_draw`, `shop_draw_button_bar`, `ModeX_PageFlip`, `pal_fade_in(screen palette)`.

**Shop loop** (70 Hz):
```
running (0x8e776) = 1
while running: bay_shop_frame(); shop_draw_button_bar(); wait_vretrace(); ModeX_PageFlip()
```

**Door out:** `pal_fade_out(screen palette)`, `ModeX_DisableSplitHUD`; BAYS0033.IMG to the three pages;
`pal_fade_in`; `sound_play(0x11)`; `play_kpg("bayr.kpg", speed 15)` (last frame equals BAYS0001);
`pal_fade_out`.

**Restore:**
1. `load_weapon_sprites` 0x2c484 (the cockpit OW overlays: the weapons may have changed).
2. `screen_request` = 0; `kbd_arrows_autorepeat_on` 0x2c9e4.
3. `load_floor_img` 0x2b81c (the floor textures served as a sprite pool).
4. KEMOMAP1.ZZZ palette into the screen palette; clear offscreen and blit it.
5. Passenger aboard (0x88c4c): `boda_draw` 0x44ee0 at offscreen + 10000, `build_passenger_portrait` (the
   porthole portrait's pool was overwritten). **This is the only BODA use in the bay; the shop screens draw
   no BODA sprites.**
6. `load_cab_screen` 0x2b9a4, `load_passenger_sprites`, `cockpit_draw_porthole`.
7. `hud_reset_caches` 0x2f0b0, `hud_reset_target_caches` 0x2f1c4 (every gauge redraws).
8. If `target_kind` (0x937c0) ≠ 2: `target_kind` = 0 (a repair/weapon/exit target picked on the map is
   dropped; a job target is kept).
9. `ldoor_restore_from_mirror`.
10. Clear the fps sample slot and the tick window 0x937d4: the bay time counts neither in the fps measurement
    nor in `game_seconds` (unlike pause, B5).
11. `render_three_frames(0, 0)`, `ModeX_ReenableSplitHUD`, `pal_fade_in(game palette)`.

### 5.3 Screen layout

Coordinates are top-left (x, y). All dynamic parts are opaque `mx_blit` 0x234bc onto the back page
(args x, `frame<<8 | y`, page, bank) and are redrawn every frame. BFONT glyphs advance 4 px; the shop never
looks up glyph widths. (Checked by compositing a mock-up from the decoded assets.)

| part | where | source |
|---|---|---|
| background | full screen | WEAPKING.IMG or REPAIRMA.IMG (identical palettes) |
| panel clear | (16,127), 60×54 | BFONT4 frame 88, first thing in `bay_shop_frame` |
| item icon | (31,131), 84×37 | table 0x83f48 (Weapon King) or 0x84078 / 0x840e8 (repair), §5.6 |
| description | (131,132), 5 lines | `shop_draw_description` 0x3d64c |
| price | 5 digits at x = 84, 90, 96, 102, 108; y = 170 | BFONT4 frame 59 + digit (4×7), drawn inside `shop_compute_price`; the '$' is in the background |
| quantity (quantity mode) | 3 digits at x = 28, 34, 40; y = 170 | `shop_draw_quantity` 0x3d720, BFONT4 59 + digit |
| quantity unit | (43,172) | INAMES frame (Weapon King 0x83f00[cat·6 + slot + 1]; repair 0x840ac[cat·4 + slot]); repair category 0 shows BFONT4 frame 69 '%' at (46,170) |
| money | 5 digits at x = 174..198 step 6; y = 90 | BFONT4 59 + digit, word 0x93926 |
| "DAMAGE" % | 3 digits at x = 221, 225, 229; y = 78 | BFONT1 frame 16 + digit; value hull 0x93920 >> 2, i.e. the **condition**, not damage; in repair category 0 the quantity is added |
| condition bar | 13 cells at x = 164 + 4i, y = 78 | BFONT4 4×4 cells (below) |
| button bar | (135,113), 124×13 | BFONT4 frame from `shop_draw_button_bar` 0x12154 (below) |
| weapon list | 6 rows, y = 52 + 10·cat | `shop_wk_draw_list` 0x11450 |
| repair list | 3 rows, y = 72, 82, 92 | `shop_rep_draw_list` 0x11d38 |

**Condition bar** (`bay_shop_draw` 0x118a4): each cell is 8 %, a quarter cell 2 %. Clear all 13 cells with
frame 70; v = hull >> 2; v/8 full cells (frame 74), then one partial cell (frame 70 + (v%8)/2) if non-zero.
Repair category 0 with quantity q ≥ 2 also shows the pending repair: a partial cell is first topped up with
a mixed cell from frames 80..85 (0x11b9c..0x11c87, using 2, 4 or 6 % of q), the rest as full pending cells
(frame 79) and a pending partial cell (frame 75 + quarter).

**Button bar** (`shop_draw_button_bar` 0x12154), first match wins:

| condition | frame | bar |
|---|---|---|
| purchase flash running | 92 | blank |
| confirming | 87 | YES ↵ / NO Esc |
| repair category 0 | 90 | FIX % ←→ / BUY / EXIT |
| quantity flag set | 91 | ADD ←→ / BUY / BACK Esc |
| Weapon King: selected item is the owned one; repair: category 3 | 89 | CYCLE / AMMO / EXIT |
| otherwise | 86 | CYCLE ←→ / BUY ↵ / EXIT Esc |

**Text** (`bfont_draw_text` 0x3d584): `#` starts a new line (y += 7, x back to the start); every other
character is frame `half·59 + (ch − 0x20)` of bank BFONT(1 + bank), then x += 4. Style per category: Weapon
King table 0x89e6c = [1,3,4,5,6,2], repair table 0x89e7c = [0,3,4,1]; style s → (half, bank) through 0x89e50:
s0 (0,0), s1 (1,0), s2 (0,1), s3 (1,1), s4 (0,2), s5 (1,2), s6 (0,3), s7 (1,3). `shop_draw_description` first
draws the blank string at 0x800d4 (5 lines of spaces), then the description, both from (131,132). The exit
terminal's text uses the same routine.

**Weapon King list** (`shop_wk_draw_list` 0x11450), for category c = 0..5 with owned level L =
`weapon_table[c].level`: name at (22, y) = INAMES frame 0x83eb8[c·6 + L] ("NONE" or the weapon); if L = 0
INAMES frame 42 (blank) at (78, y); otherwise the unit label INAMES 0x83f00[c·6 + L] at (78, y) and the ammo
count as 3 digits at x = 69, 73, 77 (`shop_draw_count` 0x3d7e4, category font, digit frames 16 + d).

**Repair list** (`shop_rep_draw_list` 0x11d38), INAMES frames, counts with `shop_draw_count` at x = 69..77:

| row | y | not owned | owned: name at (22,y) | unit at (68,y) | count |
|---|---|---|---|---|---|
| battery | 72 | 0 at (22,y), 43 at (68,y) | type T: 0x84048[T] (1, 2, 3) | 12 | `battery_charge` |
| armour | 82 | 4 at (22,y) | type T: 0x84058[T] (8, 9, 10) | 44 | armour points 0x9259c |
| nitro | 92 | (always shown) | 5 | 7 | nitro count 0x925a4 |

**Highlights by palette.** Selection is shown by recolouring palette entries. Records are 8 bytes at 0x83df0
(Weapon King, 13 records, ended by a 0 word) and 0x83e60 (repair, 10 records): {source colour, destination
entries...}. `shop_wk_highlight_on` 0x10c44 / `shop_rep_highlight_on` 0x10d38 copy the source colour into
each destination entry; `shop_wk_highlight_off` 0x10cd0 / `shop_rep_highlight_off` 0x10d78 copy colour 0x74
(10,10,10) into them.

| records | destination entries | what they colour |
|---|---|---|
| Weapon King category c (0..5) | f0+c, f7+c, fd | the category's tab wire, the list rows' wires, the info-panel border |
| Weapon King record 6 | f6 (AMMO tab) | never lit (only dimmed in 0x10b60; the ammo-mode branch in 0x10c44 is dead) |
| repair category c (0..3) | f0+c, fd | the category's tab wire and the info-panel border |
| records 7, 8, 9 (always from the Weapon King table, in both shops) | 7 → fe, 8 → ff, 9 → df | fe and ff occur in no image or sprite, so 7 and 8 change nothing visible; df is the frame round the car picture |

Source colours of the six Weapon King categories: c0, d0, e8, 01, 80, 90. After a purchase record 9 is lit
(grey 51,51,51) and the 20-frame flash timer 0x8e762 starts; when it runs out `bay_shop_frame` dims it again.

### 5.4 Shop state

| address | meaning |
|---|---|
| word 0x83c34 | shop type |
| word 0x8e76e | category |
| word 0x8e75e | slot (item within the category) |
| word 0x8e76c | price shown, recomputed every frame |
| word 0x83c36 | quantity q |
| word 0x83c38 | quantity flag (selects the ADD/BACK bar and the Enter path) |
| word 0x8e766 | ammo/quantity mode (alternative icon and description, Left/Right behaviour) |
| word 0x8e778 | confirming (YES/NO) |
| word 0x8e762 | purchase flash timer |
| word 0x8e776 | loop running |
| 0x8e748 / 0x8e74a / 0x84118 | Left/Right repeat acceleration (§5.7) |

- **Weapon King:** 6 categories = the port's `Inventory` slots; F1..F6 select 0 CANNON (roof), 1 FIRE (hood),
  2 MISSLE (spelled so on the tab), 3 MINES, 4 BUMPER (rear), 5 STANDARD (front MG). Up to 5 items per
  category; GAME.ENC weapon record = cat·5 + slot. The F7 "AMMO" tab is only a label (scancode 0x41 is never
  read). Item 4 is never stocked; category 4 has 2 real items; category 5 item 3 is a dummy (CWICON3 frames
  12/13 do not exist) and is never stocked.
- **Repairman:** 4 categories, F1..F4: 0 REPAIR, 1 BATTERY (3 types), 2 ARMOUR (3 types), 3 NITRO (1 item).
  GAME.ENC repair record = cat·3 + slot.

### 5.5 Frame and input

**`bay_shop_frame` 0x112e4:** if the flash timer runs, decrement it (dim record 9 at 0) and **skip input**;
otherwise `bay_shop_input`. Then draw: panel clear, item panel and list (Weapon King `shop_wk_draw_item`
0x11548 + 0x11450; repair `shop_rep_draw_item` 0x11e90 + 0x11d38), then `bay_shop_draw` (money, condition
bar).

**`bay_shop_input` 0x1135c** (key latches by scancode at 0x91458; `joy_poll_buttons_menu` feeds them):
1. If not confirming: Weapon King F1..F6 (`shop_wk_fkeys` 0x12224, scancodes 0x3b..0x40) work even in ammo
   mode; Up/Down (`shop_updown_keys` 0x12264) only when not in ammo mode. Repairman: Up/Down only when not
   in quantity mode; F1..F4 (`shop_rep_fkeys` 0x1236c) always. Up/Down move the category by one, no wrap;
   each latch is consumed (one step per press).
2. **Esc:** if neither in ammo mode nor confirming: leave the shop. Otherwise cancel: dim records 7 and 8;
   clear q, confirming, the quantity flag and ammo mode (Esc while confirming also leaves quantity mode).
3. **Enter or Space** (only if Esc was not pressed): `bay_shop_select`.
4. Ammo/quantity mode: `shop_quantity_keys` 0x123e8. Otherwise `shop_item_cycle_keys` 0x126f0 (only when not
   confirming): Left `shop_prev_stocked` 0x127d8, Right `shop_next_stocked` 0x12768 (up to slot 4); both skip
   unstocked slots, never wrap, do nothing at the ends; a move plays sound 5.

**Category change.** `shop_wk_select_category` 0x10b60: click (5); dim the old category and record 6; light
the new one; slot = owned level − 1, or 0 if not owned (stock is not checked); ammo mode = 0; q = 0. The
repair version is inline in 0x12264/0x1236c: click, dim old, light new, slot = 0, quantity flag = 0, q = 0.

### 5.6 Prices (`shop_compute_price` 0x1166c), selection and purchase

**Economy fields** (`port/src/assets/economy.h`):

| original | port |
|---|---|
| `weapon_records` 0x925b0 + 8i {price, damage, max_ammo, ammo_price} | `Economy::weapons[i]`, i = cat·5 + slot |
| repair records 0x91558 + 8i {price, unused, capacity, unit_price} | `Economy::repairs[i]`, i = cat·3 + slot |
| repair record 0 `unit_price` | $ per % of a general repair |

For weapon category 5 `ammo_price` is rounds per $1.

| shop | case | price |
|---|---|---|
| Weapon King | normal | weapons[i].price |
| Weapon King | ammo mode, category 5 | ceil(q / weapons[i].ammo_price) |
| Weapon King | ammo mode, other categories | q · weapons[i].ammo_price |
| repairman | category 0 | q · repairs[0].unit_price |
| repairman | normal | repairs[i].price |
| repairman | quantity mode (nitro) | q · repairs[i].unit_price |

**Icons and descriptions** (description text is read from the exe; tables of string pointers):

| shop | mode | icon | description |
|---|---|---|---|
| Weapon King | normal | record 0x83f48[i] = {item frame, ammo frame, bank pointer address} | 0x83ca4[i] |
| Weapon King | ammo mode | the ammo frame of the same record | 0x83d1c[i] |
| repairman | normal | RICONS 0x84078[i] = [7,7,7, 0,1,2, 3,4,5, 6,6,6] | 0x83d94[i] |
| repairman | quantity mode | RICONS 0x840e8[i] | 0x83dc4[i] |

**`bay_shop_select` 0x1284c:**
1. **Quantity flag set, not confirming:** click (5). Price 0 → leave quantity mode (flag = 0, mode = 0).
   Otherwise confirming = 1 (`shop_confirm_begin` 0x12aa8; record 7 lit). **No money check here**; it relies
   on the quantity limits of §5.7.
2. **Not confirming:** click (5).
   - Weapon King, selected item is the owned one (`weapon_table[cat].level == slot + 1`): ammo mode (q = 0,
     mode = 1, flag = 1).
   - Repairman category 0 or 3: quantity mode, the same way.
   - Otherwise if money (s16 0x93926) ≥ price: `shop_confirm_begin`; if not, only the click (no message).
3. **Confirming:** money −= price; `sound_play(0xb)` (HAHAHA.VOC); apply:

| shop | case | effect |
|---|---|---|
| Weapon King | normal | `shop_buy_weapon` 0x1200c: level[cat] = slot + 1, ammo[cat] = max_ammo; if cat ≠ 5 the current weapon (word 0x93884) = cat. Port: `Inventory::buy`. |
| Weapon King | ammo mode | ammo[cat] += q |
| repairman | category 0 | sound 0xb again (restarts the sample); hull 0x93920 += 4·q |
| repairman | normal (battery, armour) | sound 0xb again; `shop_buy_repair_item` 0x12060: type (word 0x92588 + 8·cat) = slot + 1, amount (word 0x9258c + 8·cat) = repairs[i].capacity (battery: `battery_type`/`battery_charge`; armour: type 0x92598, points 0x9259c) |
| repairman | quantity mode (nitro) | sound 0xb again; nitro count 0x925a4 += q |

   Then dim records 7 and 8, light record 9, flash timer = 20, clear confirming, the quantity flag and ammo
   mode.

A weapon purchase replaces the category's current weapon (a lower level can be bought); batteries and armour
can be bought again at full price to refill; buying a weapon fills its ammo.

### 5.7 Quantity adjustment (`shop_quantity_keys` 0x123e8)

Left (0x4b) and Right (0x4d) are read as **held** keys (the latch is not consumed).
- **Right** adds a step of 1 (Weapon King category 5: `ammo_price` rounds).
  - Weapon King: total = q + step + ammo[cat], limited to max_ammo by shrinking the step; if the new price ≤
    money, q += step.
  - Repairman: cap = 100 − hull/4 (category 0) or capacity − current amount; q + 1 is accepted only within
    the cap and if its price ≤ money.
- **Left:** if q > 0: q −= step, clamped at 0 (the category 5 step is read from record 25 + slot).
- **Repeat:** while neither key is held: delay 0x8e748 = 10, countdown 0x8e74a = 0, counter 0x84118 = 0. A
  press acts immediately; then the countdown is reloaded with 8, 6, 4, 2, 0, so about 21 frames pass before
  the next step, then one step per frame (70/s). A step plays `sound_play(0x21)` (TING.VOC): always on the
  first, every third step during the fast repeat.

### 5.8 Stock (`load_bstock_enc` 0x12bb4)

The game reads 1000 bytes from the 500-byte BSTOCK.ENC. Word zone·50 + cat·5 + slot (6 categories) → the
Weapon King flags at 0x83c40; word zone·50 + 30 + cat·5 + slot (4 categories) → the repair flags at 0x83c7c;
the zone is word 0x9391a.

| zone | Weapon King, categories 0..5 (slots 0..4) | repair, categories 0..3 |
|---|---|---|
| 0 | 11100 11010 11010 10100 10000 11100 | 10000 11100 11000 10000 |
| 1 | 10000 10000 10000 10100 10000 11000 | 10000 10000 10000 10000 |
| 2 | 11000 10010 11000 10100 10000 11000 | 10000 11100 11000 10000 |
| 3 | 11110 11110 11110 10110 11000 11100 | 10000 11100 11100 10000 |
| 4 | 11110 11110 11110 11110 11000 11100 | 10000 11100 11100 10000 |

Slot 0 is always stocked. The slot chosen on a category change can be an owned item this zone does not stock;
that is how its ammo is bought. The port should read BSTOCK.ENC, not embed this table.

### 5.9 Bugs and quirks

- **BUG** (B7, buying on credit): `shop_wk_select_category` clears ammo mode and q but **not** the quantity
  flag 0x83c38. F1..F6 while in ammo mode, then Enter, takes the quantity-flag branch with a non-zero item
  price and goes straight to YES/NO without the money check; Enter again buys the weapon and money can go
  negative (the 5-digit display then shows wrong frames). The port fixes it (clear the flag, or run the
  money check), documents the deviation and tests it.
- **BUG** (B8, free battery charge or armour): `shop_rep_fkeys` 0x1236c clears the quantity flag, the slot and
  q but **not** quantity mode 0x8e766 (checked in the disassembly: only 0x83c38, 0x8e75e and 0x83c36 are
  written). F2/F3 while choosing a repair percentage or nitro leaves the battery or armour row in quantity
  mode: Right adds units up to the capacity of slot 0 at `unit_price` 0 (GAME.ENC repairs 3..8 have unit
  price 0), Enter asks YES/NO for a price of 0 and Enter adds q to the charge or the armour points, even
  without a battery or armour fitted. The port clears quantity mode there too, documents it and tests it.
- The AMMO (F7) tab is never lit; highlight records 7 and 8 have no visible effect.
- The repairman plays HAHAHA twice per purchase (the second call restarts the sample).
- The "DAMAGE" readout shows condition (hull %).

### 5.10 Port state

- `game/shop.h` is the model (§5.4..5.8) without drawing; `viewer/bay_scene.h` is the DriveScene sub-scene
  (doors, the shop loop as a `Sequence` task at 70 Hz, `ShopPainter` for §5.3); `viewer/shop_tables.h` holds
  the numeric tables, checked against SKIPIT.EXE by a test; the descriptions are read by `UiText`.
- Door events set `screen_request` = 1 and open the bay; the shop's changes (money, weapons, hull, battery,
  armour, nitro) are written back when the closing door ends, then the zone palette fades in.
- The battery is `Player::battery_type/charge` with the flash counter 0x88a68 and the hazard counter 0x88c3c
  (`driving_spec.md` §6.5); a new game starts with dry cells at 30, armour 0, nitro 0. Hull, armour, nitro and
  battery now survive level changes (before, the port reset them with every zone).
- The B key and the placeholder nitro are gone. The exit terminal plays its BAYLINK/BAYLKREV doors.
- Deviations: B7 and B8 fixed; keys pressed during the door animations are dropped (the original's latches
  would hand them to the shop's first frame, so an Esc there left the shop at once); the Weapon King's Right
  step is clamped at 0 when the ammo is above the magazine size (the original would make q negative); the
  porthole and the cockpit overlays are not rebuilt (the port never overwrites them).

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

### 7.1 Principles

- **No blocking loops.** Every `while (...) spin` above becomes a state machine stepped from
  `Scene::update(keys, dt)`: the web build runs from SDL callbacks, and the engine must stay headless-testable.
- **Original clocks.** Front-end screens advance a `RetraceClock` (new, `core/retrace_clock.h`) that turns
  `dt` into whole 70 Hz retraces and 19 Hz ticks (both accumulated from the same real time). Every duration
  in sections 1..6 is given in retraces or ticks; use those, not seconds. In particular FLIs are paced at
  `max(1, speed·18/60)` ticks per frame (§0.6), not `FliDecoder::seconds_per_frame()`.
- **Fades** are a `PaletteFade` (new, `core/fade.h/.cpp`): `start_in(target)`, `start_out(from)`,
  `bool step()` (one step of §0.3), `const Palette& current()`, stepped every 2 retraces. Screens render their
  `Indexed8` and hand `current()` to the platform.
- **Screen sequences.** Most screens are fixed scripts. A small `Sequence` (new, `frontend/sequence.h/.cpp`)
  plays a list of steps: `Image(name, palette slot)`, `FadeIn`, `FadeOut`, `Blank`, `WaitRetraces(n)`,
  `WaitTicks(n)`, `WaitKey`, `Voc(name)` / `WaitVoc`, `Sound(id)`, `Fli(name, loops, skippable, voc)`,
  `Kpg(base, name)`, `Call(fn)`. Each step reports done/skipped, so the logos, title, slides, game over,
  wait screen, ending and bay doors are data, and a test can step them headless and count retraces.
- **Keys.** A "press any key" step accepts only a `key_down` that arrives after the step started (fixes B6).
  Menus act on `key_down` events, so no press is lost (fixes B1). Held-key reads (shop quantity Left/Right)
  use `KeyState`.

### 7.2 Scene structure

```
GameFlow : Scene                          (new, frontend/game_flow.h/.cpp; game_main's state machine)
  phase Attract   -> Sequence: logos, then loop { title FLI, slideshow(0), StoryScroller(0) }   §1
  phase Menu      -> OptionsMenu (in_game flag) -> SaveLoadMenu (save | load)                  §2, §3
  phase LevelStart-> Sequence: WAIT.IMG fade in; construct/load level (one update); fade out;
                     DriveScene fades the zone palette in                                         §4.5
  phase Playing   -> DriveScene (owned by GameFlow, kept alive behind the in-game menu)
                       sub-scenes: MapScreen, ExitTerminal (existing), BayScene (new, §5)
                       requests to GameFlow: Menu, GameOver, Ending, Quit
  phase GameOver  -> Sequence: FOLDERF5, 120 retraces, FOLDERF6 + sound 13, 20 retraces, key     §4.3
  phase Ending    -> Sequence: END.FLI, slideshow(1), StoryScroller(1), CRED1..4                 §6
  phase Quit      -> the platform ends the app
```

`GameFlow` holds the original's flags: `loaded_game` (word 0x864e2), `next_zone` (word 0x864e4) and
`game_state`. A menu `New Game` calls `DriveScene::new_game(1)` (overlay 1); `Load Game` loads into a fresh
DriveScene and starts it paused; `leave_scity` goes through LevelStart with overlay 3; zone 4's tunnel exit
requests the Ending.

**BayScene** is a DriveScene sub-scene like `MapScreen` and `ExitTerminal` (it needs the inventory, cash and
player and returns to driving): phases DoorIn (BAYS0001 + BAYS.KPG, sound 17) → Shop (70 Hz) → DoorOut
(BAYS0033 + BAYR.KPG, sound 17) → Done. Palette highlights edit a copy of the screen palette. On Done
DriveScene clears `target_kind` unless it is 2, refreshes the porthole and the cockpit weapon overlay and
restarts the engine sound. ExitTerminal gets the same door Sequence with BAYL0001/BAYLINK.KPG and
BAYL0033/BAYLKREV.KPG.

**DriveScene changes:**
- Esc (with the §2.5 conditions) requests the menu instead of quitting; P pauses (§4.2: freeze the simulation,
  draw the paused lines through the windscreen, any fresh key resumes); `captures_escape()` becomes always
  true for GameFlow's scenes.
- New game shows overlay 1 (WELCOME TO QUARANTINE / PRESS ANY KEY TO START), next zone overlay 3, loaded game
  starts paused (§4.1).
- player_state 0..4 with the intro and death cameras (`driving_spec.md` §0, §5) replace the port's
  3-second GAME OVER timer; state 4 requests GameOver.
- `leave_scity()` for zone 4 requests the Ending instead of `new_game(1)`.
- Door events open BayScene; remove the B key and `set_nitro_count(3)`; model the battery (§5.10).
- Debug-only behaviour (keys 1-6 switch city, F5/F6/F7 scene switching) moves behind `--debug`.

### 7.3 New and changed files

| file | contents | tests (headless) |
|---|---|---|
| `core/retrace_clock.h` | dt → retraces (70 Hz) and ticks (19 Hz) | tick/retrace counts for given dt sequences |
| `core/fade.h/.cpp` | `PaletteFade` (§0.3) | 63 → 7 steps, 62 → 14 steps, fade-out symmetry |
| `assets/kpg.h/.cpp` | `decode_kpg(base, file)` → 33 frames with the three-page ring (`images.md` §3) | last frame == BAYS0033 / BAYS0001 / BAYL0033 / BAYL0001, pinned to `tools/qimg.py` |
| `frontend/sequence.h/.cpp` | the step player of §7.1 | logo/game-over/ending step timings |
| `frontend/attract.h/.cpp` | logo, title, slideshow steps | slideshow 38-tick hold, key returns to the title |
| `frontend/story_scroller.h/.cpp` | glow tables, `draw_frame`, the scroller screen | 13-line window, end detection: 687 / 345 steps (needs the exe) |
| `frontend/options_menu.h/.cpp` | §2 | disabled items skipped; Resume default in game |
| `frontend/save_menu.h/.cpp` | §3 UI | browse/edit/confirm state machine, 17-char limit |
| `game/save_game.h/.cpp` | the file format (`save_format_spec.md`) | round trip |
| `game/shop.h/.cpp` | the shop model of §5.4..5.8 (no drawing) | prices vs GAME.ENC, stock per zone, quantity caps, B7 fixed |
| `viewer/bay_scene.h/.cpp` | §5.2 and §5.3 | headless purchase run |
| `frontend/game_flow.h/.cpp` | §7.2 | new game → playing; game over → menu; ending → menu |
| `game/ui_text.h/.cpp` | add the front-end strings of §7.4 | counts and structure only |
| `audio/sound_bank` | `play_stream(name)` for EXPLO1/HYPNO/QTITLE (whole-file `decode_voc` is fine) with a `playing()` query for `WaitVoc` | |
| `platform/config.h/.cpp` | §8.3 | parse tests (engine side if kept SDL-free) |
| `core/scene.h` | `Key` gains P, C, F4 (shops F1..F6 need F4); the platform maps keys through the config | |
| `main.cpp` | starts `GameFlow`; `--drive N` still starts driving directly; `--skip-intro`; `--debug` | |

### 7.4 Text and tables read from SKIPIT.EXE at run time

Strings are read with `ExeImage::cstr` by address or through pointer tables, never compiled in. Note
`cstr`'s default `max_len` of 256 is too small for the story texts (pass 4096). Without the exe the menus
still work (their labels are in the images), the scroller is skipped, shop descriptions and prompts are empty.

| what | where |
|---|---|
| overlay lines (§4.1) | pointer table 0x89e28..0x89e4c (10 entries); `UiText` already reads 0x82c24, 0x82c40 and 0x82c5c..; add [0x89e28], [0x89e2c], [0x89e4c] |
| save/load prompts (§3.3) | pointer table 0x8ae58, 12 entries |
| prologue / epilogue (§1.4) | NUL-terminated at 0x8b540 / 0x8bd35 |
| shop descriptions (§5.6) | pointer tables 0x83ca4 (30), 0x83d1c (30), 0x83d94 (12), 0x83dc4 (12); blank text 0x800d4 |
| SAVEFONT / ASKFONT advances | words 0x8aeb0 / 0x8af28, 60 each (chars 0x20..0x5b) |
| shop tables | icons 0x83f48; INAMES frames 0x83eb8, 0x83f00, 0x840ac, 0x84048, 0x84058; RICONS 0x84078, 0x840e8; highlight records 0x83df0, 0x83e60; styles 0x89e6c, 0x89e7c, 0x89e50 |

Numeric tables may instead be embedded as small arrays (content rule: small numeric tables are allowed);
reading them keeps the port honest against the player's exe. File names (slide, credit and screen IMGs,
§1.3 and §6) and the options-menu y positions (0x864b0) are identifiers and can be embedded.

---------------------------------------------------------------------------------------------------
## 8. Modern conveniences and copy protection

These layer on top of the faithful flow; each is a deviation the code documents.

### 8.1 Copy protection: skipped (owner decision)

`copy_protection_check` 0x47c44 (`engine.md` §9: COPY.IMG, COPYFONT.SPR, a random PW.ENC record, three tries)
is **bypassed**: the port goes from start-up straight to the logos. PW.ENC is never read. The check's only
other effects are one `rand()` call (irrelevant: the game seeds with the time) and a fade; nothing later
depends on it. This replaces HANDOFF's "copy protection" work item.

### 8.2 Skipping

- Any fresh key during the GAMETEK and IEGLOW logos jumps to the title (the original cannot skip them).
- The attract loop otherwise keeps the original's rules (§1).
- Ending: Esc, Enter or Space skips the current piece (END.FLI, a slide, the epilogue, a credit card); the
  original skips nothing there. Other keys do nothing, so a stray key does not lose the ending.
- `--skip-intro` (command line) or `skip_intro = 1` (config) starts at the options menu.

### 8.3 Configuration file

`quarantine.ini` in `SDL_GetPrefPath("GameTek", "Quarantine")` (native) or the persistent IDBFS directory
(web). Missing file → defaults; unknown keys are ignored.

```
[video]
fullscreen = 0          ; 1 = start fullscreen
aspect = 4:3            ; 4:3 (CRT, current behaviour) | 1:1 (square pixels)
scale = 3               ; initial window scale
[keys]                  ; action = SDL key name (SDL_GetKeyFromName); defaults are the original keys
accelerate = Up
brake = Down
left = Left
right = Right
fire = Left Ctrl
cycle_weapon = Left Alt
front_gun = Space
nitro = Tab
jump = Z
look_left = F1
look_ahead = F2
look_right = F3
map = M
eject = E
next_target = T
pause = P
cd_track = C
[game]
skip_intro = 0
```

Only driving actions are remappable. Menu and shop keys (arrows, Enter, Space, Esc, Y/N, F1..F6, Backspace,
text entry) stay fixed, because the screens show them. A remapped key that collides with a menu key still
works in the menus.

### 8.4 Display

- **Fullscreen toggle**: Alt+Enter and F11 (`SDL_SetWindowFullscreen`). Both are consumed by the platform:
  Alt+Enter must not also cycle the weapon (Alt) or sound the horn (Enter).
- **Scaling**: `aspect = 4:3` keeps today's 320×200 → 4:3 letterbox with pixel-art filtering; `aspect = 1:1`
  uses `SDL_LOGICAL_PRESENTATION_INTEGER_SCALE` at 320×200 for exact integer scaling. The window opens at
  `scale` × the logical size.

### 8.5 Saves

The port writes `SAVEn.GAM` (format: `save_format_spec.md`) to the preference directory, never into the
player's game directory. Missing slot files list as empty (fixes B3). Option: offer to read the
original `SAVEn.GAM` from the game directory if a slot has no port save.

### 8.6 Small fixes that come with the event model

B1 (lost menu keys), B3 (missing save files), B5 (pause advances game time), B6 (held keys pass "press any
key"), B7 (buying on credit) and B8 (free repair-shop units) are fixed; B2 (the save success message) may be shown. Esc no longer quits
the program; closing the window or Quit Game does.

---------------------------------------------------------------------------------------------------
## 9. Corrections to earlier notes

| note | was | correct |
|---|---|---|
| `engine.md` §2 step 14 | "A key leaves the loop" | Only a key during TITLE.FLI leaves the attract loop. A key during the slides returns to the title; a key during INTRO.FLI only ends the FLI (the scroller still runs); a key during the scroller returns to the title (§1). |
| `engine.md` §2 "Level (re)start" step 1 | "`ldoor35` screen (2bba8), `show_wait_screen`" | `load_ldoor35_screen` shows nothing: it builds the side-view cockpit images (LDOOR35 and its mirror) while the DAC is black. The visible screen is WAIT.IMG, faded in by `show_wait_screen` and faded out at the start of `level_start` (§4.5). |
| `engine.md` §10 Bay | type 2 "opens the city map instead" | Type 2 shows the opening door animation first, then the map, and returns without the closing animation or the cockpit restore; no door has type 2 (§5.1). |
| `driving_spec.md` §6.1 | "Type 3 = Weapon King, 1 = repair (GUESS from the bay screens)" | Confirmed: `bay_sequence` 0x10df4 tests word 0x83c34 == 3 for the Weapon King, anything else is the repairman. |
| `fares_missions_spec.md` §4.6 | "`slideshow(1)` = ENDSS2, ENDSS3, ENDSS4 (≈2 s each …)" | ENDSS2 and ENDSS3 are held 2 s each; ENDSS4 has no hold: it is faded in and stays as the epilogue scroller's background until the scroller fades out (§1.3, §6). |
| `text_audio.md` BSTOCK.ENC | (500 bytes) | The loader reads 1000 bytes; the file has 500, the short read is harmless. |
| `text_audio.md` shop type | "0x83c34 (3 = weapon bay, 1 = repair bay)" | Also 2 = map (dead code). |
| `port/src/viewer/drive_scene.cpp` | "bay_sequence 0x1101c" | 0x10df4; 0x1101c is a jump inside it (§5.1). |
| `port/src/assets/fli.h` | "Speed is in 1/70 s jiffies" (played at speed/70 s) | The game plays FLIs at `max(1, speed·18/60)` ticks of 19 Hz = 19 fps for all shipped files (§0.6). |
| §4.1 and §7.2 of this spec | "In state 3 it sets overlay 2 and runs the death camera"; "player_state 0..4 with the intro and death cameras" | `player_think` 0x31210 state 3 only sets overlay 2 and waits until word 0x89fa4 > 19; that counter is advanced by `player_death_bulletholes` 0x3ee34 (weapons_spec §2.8: 10 holes, then 20 counts, one per fps_mul[1]+1 = 3 frames, ≈ 90 frames). Then it selects camera row 2 (death), clears the overlay and sets state 4, but `player_cam_script` runs only in state 1, so the death camera never plays; state 4 sets `game_state` = 2 after 3 frames. The world's other thinks keep running in states 0, 1, 3 and 4 (traffic moves behind the welcome and GAME OVER overlays); the port does the same. |
| §5.9 | (B7 only) | B8: the repairman's F-keys keep quantity mode (free charge or armour points). |
| `driving_spec.md` §6.5 | "the counter is decremented once per clock second" | The hazard counter 0x88c3c has two uses. While the battery has charge it holds the clock second of the last change: one unit per change of `clock_seconds`, none in the second `reset_level_state` stored in it. When the charge reaches 0 the counter is set to 0 and counts frames: the first damage comes `fps_mul[4]` + 1 frames later, then every `fps_mul[4]` + 1 frames (the counter is reset to the charge, 0). Sound 0x27 plays only with a drain or a damage. Off hazard cells the flash counter 0x88a68 is cleared. |
| `cockpit_hud_spec.md` §3.4 | "When it exceeds word 0x8f792 (= fps/12 table entry, ≈ 1 at 12 fps)" | Word 0x8f792 is `fps_mul_table[1]` (2 at fps 28): the digits turn white when the counter is non-zero and above it, i.e. every third frame on a hazard cell at 38 Hz; the draw resets the counter. The type names (1 dry cells, 2 alkaline, 3 ni-cad) are confirmed by INAMES frames 1..3 (table 0x84048) and RICONS. |
| §4.1 | (intro camera values) | `player_cam_script` writes cam.z absolutely; the zone starts' ground is 20, so the eye's rest height is 0 and row 0 (12 … −5 … 0) dips the view 12 below and 5 above it over 50 frames at 38 Hz. Drowning sets `game_state` = 2 directly, without states 3/4 (`driving_spec.md` §5). |
| §3.3 | (ASKFONT glyphs) | ASKFONT's '!' (frame 1) is a 4x4 placeholder in colour 1; only prompt 11 ("FILE SAVE SUCCESSFUL!") uses it, which the original never shows (B2). The port skips that glyph. |
| §3.3 B2 | "The port may show message 11 instead" | The port saves one frame after "PLEASE WAIT / SAVING GAME TO DISK", then shows message 11 with prompt 8 until a key, then returns to the options menu. A failed write shows the port's "SAVE FAILED". A missing slot file lists as "NO GAME SAVED", an unloadable one as "CORRUPT SAVE"; both act as empty slots. |
| §4.5 | `render_three_frames` 0x133e4 | It runs `obj_run_all` and `hud_update` three times, so the world advances three frames at each level start, a load included (`save_format_spec.md` §8). |
