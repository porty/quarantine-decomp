#include "world/collision.h"

#include <algorithm>
#include <cmath>

#include "world/fixed.h"

namespace q {
namespace {

const Block* block_at(const Level& lv, int x, int y, MapCell* cell_out = nullptr) {
    MapCell c = lv.map.at(x >> 9, y >> 9);
    if (cell_out) *cell_out = c;
    return lv.blocks.for_cell(c);
}

uint8_t style_flags(const Level& lv, Style st) {
    if (st.set >= 15 || st.sprite >= 12) return 0;  // animated (remapped) sets read garbage in the original
    return lv.texture_flags.flags[st.set][st.sprite];
}

bool in_rect(int px, int py, int x0, int x1, int y0, int y1) {
    return std::min(x0, x1) <= px && px <= std::max(x0, x1) && std::min(y0, y1) <= py && py <= std::max(y0, y1);
}

// "a within (lo, hi)" with wrap, as used for the ±91° and ±45° windows.
bool angle_between(int a, int lo, int hi) {
    return lo < hi ? (lo < a && a < hi) : (lo > hi && (a > lo || a < hi));
}

}  // namespace

int compass_deg(int x, int y) {
    if (x == 0 && y == 0) return 0;
    double d = std::atan2(static_cast<double>(x), static_cast<double>(y)) * 180.0 / 3.14159265358979323846;
    int a = static_cast<int>(std::lround(d));
    return ((a % 360) + 360) % 360;
}

int floor_height_below(const Level& lv, int x, int y, int zref) {
    const Block* b = block_at(lv, x, y);
    if (!b) return 0;
    int lx = x & 511, ly = y & 511, best = 32000;
    for (const Floor& f : b->floors) {
        if (f.vy(0) >= f.vy(2)) continue;
        if (f.vx(0) <= lx && lx <= f.vx(2) && f.vy(0) <= ly && ly <= f.vy(2)) {
            int z = f.z();
            if (z < best && z >= zref) best = z;
        }
    }
    return best == 32000 ? 0 : best;
}

int roof_height_above(const Level& lv, int x, int y, int camz) {
    const Block* b = block_at(lv, x, y);
    if (!b) return 0;
    int lx = x & 511, ly = y & 511, best = 0;
    bool found = false;
    for (const Floor& f : b->floors) {
        if (f.vy(0) <= f.vy(2)) continue;
        if (!in_rect(lx, ly, f.vx(3), f.vx(1), f.vy(3), f.vy(1))) continue;
        int v = f.height * 4 - 20;
        if (v <= camz && (!found || v > best)) { best = v; found = true; }
    }
    return found ? best : 0;
}

int lowest_ground(const Level& lv, int x, int y) {
    const Block* b = block_at(lv, x, y);
    if (!b) return 0;  // empty cell
    int lx = x & 511, ly = y & 511, best = -32000;
    for (const Floor& f : b->floors) {
        if (f.vy(0) >= f.vy(2)) continue;
        if (f.vx(0) <= lx && lx <= f.vx(2) && f.vy(0) <= ly && ly <= f.vy(2)) best = std::max(best, f.z());
    }
    return best;
}

bool collide_sweep_block_walls(const Level& lv, int px, int py, int dx, int dy, int ref_z, WallHit& hit) {
    const int D = compass_deg(-dx, -dy);  // direction of motion
    int lo = D - 91, hi = D + 91;
    if (lo < 0) lo += 360;
    if (hi > 359) hi -= 360;

    int cell_x = px >> 9, cell_y = py >> 9;
    int cx0 = px & ~511, cy0 = py & ~511;
    int lx = px & 511, ly = py & 511;
    int DX = dx, DY = dy;
    const int DXo = dx, DYo = dy;

    for (int pass = 0; pass < 2; ++pass) {
        MapCell cell = lv.map.at(cell_x, cell_y);
        const Block* blk = lv.blocks.for_cell(cell);
        if (blk && !blk->walls.empty()) {
            const auto& styles = blk->styles[static_cast<size_t>(cell.variant())];
            size_t st = blk->floors.size();
            for (const Wall& w : blk->walls) {
                Style style = st < styles.size() ? styles[st] : Style{};
                if (ref_z < w.z && w.z - w.height < ref_z) {
                    int wang = compass_deg(-w.dy, w.dx);  // atan2_deg(dx, -dy): normal into the wall
                    bool front = angle_between(wang, lo, hi);
                    uint8_t fl = style_flags(lv, style);
                    if ((fl & TextureFlags::DoubleSided) || front) {
                        int wdx = w.len * w.dx, wdy = w.len * w.dy;
                        bool overlap = std::max(lx, lx + DX) >= std::min<int>(w.x, w.x + wdx) &&
                                       std::min(lx, lx + DX) <= std::max<int>(w.x, w.x + wdx) &&
                                       std::max(ly, ly + DY) >= std::min<int>(w.y, w.y + wdy) &&
                                       std::min(ly, ly + DY) <= std::max<int>(w.y, w.y + wdy);
                        if (overlap) {
                            int hx, hy;
                            bool ok = true;
                            if (wdx == 0) {
                                hx = w.x;
                                hy = (DX ? (w.x - lx) * DYo / (DXo ? DXo : 1) : 0) + ly;
                            } else if (wdy == 0) {
                                hy = w.y;
                                hx = (DY ? (w.y - ly) * DXo / (DYo ? DYo : 1) : 0) + lx;
                            } else {  // diagonal wall, 22.10 slopes; uses the START cell's local point
                                int dxo = DXo ? DXo : 1;
                                int mw = (wdy << 10) / wdx, ms = (DYo << 10) / dxo;
                                int bw = w.y - ((mw * w.x) >> 10);
                                int bs = (py & 511) - (((px & 511) * ms) >> 10);
                                if (ms == mw) ++mw;
                                hx = ((bs - bw) << 10) / (mw - ms);
                                hy = bw + ((mw * hx) >> 10);
                                ok = in_rect(hx, hy, w.x, w.x + wdx, w.y, w.y + wdy) &&
                                     in_rect(hx, hy, lx, lx + DX, ly, ly + DY);
                            }
                            if (ok) {
                                int wa = front ? wang : (wang + 180) % 360;
                                SinCos sc = sincos16(wa * 16);
                                hit.recorded = true;
                                hit.angle = wa;
                                hit.style = style;
                                hit.push_dx8 = ((hx + cx0) - px) * 8 - ((sc.s << 6) >> 11);
                                hit.push_dy8 = ((hy + cy0) - py) * 8 - ((sc.c << 6) >> 11);
                                hit.hit_x = hx + cx0;
                                hit.hit_y = hy + cy0;
                                if (!(fl & TextureFlags::NonSolid)) return true;
                            }
                        }
                    }
                }
                if (w.per_segment_styles()) st += static_cast<size_t>(w.len - 1);
                ++st;
            }
        }
        if (lx + DX >= 0 && lx + DX <= 511 && ly + DY >= 0 && ly + DY <= 511) return false;
        if (lx + DX > 511) { DX = lx + DX - 512; lx = 0; ++cell_x; cx0 += 512; }
        else if (lx + DX < 0) { DX = lx + DX; lx = 512; --cell_x; cx0 -= 512; }
        if (ly + DY > 511) { DY = ly + DY - 512; ly = 0; ++cell_y; cy0 += 512; }
        else if (ly + DY < 0) { DY = ly + DY; ly = 512; --cell_y; cy0 -= 512; }
    }
    return false;
}

}  // namespace q
