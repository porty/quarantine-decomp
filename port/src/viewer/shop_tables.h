#pragma once
// Small numeric tables of SKIPIT.EXE used to draw the shops
// (notes/frontend_spec.md §5.3, §7.4). A test checks them against the
// player's executable (tests/test_bays.cpp).

namespace q::shop_tables {

// INAMES frames of the Weapon King list: name (0x83eb8) and unit label
// (0x83f00), index cat*6 + owned level.
constexpr int kWkName[36] = {16, 13, 47, 14, 15, 99, 20, 17, 18, 19, 48, 99, 24, 21, 53, 22, 23, 99,
                             28, 25, 26, 27, 49, 99, 31, 30, 29, 99, 99, 99, 31, 50, 51, 52, 99, 99};
constexpr int kWkUnit[36] = {0, 33, 33, 33, 33, 99, 0, 35, 36, 37, 36, 99, 0, 38, 38, 38, 38, 99,
                             0, 39, 39, 39, 39, 99, 0, 40, 41, 99, 99, 99, 0, 46, 46, 46, 46, 99};
// Item icons 0x83f48 {item frame, ammo frame, bank} per cat*5 + slot; bank
// 0..3 = the icon_ banks, -1 = no item.
struct WkIcon { int item, ammo, bank; };
constexpr WkIcon kWkIcon[30] = {
    {0, 1, 0},  {6, 7, 0},   {2, 3, 0},   {4, 5, 0},   {99, 99, -1},
    {8, 9, 0},  {10, 11, 0}, {12, 13, 0}, {4, 5, 2},   {99, 99, -1},
    {0, 1, 1},  {6, 7, 1},   {2, 3, 1},   {4, 5, 1},   {99, 99, -1},
    {8, 9, 1},  {10, 11, 1}, {12, 13, 1}, {0, 1, 3},   {99, 99, -1},
    {2, 3, 2},  {0, 1, 2},   {99, 99, -1}, {99, 99, -1}, {99, 99, -1},
    {6, 7, 2},  {8, 9, 2},   {10, 11, 2}, {12, 13, 2}, {99, 99, -1},
};
// Repairman: INAMES battery names by type (0x84048), armour names (0x84058),
// RICONS item icons (0x84078) and quantity-mode icons (0x840e8) per
// cat*3 + slot, INAMES quantity units per cat*4 + slot (0x840ac).
constexpr int kRepBatteryName[4] = {20, 1, 2, 3};
constexpr int kRepArmourName[4] = {4, 8, 9, 10};
constexpr int kRepIcon[12] = {7, 7, 7, 0, 1, 2, 3, 4, 5, 6, 6, 6};
constexpr int kRepQtyIcon[12] = {7, 7, 7, 0, 0, 11, 0, 0, 0, 6, 0, 0};
constexpr int kRepUnit[16] = {0, 0, 0, 0, 40, 40, 40, 0, 38, 38, 38, 0, 35, 35, 35, 7};
// Text styles per category (0x89e6c, 0x89e7c) and style -> {half, BFONT bank} (0x89e50).
constexpr int kWkStyle[6] = {1, 3, 4, 5, 6, 2};
constexpr int kRepStyle[4] = {0, 3, 4, 1};
constexpr int kStyleFont[8][2] = {{0, 0}, {1, 0}, {0, 1}, {1, 1}, {0, 2}, {1, 2}, {0, 3}, {1, 3}};
// Highlight records {source colour, destination entries} (0x83df0, 0x83e60).
constexpr int kWkHighlight[13][4] = {
    {0xc0, 0xf0, 0xf7, 0xfd}, {0xd0, 0xf1, 0xf8, 0xfd}, {0xe8, 0xf2, 0xf9, 0xfd}, {0x01, 0xf3, 0xfa, 0xfd},
    {0x80, 0xf4, 0xfb, 0xfd}, {0x90, 0xf5, 0xfc, 0xfd}, {0x4b, 0xf6, 0xf7, 0xfd}, {0x4b, 0xfe, 0xfe, 0xfe},
    {0x4b, 0xff, 0xff, 0xff}, {0x4b, 0xdf, 0xdf, 0xdf}, {0x4b, 0xde, 0xde, 0xde}, {0x4b, 0xdd, 0xdd, 0xdd},
    {0x4b, 0xdc, 0xdc, 0xdc}};
constexpr int kRepHighlight[10][4] = {
    {0x4b, 0xf0, 0xfd, 0xfd}, {0xd0, 0xf1, 0xfd, 0xfd}, {0xe8, 0xf2, 0xfd, 0xfd}, {0xc0, 0xf3, 0xfd, 0xfd},
    {0x4b, 0xfe, 0xfe, 0xfe}, {0x4b, 0xff, 0xff, 0xff}, {0x4b, 0xdf, 0xdf, 0xdf}, {0x4b, 0xde, 0xde, 0xde},
    {0x4b, 0xdd, 0xdd, 0xdd}, {0x4b, 0xdc, 0xdc, 0xdc}};

}  // namespace q::shop_tables
