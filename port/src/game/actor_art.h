#pragma once
// Sprites of the street actors (notes/actors_spec.md §3.7, §3.10): the
// per-level vehicle sets (level_load_actors 0x2c1dc), the shared effect sets
// (load_effect_sprites 0x2c328), and the composite part lists that
// vehicle_draw 0x18154 hands to actor_draw. The tables are transcribed from
// the executable's data (pointer tables 0x84770.., part records
// {u32 *setvar, u8 frame, s8 dx, s8 dy, u8 0}).

#include <array>
#include <cstdint>
#include <span>

#include "assets/enemy_enc.h"
#include "assets/game_data.h"
#include "assets/spr.h"

namespace q {

// One entry per sprite-set pointer variable of the original.
enum ArtSet : uint8_t {
    ArtPumtfr1,  // pumtfr1.spr -> 0x8f520
    ArtBossguy1,  // bossguy1.spr -> 0x8f524
    ArtBossguy2,  // bossguy2.spr -> 0x8f528
    ArtCyctspr,  // cyctspr.spr -> 0x8f52c
    ArtX4x4spr1,  // 4x4spr1.spr -> 0x8f530
    ArtCyctwin,  // cyctwin.spr -> 0x8f534
    ArtMakocam,  // makocam.spr -> 0x8f538
    ArtBtanker1,  // btanker1.spr -> 0x8f53c
    ArtBtanker2,  // btanker2.spr -> 0x8f540
    ArtCubvspr1,  // cubvspr1.spr -> 0x8f544
    ArtCubvspr2,  // cubvspr2.spr -> 0x8f548
    ArtCab1spr,  // cab1spr.spr -> 0x8f54c
    ArtCompspr,  // compspr.spr -> 0x8f550
    ArtOff2,  // off2.spr -> 0x8f554
    ArtSpinspr1,  // spinspr1.spr -> 0x8f558
    ArtSpinspr2,  // spinspr2.spr -> 0x8f55c
    ArtBlimspr1,  // blimspr1.spr -> 0x8f560
    ArtBlimspr2,  // blimspr2.spr -> 0x8f564
    ArtFalcspr,  // falcspr.spr -> 0x8f568
    ArtChopspr1,  // chopspr1.spr -> 0x8f56c
    ArtRmbkspr,  // rmbkspr.spr -> 0x8f570
    ArtNomtspr,  // nomtspr.spr -> 0x8f574
    ArtTargspr1,  // targspr1.spr -> 0x8f578
    ArtTargspr2,  // targspr2.spr -> 0x8f57c
    ArtYzbkspr,  // yzbkspr.spr -> 0x8f580
    ArtMonstspr,  // monstspr.spr -> 0x8f584
    ArtJitnspr,  // jitnspr.spr -> 0x8f588
    ArtEffects,  // effects.spr -> 0x8f994
    ArtFire,  // fire.spr -> 0x93350
    ArtExplo,  // explo.spr -> 0x933d0
    ArtShadow,  // shad8dk.spr -> 0x8f5dc
    ArtBlammog,  // blammog.spr -> 0x9335c (air-burst explosion)
    ArtSetCount
};

struct ArtPart {
    ArtSet set;
    uint8_t frame;
    int8_t dx, dy;  // offsets in source texels, scaled like the sprite (renderer_spec §7.3)
};

struct PartList {
    uint8_t n;  // 1 or 2
    ArtPart parts[2];
};

// Composite part tables of vehicle_draw: indices 0..8 are the views (0 front,
// 4 side, 8 rear); types 0..5 also have 2-part lists from index 9 with an
// EFFECTS.SPR muzzle flash.
std::span<const PartList> vehicle_part_table(int type);
const PartList& turret_parts(int view);       // type 17 turret, table 0x85084
const PartList& fire_parts(int list, int f);  // vehicle_draw_fire: list 0 = fireA 0x851dc, 1 = fireB 0x85238; f 0..7

// The sprite banks of one level. Vehicle sets are loaded only for the types
// in the level's ENEMY.ENC group list, like level_load_actors.
class ActorArt {
public:
    ActorArt() = default;
    ActorArt(const GameData& data, const EnemyTables& enemy, int city);
    const SpriteBank* bank(ArtSet set) const {
        const SpriteBank& b = banks_[set];
        return b.frames.empty() ? nullptr : &b;
    }

private:
    std::array<SpriteBank, ArtSetCount> banks_{};
};

}  // namespace q
