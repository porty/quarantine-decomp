#pragma once
// The cab's cockpit and HUD (notes/cockpit_hud_spec.md). In the forward view
// (mode 2) the screen is CAB.IMG with the 3D view showing through its colour-0
// pixels on rows 37..149, gauges drawn over the cockpit, and a 50-row HUD
// panel (CAB rows 150..199 plus panel gauges) at the bottom. F1/F3 show the
// side window (LDOOR35.IMG, mirrored for the right) over the full screen.

#include <array>
#include <string>
#include <vector>

#include "assets/game_data.h"
#include "assets/spr.h"
#include "core/image.h"
#include "game/objects.h"
#include "world/renderer.h"

namespace q {

enum class CockpitMode { LookLeft = 0, LookRight = 1, Forward = 2 };

// Values the HUD displays. Fields without a game system yet carry the
// original's start values or placeholders.
struct HudState {
    int steer = 0;              // word 0x937fe
    int nitro_count = 0;        // word 0x925a4
    bool nitro_active = false;  // nitro_timer 0x937d8 != 0
    int hull = 400;             // word 0x93920; shown as hull/4 percent
    int armour_type = 0;        // word 0x92598: 0 none .. 3 plastisteel
    int armour = 0;             // word 0x9259c
    int money = 10;             // word 0x93926
    bool passenger = false;     // word 0x88c4c
    int fare_value = 0, fare_seconds_left = 0;
    int weapon_slot = -1;                      // word 0x93884, -1 = none
    std::array<int, 5> weapon_level{};         // word 0x915b8 + 8s
    std::array<int, 5> ammo{};                 // word 0x915bc + 8s
    bool ammo_red = false;                     // ammo_flash_ctr 0x93892 was > 0 (§3.8)
    int special_count = 250;    // word 0x915e4
    int ow51_light_frame = -1, ow51_light_x = 0;  // the BACKSTABBER's arm light (OW51 4/5 at y 129)
    std::vector<HudBlit> weapon_blits;  // this frame's firing animations (cockpit_indicators_draw)
    int battery = 0;            // word 0x92594
    bool battery_white = false; // the hazard flash (battery_flash_ctr 0x88a68): base 160 instead of 23
    int view_heading16 = 0;     // word 0x9387c
    int target_label = 0;       // index into the label table (0 = FOR HIRE)
    bool has_target = false;    // arrows and distance (target_kind != 0 or the pickup ping)
    int target_dx = 0, target_dy = 0;  // map cells, camera - target
    std::string ticker;         // this frame's 19 ticker cells (hud_draw_ticker); empty = unchanged
    int cd_track = 0;           // word 0x8ed44
    std::vector<RadarBlip> radar_blips;  // street-pool vehicles and waiting peds (hud_draw_radar 0x2ebec)
    int uzi_arm_frame = -1, uzi_arm_x = 0, uzi_arm_y = 0;  // UZISPR2 on the side window (-1 = none)
};

class Cockpit {
public:
    explicit Cockpit(const GameData& data);

    // 3D clip window for each mode (renderer_spec §9).
    static ViewWindow view_window(CockpitMode mode);

    // Composes the final screen: picture, 3D view through the see-through
    // pixels, gauges, the weapon firing animations and the panel.
    void compose(CockpitMode mode, const Indexed8& view, const HudState& hud, Indexed8& screen);

    // The passenger porthole (cockpit_hud_spec §3.16): cockpit_draw_porthole
    // 0x50040 with a 40x45 portrait (colour-79 keyed at x 8), or for the
    // object jobs the WAYP2 ring and a MONI picture; cockpit_clear_porthole
    // 0x50150 puts the empty ring back.
    void draw_porthole_portrait(const Indexed8& portrait);
    void draw_porthole_object(const Indexed8& moni);
    void clear_porthole();

    // cockpit_overlay_think's sprites drawn into the 3D view buffer
    // (windscreen splats from DAMAGE.SPR, the side-gun flashes from OW61).
    void draw_view_sprites(Indexed8& view, const std::vector<ScreenSprite>& sprites) const;

private:
    void draw_cockpit_gauges(const HudState& hud);  // mx_blit3 elements (persist on the cockpit)
    void draw_panel_gauges(const HudState& hud);    // elements on the HUD panel
    void draw_radar(const HudState& hud, Indexed8& screen) const;
    void rebuild_overlays(const HudState& hud);
    void draw_weapon_blit(Indexed8& screen, const HudBlit& b, bool under_view_only) const;

    const Indexed8& frame(const SpriteBank& bank, int i) const;
    void put(Indexed8& dst, const SpriteBank& bank, int frame, int x, int y, bool transparent) const;

    Indexed8 cab_;          // CAB.IMG
    Indexed8 ldoor_, ldoor_mirror_;
    Indexed8 canvas_;       // cockpit picture + weapon overlays + cockpit gauges (rows 0..149 used)
    Indexed8 panel_;        // 320x50 HUD panel
    std::vector<uint8_t> mask_;  // see-through pixels of the forward view (canvas colour 0)
    std::array<int, 5> overlay_levels_{-1, -1, -1, -1, -1};
    enum class Porthole { Empty, Portrait, Object } porthole_ = Porthole::Empty;
    Indexed8 porthole_img_;
    void apply_porthole();

    SpriteBank cabfont_, font2_, wayp2_, wheel_, radar2_, damage_, ow61_, uzispr_, uzispr2_;
    std::array<std::array<SpriteBank, 4>, 5> wradar_;  // weapon icons [slot][level-1]
    std::array<std::array<SpriteBank, 4>, 5> overlay_;  // OW sprites [slot][level-1]
};

}  // namespace q
