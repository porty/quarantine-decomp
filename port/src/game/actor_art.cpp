#include "game/actor_art.h"

#include <vector>

namespace q {
namespace {

constexpr std::array<const char*, ArtSetCount> kArtFiles = {
    "pumtfr1.spr",
    "bossguy1.spr",
    "bossguy2.spr",
    "cyctspr.spr",
    "4x4spr1.spr",
    "cyctwin.spr",
    "makocam.spr",
    "btanker1.spr",
    "btanker2.spr",
    "cubvspr1.spr",
    "cubvspr2.spr",
    "cab1spr.spr",
    "compspr.spr",
    "off2.spr",
    "spinspr1.spr",
    "spinspr2.spr",
    "blimspr1.spr",
    "blimspr2.spr",
    "falcspr.spr",
    "chopspr1.spr",
    "rmbkspr.spr",
    "nomtspr.spr",
    "targspr1.spr",
    "targspr2.spr",
    "yzbkspr.spr",
    "monstspr.spr",
    "jitnspr.spr",
    "effects.spr",
    "fire.spr",
    "explo.spr",
    "shad8dk.spr",
    "blammog.spr",
    nullptr,  // the pedestrian sets depend on the zone (kPedFiles)
    nullptr,
    nullptr,
    nullptr,
    nullptr,
    "cannon1.spr",
    "cannon4.spr",
    "plasma1.spr",
    "plasma2.spr",
    "plasma3.spr",
    "plasma4.spr",
    "missile1.spr",
    "missile2.spr",
    "missile3.spr",
    "mine1.spr",
    "mine2.spr",
    "mine3.spr",
    "mine4.spr",
    "gun1.spr",
    "eplasma.spr",
    "emissile.spr",
    "etracers.spr",
    "emines.spr",
    "minewalk.spr",
    "cityobj.spr",
    "citygun.spr",
    "mflash.spr",
    "spike.spr",
};

// Per-zone pedestrian lists 0x8689c (zones 0, 1, 5), 0x868c4 (2, 4), 0x868f4 (3).
constexpr const char* kPedFiles[3][5] = {
    {"pedh1.spr", "pedh2.spr", "pedh3.spr", "pedh4.spr", nullptr},
    {"pedk1.spr", "pedk2.spr", "pedk3.spr", "pedh4.spr", "hovrset.spr"},
    {"pedl1.spr", "pedl2.spr", "pedl3.spr", "pedh4.spr", "slumlord.spr"},
};
constexpr int kZonePedList[6] = {0, 0, 1, 2, 1, 0};  // 0x86924[zone]

// vehicle_sprite_lists 0x86848: the sets each vehicle type loads.
const std::array<std::vector<ArtSet>, 21> kTypeSets = {{
    {ArtPumtfr1},
    {ArtBossguy1, ArtBossguy2},
    {ArtCyctspr},
    {ArtX4x4spr1},
    {ArtCyctwin},
    {ArtMakocam},
    {ArtBtanker1, ArtBtanker2},
    {ArtCubvspr1, ArtCubvspr2},
    {ArtCab1spr},
    {ArtCompspr},
    {ArtOff2},
    {ArtSpinspr1, ArtSpinspr2},
    {ArtBlimspr1, ArtBlimspr2},
    {ArtFalcspr},
    {ArtChopspr1},
    {ArtRmbkspr},
    {ArtNomtspr},
    {ArtTargspr1, ArtTargspr2},
    {ArtYzbkspr},
    {ArtMonstspr},
    {ArtJitnspr},
}};

// type 0 (0x84770)
const PartList kParts0[21] = {
    {1, {{ArtPumtfr1, 0, 0, 0}}},
    {1, {{ArtPumtfr1, 1, 0, 1}}},
    {1, {{ArtPumtfr1, 2, -1, 0}}},
    {1, {{ArtPumtfr1, 3, -1, 0}}},
    {1, {{ArtPumtfr1, 4, 0, 0}}},
    {1, {{ArtPumtfr1, 5, -1, 1}}},
    {1, {{ArtPumtfr1, 6, -5, 1}}},
    {1, {{ArtPumtfr1, 7, -5, 0}}},
    {1, {{ArtPumtfr1, 8, 1, 1}}},
    {2, {{ArtPumtfr1, 0, 0, 0}, {ArtEffects, 1, -19, 2}}},
    {2, {{ArtPumtfr1, 0, 0, 0}, {ArtEffects, 0, 21, 3}}},
    {2, {{ArtPumtfr1, 0, 0, 0}, {ArtEffects, 0, -17, 3}}},
    {2, {{ArtPumtfr1, 0, 0, 0}, {ArtEffects, 1, 20, 2}}},
    {2, {{ArtPumtfr1, 1, 0, 1}, {ArtEffects, 2, 4, 3}}},
    {2, {{ArtPumtfr1, 1, 0, 1}, {ArtEffects, 3, 38, 3}}},
    {2, {{ArtPumtfr1, 1, 0, 1}, {ArtEffects, 3, 5, 4}}},
    {2, {{ArtPumtfr1, 1, 0, 1}, {ArtEffects, 2, 37, 2}}},
    {2, {{ArtPumtfr1, 2, -1, 0}, {ArtEffects, 4, 25, 2}}},
    {2, {{ArtPumtfr1, 2, -1, 0}, {ArtEffects, 5, 51, 1}}},
    {2, {{ArtPumtfr1, 2, -1, 0}, {ArtEffects, 5, 28, 3}}},
    {2, {{ArtPumtfr1, 2, -1, 0}, {ArtEffects, 4, 50, 0}}},
};

// type 1 (0x84ba0)
const PartList kParts1[31] = {
    {1, {{ArtBossguy1, 0, 0, 0}}},
    {1, {{ArtBossguy1, 1, 0, 1}}},
    {1, {{ArtBossguy1, 2, -1, 1}}},
    {1, {{ArtBossguy1, 3, -1, 1}}},
    {1, {{ArtBossguy1, 4, -1, 1}}},
    {1, {{ArtBossguy1, 5, -5, 1}}},
    {1, {{ArtBossguy1, 6, -10, 2}}},
    {1, {{ArtBossguy2, 0, -10, 2}}},
    {1, {{ArtBossguy2, 1, -3, 1}}},
    {2, {{ArtBossguy1, 0, 0, 0}, {ArtEffects, 1, -14, 0}}},
    {2, {{ArtBossguy1, 0, 0, 0}, {ArtEffects, 0, 16, 1}}},
    {2, {{ArtBossguy1, 0, 0, 0}, {ArtEffects, 0, -13, 1}}},
    {2, {{ArtBossguy1, 0, 0, 0}, {ArtEffects, 1, 15, 1}}},
    {2, {{ArtBossguy1, 1, 0, 1}, {ArtEffects, 2, 11, 0}}},
    {2, {{ArtBossguy1, 1, 0, 1}, {ArtEffects, 3, 39, 1}}},
    {2, {{ArtBossguy1, 1, 0, 1}, {ArtEffects, 3, 12, 1}}},
    {2, {{ArtBossguy1, 1, 0, 1}, {ArtEffects, 2, 38, 0}}},
    {2, {{ArtBossguy1, 2, -1, 1}, {ArtEffects, 4, 38, -3}}},
    {2, {{ArtBossguy1, 2, -1, 1}, {ArtEffects, 5, 58, -2}}},
    {2, {{ArtBossguy1, 2, -1, 1}, {ArtEffects, 5, 42, -1}}},
    {2, {{ArtBossguy1, 2, -1, 1}, {ArtEffects, 4, 55, -3}}},
    {2, {{ArtBossguy1, 4, -2, 1}, {ArtEffects, 1, -44, -2}}},
    {2, {{ArtBossguy1, 4, -2, 1}, {ArtEffects, 0, -43, -1}}},
    {2, {{ArtBossguy1, 5, -5, 1}, {ArtEffects, 1, -37, -2}}},
    {2, {{ArtBossguy1, 5, -5, 1}, {ArtEffects, 0, -36, -1}}},
    {2, {{ArtBossguy1, 6, -10, 2}, {ArtEffects, 0, -27, -1}}},
    {2, {{ArtBossguy1, 6, -10, 2}, {ArtEffects, 1, -28, -2}}},
    {2, {{ArtBossguy2, 0, -10, 2}, {ArtEffects, 1, -17, -2}}},
    {2, {{ArtBossguy2, 0, -10, 2}, {ArtEffects, 0, -16, -1}}},
    {2, {{ArtBossguy2, 1, -3, 1}, {ArtEffects, 1, -3, -2}}},
    {2, {{ArtBossguy2, 1, -3, 1}, {ArtEffects, 0, -2, -2}}},
};

// type 2 (0x843ec)
const PartList kParts2[21] = {
    {1, {{ArtCyctspr, 0, 0, 0}}},
    {1, {{ArtCyctspr, 1, 2, 1}}},
    {1, {{ArtCyctspr, 2, 3, 1}}},
    {1, {{ArtCyctspr, 3, 2, 0}}},
    {1, {{ArtCyctspr, 4, 0, -1}}},
    {1, {{ArtCyctspr, 5, -1, 0}}},
    {1, {{ArtCyctspr, 6, -1, 0}}},
    {1, {{ArtCyctspr, 7, -1, 0}}},
    {1, {{ArtCyctspr, 8, 1, 1}}},
    {2, {{ArtCyctspr, 0, 0, 0}, {ArtEffects, 1, -3, 0}}},
    {2, {{ArtCyctspr, 0, 0, 0}, {ArtEffects, 0, 5, 2}}},
    {2, {{ArtCyctspr, 0, 0, 0}, {ArtEffects, 0, -2, 2}}},
    {2, {{ArtCyctspr, 0, 0, 0}, {ArtEffects, 1, 4, 1}}},
    {2, {{ArtCyctspr, 1, 2, 1}, {ArtEffects, 2, 13, 0}}},
    {2, {{ArtCyctspr, 1, 2, 1}, {ArtEffects, 3, 19, 1}}},
    {2, {{ArtCyctspr, 1, 2, 1}, {ArtEffects, 3, 15, 1}}},
    {2, {{ArtCyctspr, 1, 2, 1}, {ArtEffects, 2, 18, 0}}},
    {2, {{ArtCyctspr, 2, 3, 1}, {ArtEffects, 4, 26, -1}}},
    {2, {{ArtCyctspr, 2, 3, 1}, {ArtEffects, 5, 27, 0}}},
    {2, {{ArtCyctspr, 2, 3, 1}, {ArtEffects, 5, 32, 0}}},
    {2, {{ArtCyctspr, 2, 3, 1}, {ArtEffects, 4, 29, 0}}},
};

// type 3 (0x848cc)
const PartList kParts3[17] = {
    {1, {{ArtX4x4spr1, 0, 0, 0}}},
    {1, {{ArtX4x4spr1, 1, 3, 0}}},
    {1, {{ArtX4x4spr1, 2, 3, 0}}},
    {1, {{ArtX4x4spr1, 3, 0, 0}}},
    {1, {{ArtX4x4spr1, 4, 1, -1}}},
    {1, {{ArtX4x4spr1, 5, 2, 0}}},
    {1, {{ArtX4x4spr1, 6, -2, 0}}},
    {1, {{ArtX4x4spr1, 7, -5, 0}}},
    {1, {{ArtX4x4spr1, 8, -2, 0}}},
    {2, {{ArtX4x4spr1, 0, 0, 0}, {ArtEffects, 1, -11, -1}}},
    {2, {{ArtX4x4spr1, 0, 0, 0}, {ArtEffects, 0, 9, 0}}},
    {2, {{ArtX4x4spr1, 0, 0, 0}, {ArtEffects, 0, -10, 0}}},
    {2, {{ArtX4x4spr1, 0, 0, 0}, {ArtEffects, 1, 8, -1}}},
    {2, {{ArtX4x4spr1, 1, 3, 0}, {ArtEffects, 2, 14, -1}}},
    {2, {{ArtX4x4spr1, 1, 3, 0}, {ArtEffects, 3, 28, 0}}},
    {2, {{ArtX4x4spr1, 1, 3, 0}, {ArtEffects, 3, 15, 0}}},
    {2, {{ArtX4x4spr1, 1, 3, 0}, {ArtEffects, 2, 26, -1}}},
};

// type 4 (0x844e8)
const PartList kParts4[15] = {
    {1, {{ArtCyctwin, 0, 0, 0}}},
    {1, {{ArtCyctwin, 1, 0, 0}}},
    {1, {{ArtCyctwin, 2, -2, 0}}},
    {1, {{ArtCyctwin, 3, -2, -1}}},
    {1, {{ArtCyctwin, 4, -1, -1}}},
    {1, {{ArtCyctwin, 5, -4, 0}}},
    {1, {{ArtCyctwin, 6, -5, 1}}},
    {1, {{ArtCyctwin, 7, -1, 1}}},
    {1, {{ArtCyctwin, 8, -1, 1}}},
    {2, {{ArtCyctwin, 0, 0, 0}, {ArtEffects, 1, -2, -9}}},
    {2, {{ArtCyctwin, 0, 0, 0}, {ArtEffects, 0, -1, -9}}},
    {2, {{ArtCyctwin, 1, 0, 0}, {ArtEffects, 2, 4, -9}}},
    {2, {{ArtCyctwin, 1, 0, 0}, {ArtEffects, 3, 5, -8}}},
    {2, {{ArtCyctwin, 2, -2, 0}, {ArtEffects, 4, 7, -9}}},
    {2, {{ArtCyctwin, 2, -2, 0}, {ArtEffects, 5, 10, -8}}},
};

// type 5 (0x84cc4)
const PartList kParts5[13] = {
    {1, {{ArtMakocam, 0, 0, 0}}},
    {1, {{ArtMakocam, 1, 2, 0}}},
    {1, {{ArtMakocam, 2, 0, 1}}},
    {1, {{ArtMakocam, 3, -1, 0}}},
    {1, {{ArtMakocam, 4, 0, 0}}},
    {1, {{ArtMakocam, 5, -1, 1}}},
    {1, {{ArtMakocam, 6, -5, 1}}},
    {1, {{ArtMakocam, 7, -6, 1}}},
    {1, {{ArtMakocam, 8, 0, 0}}},
    {2, {{ArtMakocam, 0, 0, 0}, {ArtEffects, 1, -2, -15}}},
    {2, {{ArtMakocam, 0, 0, 0}, {ArtEffects, 0, 0, -14}}},
    {2, {{ArtMakocam, 1, 2, 0}, {ArtEffects, 2, 6, -13}}},
    {2, {{ArtMakocam, 1, 2, 0}, {ArtEffects, 3, 8, -12}}},
};

// type 6 (0x849d4)
const PartList kParts6[9] = {
    {1, {{ArtBtanker1, 0, 0, 0}}},
    {1, {{ArtBtanker1, 1, -1, 1}}},
    {1, {{ArtBtanker1, 2, -1, 1}}},
    {1, {{ArtBtanker1, 3, -1, 1}}},
    {1, {{ArtBtanker1, 4, -1, 1}}},
    {1, {{ArtBtanker1, 5, -1, 2}}},
    {1, {{ArtBtanker1, 6, -7, 2}}},
    {1, {{ArtBtanker2, 0, -5, 2}}},
    {1, {{ArtBtanker2, 1, 2, 1}}},
};

// type 7 (0x84db4)
const PartList kParts7[9] = {
    {1, {{ArtCubvspr1, 0, 0, 0}}},
    {1, {{ArtCubvspr1, 1, 7, 0}}},
    {1, {{ArtCubvspr1, 2, 5, 0}}},
    {1, {{ArtCubvspr1, 3, 3, -1}}},
    {1, {{ArtCubvspr1, 4, 3, -1}}},
    {1, {{ArtCubvspr1, 5, 2, -2}}},
    {1, {{ArtCubvspr1, 6, 0, -2}}},
    {1, {{ArtCubvspr2, 0, 0, -2}}},
    {1, {{ArtCubvspr2, 1, 3, -2}}},
};

// type 8 (0x84d48)
const PartList kParts8[9] = {
    {1, {{ArtCab1spr, 0, 0, 0}}},
    {1, {{ArtCab1spr, 1, 7, 1}}},
    {1, {{ArtCab1spr, 2, 5, 0}}},
    {1, {{ArtCab1spr, 3, 2, 0}}},
    {1, {{ArtCab1spr, 4, 0, 0}}},
    {1, {{ArtCab1spr, 5, 0, 0}}},
    {1, {{ArtCab1spr, 6, -5, 0}}},
    {1, {{ArtCab1spr, 7, -6, 0}}},
    {1, {{ArtCab1spr, 8, -1, 0}}},
};

// type 9 (0x84e20)
const PartList kParts9[9] = {
    {1, {{ArtCompspr, 0, 0, 0}}},
    {1, {{ArtCompspr, 1, 3, 0}}},
    {1, {{ArtCompspr, 2, 2, 0}}},
    {1, {{ArtCompspr, 3, 0, -1}}},
    {1, {{ArtCompspr, 4, 0, -1}}},
    {1, {{ArtCompspr, 5, 0, -1}}},
    {1, {{ArtCompspr, 6, -3, -1}}},
    {1, {{ArtCompspr, 7, -4, -1}}},
    {1, {{ArtCompspr, 8, 0, -1}}},
};

// type 10 (0x84968)
const PartList kParts10[9] = {
    {1, {{ArtOff2, 0, 0, 0}}},
    {1, {{ArtOff2, 1, 2, 0}}},
    {1, {{ArtOff2, 2, 2, 1}}},
    {1, {{ArtOff2, 3, 1, 0}}},
    {1, {{ArtOff2, 4, 0, -1}}},
    {1, {{ArtOff2, 5, 1, -1}}},
    {1, {{ArtOff2, 6, -1, 0}}},
    {1, {{ArtOff2, 7, -4, 0}}},
    {1, {{ArtOff2, 8, -1, -1}}},
};

// type 11 (0x84e8c)
const PartList kParts11[9] = {
    {1, {{ArtSpinspr1, 0, 0, 0}}},
    {1, {{ArtSpinspr1, 1, -7, 0}}},
    {1, {{ArtSpinspr1, 2, -7, -1}}},
    {1, {{ArtSpinspr1, 3, -7, -2}}},
    {1, {{ArtSpinspr1, 4, -5, -4}}},
    {1, {{ArtSpinspr1, 5, -5, -5}}},
    {1, {{ArtSpinspr1, 6, -8, -6}}},
    {1, {{ArtSpinspr1, 7, -9, -6}}},
    {1, {{ArtSpinspr2, 0, 0, -6}}},
};

// type 12 (0x84f64)
const PartList kParts12[9] = {
    {1, {{ArtBlimspr1, 0, 0, 0}}},
    {1, {{ArtBlimspr1, 1, 3, 1}}},
    {1, {{ArtBlimspr1, 2, 3, 2}}},
    {1, {{ArtBlimspr1, 3, -2, 3}}},
    {1, {{ArtBlimspr1, 4, -3, 3}}},
    {1, {{ArtBlimspr2, 0, -3, 3}}},
    {1, {{ArtBlimspr2, 1, -7, 2}}},
    {1, {{ArtBlimspr2, 2, -6, 1}}},
    {1, {{ArtBlimspr2, 3, 1, 0}}},
};

// type 13 (0x84fd0)
const PartList kParts13[9] = {
    {1, {{ArtFalcspr, 0, 0, 0}}},
    {1, {{ArtFalcspr, 1, -5, 0}}},
    {1, {{ArtFalcspr, 2, -6, -1}}},
    {1, {{ArtFalcspr, 3, -1, -1}}},
    {1, {{ArtFalcspr, 4, -1, -1}}},
    {1, {{ArtFalcspr, 5, -7, -1}}},
    {1, {{ArtFalcspr, 6, -13, -2}}},
    {1, {{ArtFalcspr, 7, -13, -2}}},
    {1, {{ArtFalcspr, 8, 0, -2}}},
};

// type 14 (0x8456c)
const PartList kParts14[9] = {
    {1, {{ArtChopspr1, 0, 0, 0}}},
    {1, {{ArtChopspr1, 1, 0, 0}}},
    {1, {{ArtChopspr1, 2, 0, 0}}},
    {1, {{ArtChopspr1, 3, 1, -1}}},
    {1, {{ArtChopspr1, 4, 0, -1}}},
    {1, {{ArtChopspr1, 5, -1, -1}}},
    {1, {{ArtChopspr1, 6, -3, -1}}},
    {1, {{ArtChopspr1, 7, -4, -1}}},
    {1, {{ArtChopspr1, 8, 0, -1}}},
};

// type 15 (0x845d8)
const PartList kParts15[9] = {
    {1, {{ArtRmbkspr, 0, 0, 0}}},
    {1, {{ArtRmbkspr, 1, -1, -1}}},
    {1, {{ArtRmbkspr, 2, -1, -1}}},
    {1, {{ArtRmbkspr, 3, 1, -1}}},
    {1, {{ArtRmbkspr, 4, 0, -2}}},
    {1, {{ArtRmbkspr, 5, -1, -1}}},
    {1, {{ArtRmbkspr, 6, -4, -1}}},
    {1, {{ArtRmbkspr, 7, -5, 0}}},
    {1, {{ArtRmbkspr, 8, 0, 0}}},
};

// type 16 (0x84ef8)
const PartList kParts16[9] = {
    {1, {{ArtNomtspr, 0, 0, 0}}},
    {1, {{ArtNomtspr, 1, 6, 1}}},
    {1, {{ArtNomtspr, 2, 4, 1}}},
    {1, {{ArtNomtspr, 3, 0, 0}}},
    {1, {{ArtNomtspr, 4, 0, 0}}},
    {1, {{ArtNomtspr, 5, 0, 0}}},
    {1, {{ArtNomtspr, 6, -2, 0}}},
    {1, {{ArtNomtspr, 7, -3, 0}}},
    {1, {{ArtNomtspr, 8, 0, -1}}},
};

// type 17 (0x850a8)
const PartList kParts17[9] = {
    {1, {{ArtTargspr1, 0, 0, 30}}},
    {1, {{ArtTargspr1, 1, 3, 31}}},
    {1, {{ArtTargspr1, 2, 2, 31}}},
    {1, {{ArtTargspr1, 3, -2, 31}}},
    {1, {{ArtTargspr1, 4, 1, 30}}},
    {1, {{ArtTargspr1, 5, 3, 31}}},
    {1, {{ArtTargspr1, 6, -2, 31}}},
    {1, {{ArtTargspr1, 7, -5, 31}}},
    {1, {{ArtTargspr1, 8, 1, 31}}},
};

// type 18 (0x84644)
const PartList kParts18[9] = {
    {1, {{ArtYzbkspr, 0, 0, 0}}},
    {1, {{ArtYzbkspr, 1, -6, 0}}},
    {1, {{ArtYzbkspr, 2, -5, 0}}},
    {1, {{ArtYzbkspr, 3, -2, -1}}},
    {1, {{ArtYzbkspr, 4, -1, -1}}},
    {1, {{ArtYzbkspr, 5, -4, 0}}},
    {1, {{ArtYzbkspr, 6, -9, 0}}},
    {1, {{ArtYzbkspr, 7, -11, 1}}},
    {1, {{ArtYzbkspr, 8, 0, 1}}},
};

// type 19 (0x85114)
const PartList kParts19[9] = {
    {1, {{ArtMonstspr, 0, 0, 0}}},
    {1, {{ArtMonstspr, 1, 2, 1}}},
    {1, {{ArtMonstspr, 2, 0, 0}}},
    {1, {{ArtMonstspr, 3, -3, 0}}},
    {1, {{ArtMonstspr, 4, -1, 0}}},
    {1, {{ArtMonstspr, 5, 1, 0}}},
    {1, {{ArtMonstspr, 6, -2, 0}}},
    {1, {{ArtMonstspr, 7, -4, 0}}},
    {1, {{ArtMonstspr, 8, 0, 0}}},
};

// type 20 (0x85180)
const PartList kParts20[9] = {
    {1, {{ArtJitnspr, 0, 0, 0}}},
    {1, {{ArtJitnspr, 1, 6, 0}}},
    {1, {{ArtJitnspr, 2, 6, 0}}},
    {1, {{ArtJitnspr, 3, 2, 0}}},
    {1, {{ArtJitnspr, 4, -1, 0}}},
    {1, {{ArtJitnspr, 5, -1, 0}}},
    {1, {{ArtJitnspr, 6, -1, 1}}},
    {1, {{ArtJitnspr, 7, -1, 2}}},
    {1, {{ArtJitnspr, 8, 0, 2}}},
};

// type 17 turret (0x85084)
const PartList kTurretParts[9] = {
    {1, {{ArtTargspr2, 0, 0, 0}}},
    {1, {{ArtTargspr2, 1, 3, 0}}},
    {1, {{ArtTargspr2, 2, 5, 0}}},
    {1, {{ArtTargspr2, 3, 4, 0}}},
    {1, {{ArtTargspr2, 4, 4, 0}}},
    {1, {{ArtTargspr2, 5, 7, 0}}},
    {1, {{ArtTargspr2, 6, 6, 0}}},
    {1, {{ArtTargspr2, 7, 2, 0}}},
    {1, {{ArtTargspr2, 8, 1, 0}}},
};

// vehicle_draw_fire lists fireA 0x851dc / fireB 0x85238
const PartList kFireParts[2][8] = {{
    {1, {{ArtFire, 0, 0, 0}}},
    {1, {{ArtFire, 1, 0, -1}}},
    {1, {{ArtFire, 2, 2, -1}}},
    {1, {{ArtFire, 3, -2, 2}}},
    {1, {{ArtFire, 4, -1, 2}}},
    {1, {{ArtFire, 5, -1, 2}}},
    {1, {{ArtFire, 6, 1, 1}}},
    {1, {{ArtFire, 6, 1, 1}}},  // padding (fireA has 7 entries)
}, {
    {1, {{ArtFire, 7, 0, 0}}},
    {1, {{ArtFire, 8, 0, 0}}},
    {1, {{ArtFire, 9, 0, 0}}},
    {1, {{ArtFire, 10, 0, 0}}},
    {1, {{ArtFire, 11, 0, 0}}},
    {1, {{ArtFire, 12, 0, 0}}},
    {1, {{ArtFire, 13, 0, 0}}},
    {1, {{ArtFire, 13, 0, 0}}},
}};

// Pedestrian part tables, transcribed from the executable's data (tools: the
// pointer tables of notes/actors_spec.md §5.7).
// type 8 walk (ped_draw_walk 0x1c0dc) (0x85778)
const PartList kPedWalk8[16] = {
    {1, {{ArtPed1, 0, 0, 0}}},
    {1, {{ArtPed1, 1, 2, -1}}},
    {1, {{ArtPed1, 2, 2, -2}}},
    {1, {{ArtPed1, 3, 2, -1}}},
    {1, {{ArtPed1, 4, 3, -1}}},
    {1, {{ArtPed1, 5, 0, -1}}},
    {1, {{ArtPed1, 6, 1, -2}}},
    {1, {{ArtPed1, 7, 1, -2}}},
    {1, {{ArtPed1, 8, -3, -3}}},
    {1, {{ArtPed1, 9, -1, -4}}},
    {1, {{ArtPed1, 10, 1, -3}}},
    {1, {{ArtPed1, 11, 2, -3}}},
    {1, {{ArtPed1, 12, 5, -3}}},
    {1, {{ArtPed1, 13, 2, -3}}},
    {1, {{ArtPed1, 14, 2, -3}}},
    {1, {{ArtPed1, 15, 1, -3}}},
};

// type 7 walk (0x857b8)
const PartList kPedWalk7[16] = {
    {1, {{ArtPed2, 16, 1, -1}}},
    {1, {{ArtPed2, 17, 1, -2}}},
    {1, {{ArtPed2, 18, 1, -3}}},
    {1, {{ArtPed2, 19, 1, -3}}},
    {1, {{ArtPed2, 20, -1, -2}}},
    {1, {{ArtPed2, 21, 0, -2}}},
    {1, {{ArtPed2, 22, 0, -3}}},
    {1, {{ArtPed2, 23, -1, -4}}},
    {1, {{ArtPed2, 24, -2, -4}}},
    {1, {{ArtPed2, 25, -2, -4}}},
    {1, {{ArtPed2, 26, -1, -4}}},
    {1, {{ArtPed2, 27, 0, -4}}},
    {1, {{ArtPed2, 28, 3, -3}}},
    {1, {{ArtPed2, 29, 3, -3}}},
    {1, {{ArtPed2, 30, 4, -4}}},
    {1, {{ArtPed3, 0, 2, -4}}},
};

// type 4 poses; type 8 state 5 (0x85678)
const PartList kPedPoses[10] = {
    {1, {{ArtPed1, 31, 1, -3}}},
    {1, {{ArtPed1, 32, 3, -3}}},
    {1, {{ArtPed2, 0, 0, -4}}},
    {1, {{ArtPed2, 3, 1, -6}}},
    {1, {{ArtPed2, 8, 1, -4}}},
    {1, {{ArtPed2, 9, 1, -3}}},
    {1, {{ArtPed2, 12, 1, -5}}},
    {1, {{ArtPed2, 13, 1, -5}}},
    {1, {{ArtPed3, 5, 2, -3}}},
    {1, {{ArtPed3, 8, -3, -2}}},
};

// type 8 state 4, type 12 (0x85728)
const PartList kPedPause[1] = {
    {1, {{ArtPed1, 30, 1, 1}}},
};

// type 10 fare [look + wave] (0x85638)
const PartList kPedFare[16] = {
    {1, {{ArtPed1, 25, -2, -9}}},
    {1, {{ArtPed1, 26, 1, -8}}},
    {1, {{ArtPed2, 1, 0, -7}}},
    {1, {{ArtPed2, 2, 1, -6}}},
    {1, {{ArtPed2, 4, 0, -9}}},
    {1, {{ArtPed2, 5, -1, -8}}},
    {1, {{ArtPed2, 10, 1, -5}}},
    {1, {{ArtPed2, 11, 3, -6}}},
    {1, {{ArtPed2, 14, 2, -9}}},
    {1, {{ArtPed2, 15, 3, -6}}},
    {1, {{ArtPed3, 1, 3, -5}}},
    {1, {{ArtPed3, 2, 3, -9}}},
    {1, {{ArtPed3, 3, 0, -6}}},
    {1, {{ArtPed3, 4, 1, -9}}},
    {1, {{ArtPed3, 10, -3, -6}}},
    {1, {{ArtPed3, 11, -1, -6}}},
};

// type 3 (frame 7 with its muzzle flash, 0x1ca64) (0x856b8)
const PartList kPedManhole[8] = {
    {1, {{ArtPed3, 17, -1, 24}}},
    {1, {{ArtPed3, 18, -1, 17}}},
    {1, {{ArtPed3, 19, 0, 10}}},
    {1, {{ArtPed3, 20, 1, 9}}},
    {1, {{ArtPed3, 21, -2, 10}}},
    {1, {{ArtPed3, 22, -3, 5}}},
    {1, {{ArtPed3, 23, -4, 4}}},
    {2, {{ArtPed3, 20, 1, 9}, {ArtPed3, 31, -2, 3}}},
};

// type 5 / type 8 state 2 (frame 1 with its muzzle flash, 0x1d514) (0x856e4)
const PartList kPedGunman[3] = {
    {1, {{ArtPed1, 16, 1, -3}}},
    {2, {{ArtPed1, 16, 1, -3}, {ArtPed3, 29, 1, -17}}},
    {1, {{ArtPed1, 17, 0, -3}}},
};

// type 9 / ped_throw_seq 0x1f040 (0x8573c)
const PartList kPedThrower[3] = {
    {1, {{ArtPed1, 31, 1, -3}}},
    {1, {{ArtPed1, 27, 3, 0}}},
    {1, {{ArtPed1, 28, 5, -9}}},
};

// type 6 (0x85768)
const PartList kPedFaller[4] = {
    {1, {{ArtPed1, 22, 0, -7}}},
    {1, {{ArtPed1, 23, 1, -3}}},
    {1, {{ArtPed1, 24, 1, 13}}},
    {1, {{ArtPed1, 29, 2, 1}}},
};

// flying body (states 5/7/9, type 14) (0x856a4)
const PartList kPedFlying[2] = {
    {1, {{ArtPed3, 6, 0, -7}}},
    {1, {{ArtPed3, 7, -1, -4}}},
};

// corpse, still (0x856ac)
const PartList kPedCorpse[1] = {
    {1, {{ArtPed3, 28, 0, 25}}},
};

// corpse, twitching (0x856b0)
const PartList kPedCorpseTwitch[2] = {
    {1, {{ArtPed3, 26, 0, 21}}},
    {1, {{ArtPed3, 27, 0, 22}}},
};

// thrown, spinning (state 3) (0x8572c)
const PartList kPedThrown[4] = {
    {1, {{ArtPed1, 18, 2, -3}}},
    {1, {{ArtPed1, 19, 1, 5}}},
    {1, {{ArtPed1, 20, 0, 9}}},
    {1, {{ArtPed1, 21, 2, 11}}},
};

// knocked over (state 8) (0x85748)
const PartList kPedKnockedOver[6] = {
    {1, {{ArtPed1, 18, 2, -3}}},
    {1, {{ArtPed1, 19, 1, 5}}},
    {1, {{ArtPed1, 20, 0, 9}}},
    {1, {{ArtPed1, 21, 2, 11}}},
    {1, {{ArtPed2, 1, 0, -7}}},
    {1, {{ArtPed2, 25, -2, -4}}},
};

// death twitch (state 4) (0x85760)
const PartList kPedDeathTwitch[2] = {
    {1, {{ArtPed3, 24, -2, -1}}},
    {1, {{ArtPed3, 25, -3, -1}}},
};

// run under (state 2) (0x85714)
const PartList kPedRunUnder[5] = {
    {1, {{ArtPed3, 12, -1, -11}}},
    {1, {{ArtPed3, 13, 1, -17}}},
    {1, {{ArtPed3, 14, 0, -8}}},
    {1, {{ArtPed3, 15, -3, 8}}},
    {1, {{ArtPed3, 16, -3, 20}}},
};

// collapse (state 6, PEDH4) (0x856f0)
const PartList kPedCollapse[9] = {
    {1, {{ArtPed4, 0, -7, -5}}},
    {1, {{ArtPed4, 1, -8, -4}}},
    {1, {{ArtPed4, 2, -8, -3}}},
    {1, {{ArtPed4, 3, -8, 1}}},
    {1, {{ArtPed4, 4, -9, 4}}},
    {1, {{ArtPed4, 5, -9, 9}}},
    {1, {{ArtPed4, 6, -10, 14}}},
    {1, {{ArtPed4, 7, -9, 19}}},
    {1, {{ArtPed4, 8, -5, 25}}},
};

// type 13 (0x856d8)
const PartList kPedGetUp[3] = {
    {1, {{ArtPed3, 18, -1, 17}}},
    {1, {{ArtPed3, 19, 0, 10}}},
    {1, {{ArtPed1, 24, 1, 13}}},
};

// type 11 (HOVRSET / SLUMLORD) (0x841a8)
const PartList kPedBoss[3] = {
    {1, {{ArtPedSpecial, 0, 0, 0}}},
    {1, {{ArtPedSpecial, 1, 0, 0}}},
    {1, {{ArtPedSpecial, 2, 0, 0}}},
};

const std::array<std::span<const PartList>, 21> kTypeParts = {
    kParts0, kParts1, kParts2, kParts3, kParts4, kParts5, kParts6, kParts7, kParts8, kParts9, kParts10,
    kParts11, kParts12, kParts13, kParts14, kParts15, kParts16, kParts17, kParts18, kParts19, kParts20,
};

}  // namespace

std::span<const PartList> vehicle_part_table(int type) {
    if (type < 0 || type >= static_cast<int>(kTypeParts.size())) return {};
    return kTypeParts[static_cast<size_t>(type)];
}

const PartList& turret_parts(int view) { return kTurretParts[static_cast<size_t>(view < 0 ? 0 : view > 8 ? 8 : view)]; }

std::span<const PartList> ped_part_table(PedTable t) {
    switch (t) {
        case PedTable::Walk8: return kPedWalk8;
        case PedTable::Walk7: return kPedWalk7;
        case PedTable::Poses: return kPedPoses;
        case PedTable::Pause: return kPedPause;
        case PedTable::Fare: return kPedFare;
        case PedTable::Manhole: return kPedManhole;
        case PedTable::Gunman: return kPedGunman;
        case PedTable::Thrower: return kPedThrower;
        case PedTable::Faller: return kPedFaller;
        case PedTable::Flying: return kPedFlying;
        case PedTable::Corpse: return kPedCorpse;
        case PedTable::CorpseTwitch: return kPedCorpseTwitch;
        case PedTable::Thrown: return kPedThrown;
        case PedTable::KnockedOver: return kPedKnockedOver;
        case PedTable::DeathTwitch: return kPedDeathTwitch;
        case PedTable::RunUnder: return kPedRunUnder;
        case PedTable::Collapse: return kPedCollapse;
        case PedTable::GetUp: return kPedGetUp;
        case PedTable::Boss: return kPedBoss;
    }
    return {};
}

const PartList& fire_parts(int list, int f) {
    return kFireParts[static_cast<size_t>(list & 1)][static_cast<size_t>(f < 0 ? 0 : f > 7 ? 7 : f)];
}

ActorArt::ActorArt(const GameData& data, const EnemyTables& enemy, int city) {
    auto load = [&](ArtSet s) {
        if (!banks_[s].frames.empty()) return;  // the original loads a shared type twice; same result
        const char* name = kArtFiles[s];
        if (name && data.exists(name)) banks_[s] = decode_spr(data.read(name), PixelOrder::Linear);
    };
    if (city >= 0 && city < kEnemyLevels) {
        for (int g = 0; g < kEnemyGroups; ++g) {
            int t = enemy.type[static_cast<size_t>(city)][static_cast<size_t>(g)];
            if (t < 0 || t >= static_cast<int>(kTypeSets.size())) continue;  // 99 = unused group
            for (ArtSet s : kTypeSets[static_cast<size_t>(t)]) load(s);
        }
    }
    for (ArtSet s : {ArtEffects, ArtFire, ArtExplo, ArtShadow, ArtBlammog}) load(s);
    for (int s = ArtCannon1; s <= ArtSpike; ++s) load(static_cast<ArtSet>(s));
    if (city >= 0 && city < 6) {  // level_load_actors: the zone's pedestrian list
        const auto& files = kPedFiles[static_cast<size_t>(kZonePedList[city])];
        for (size_t i = 0; i < 5; ++i) {
            if (files[i] && data.exists(files[i]))
                banks_[ArtPed1 + i] = decode_spr(data.read(files[i]), PixelOrder::Linear);
        }
    }
}

}  // namespace q
