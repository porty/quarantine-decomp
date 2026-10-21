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
    // Pedestrians, per zone (list 0x86924[zone]): PEDH1-3 in zones 0, 1, 5,
    // PEDK1-3 + HOVRSET in zones 2, 4, PEDL1-3 + SLUMLORD in zone 3.
    ArtPed1,        // pedh1 / pedk1 / pedl1 -> 0x933ac
    ArtPed2,        // pedh2 / pedk2 / pedl2 -> 0x933b0
    ArtPed3,        // pedh3 / pedk3 / pedl3 -> 0x933b4
    ArtPed4,        // pedh4 (every zone) -> 0x933b8 (collapse)
    ArtPedSpecial,  // hovrset / slumlord -> 0x933bc (mission boss; zones 2, 3, 4)
    // Weapons (load_effect_sprites 0x2c328, load_weapon_sprites 0x2c484). The
    // per-level projectile banks are loaded only for the owned level in the
    // original (0x86d00); the port loads them all.
    ArtCannon1,   // cannon1.spr -> 0x8f738 (roof gun L1, L3)
    ArtCannon4,   // cannon4.spr -> 0x8f738 (roof gun L2)
    ArtPlasma1,   // plasma1..4.spr -> 0x8f73c (hood L1..L4)
    ArtPlasma2,
    ArtPlasma3,
    ArtPlasma4,
    ArtMissile1,  // missile1..3.spr -> 0x8f740 (missile rack; L4 uses MISSILE2)
    ArtMissile2,
    ArtMissile3,
    ArtMine1,     // mine1..4.spr -> 0x8f744 (mine rack L1..L4)
    ArtMine2,
    ArtMine3,
    ArtMine4,
    ArtGun1,      // gun1.spr -> 0x8f74c (front MG tracers)
    ArtEplasma,   // eplasma.spr -> 0x93374
    ArtEmissile,  // emissile.spr -> 0x93378
    ArtEtracers,  // etracers.spr -> 0x9337c
    ArtEmines,    // emines.spr -> 0x93380
    ArtMinewalk,  // minewalk.spr -> 0x93384
    ArtCityobj,   // cityobj.spr -> 0x933d8
    ArtCitygun,   // citygun.spr -> 0x933dc
    ArtMflash,    // mflash.spr -> 0x8f5e0
    ArtSpike,     // spike.spr -> 0x8f5e4 (the spike strips' 5 phases)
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

// The pedestrians' part-pointer tables (notes/actors_spec.md §5.7). Entries
// drawn with two parts carry their second record (the next one in memory).
enum class PedTable : uint8_t {
    Walk8,         // 0x85778 type 8 walk: 8 views x 2 strides
    Walk7,         // 0x857b8 type 7 walk
    Poses,         // 0x85678 type 4 standing poses; type 8 state 5
    Pause,         // 0x85728 type 8 state 4, type 12
    Fare,          // 0x85638 type 10 fare: look (0, 2, .., 14) + wave (0, 1)
    Manhole,       // 0x856b8 type 3
    Gunman,        // 0x856e4 type 5, type 8 state 2
    Thrower,       // 0x8573c type 9, ped_throw_seq
    Faller,        // 0x85768 type 6
    Flying,        // 0x856a4 flying body: [vz >= 0]
    Corpse,        // 0x856ac corpse, still
    CorpseTwitch,  // 0x856b0 corpse, twitching
    Thrown,        // 0x8572c thrown and spinning
    KnockedOver,   // 0x85748
    DeathTwitch,   // 0x85760
    RunUnder,      // 0x85714
    Collapse,      // 0x856f0 (PEDH4)
    GetUp,         // 0x856d8 type 13
    Boss,          // 0x841a8 type 11
};
std::span<const PartList> ped_part_table(PedTable t);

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
