#include "world/renderer.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

#include "world/fixed.h"
#include <climits>

namespace q {
namespace {

// Visible-cell offsets in drawing order (0x8a9ba): Chebyshev rings 3, 2, 1, 0;
// inside each ring corners first, then off-axis, then on-axis.
constexpr std::array<std::array<int8_t, 2>, 49> kCellOrder = {{
    {-3, -3}, {3, -3}, {3, 3}, {-3, 3}, {-2, -3}, {2, -3}, {3, -2}, {3, 2}, {2, 3}, {-2, 3}, {-3, 2}, {-3, -2},
    {-1, -3}, {1, -3}, {3, -1}, {3, 1}, {1, 3}, {-1, 3}, {-3, 1}, {-3, -1}, {0, -3}, {3, 0}, {0, 3}, {-3, 0},
    {-2, -2}, {2, -2}, {2, 2}, {-2, 2}, {-1, -2}, {1, -2}, {2, -1}, {2, 1}, {1, 2}, {-1, 2}, {-2, 1}, {-2, -1},
    {0, -2}, {2, 0}, {0, 2}, {-2, 0}, {-1, -1}, {1, -1}, {1, 1}, {-1, 1}, {0, -1}, {1, 0}, {0, 1}, {-1, 0},
    {0, 0},
}};

int16_t s16(int v) { return static_cast<int16_t>(v); }

// bsp_insert_objects (0x3f1f0): push static objects down to the leaves.
void insert_objects(const Block& block, const BlockBsp& bsp, int node, std::vector<int> objs,
                    std::vector<std::vector<int>>& leaves) {
    const BspNode& n = bsp.nodes[static_cast<size_t>(node)];
    if (n.kind == BspNode::Kind::Leaf) {
        leaves[static_cast<size_t>(node)] = std::move(objs);
        return;
    }
    std::vector<int> a, b;  // +0x1c / +0x20 children (back / front in BspNode)
    for (int i : objs) {
        const BlockObject& o = block.objects[static_cast<size_t>(i)];
        bool to_a;
        if (n.kind == BspNode::Kind::Wall)
            to_a = dot32(n.nx, o.x - n.x, n.ny, o.y - n.y) > 0;
        else
            to_a = (o.z - 1) < n.z;
        (to_a ? a : b).insert((to_a ? a : b).begin(), i);
    }
    insert_objects(block, bsp, n.back, std::move(a), leaves);
    insert_objects(block, bsp, n.front, std::move(b), leaves);
}

}  // namespace

Renderer::Renderer(const Level& level) : level_(level) {
    fog_ = build_fog_tables(level_.palette, level_.depth_shade.fog_vga);
    animator_ = TextureAnimator(level_.texture_anims);
    // build_row_dist_table 0x43ff0: depth divisor per screen row (asymmetric by one).
    row_div_.fill(0);
    for (int r = 101; r < 200; ++r) {
        int qv = 0x1400 / (r - 100), t = 0x1400 / qv;
        row_div_[static_cast<size_t>(r)] = t;
        row_div_[static_cast<size_t>(201 - r)] = -t;
    }
    for (size_t b = 0; b < level_.blocks.blocks.size(); ++b) {
        const Block& block = level_.blocks.blocks[b];
        const BlockBsp& bsp = level_.bsp[b];
        std::vector<std::vector<int>> leaves(bsp.nodes.size());
        std::vector<int> all;
        for (size_t i = 0; i < block.objects.size(); ++i) all.push_back(static_cast<int>(i));
        if (bsp.root >= 0) insert_objects(block, bsp, bsp.root, std::move(all), leaves);
        leaf_objects_.push_back(std::move(leaves));
    }
}

void Renderer::setup_view(const Camera& cam) {
    cam_x_ = static_cast<int>(std::floor(cam.x));
    cam_y_ = static_cast<int>(std::floor(cam.y));
    cam_z_ = static_cast<int>(std::floor(cam.z));
    heading_ = wrap_angle(static_cast<int>(std::lround(cam.heading * 16.0)));
    SinCos sc = sincos16(heading_);
    sin_ = sc.s;
    cos_ = sc.c;
    // build_rot_grid_tables (0x30e90): k in units of 32 world units.
    for (int k = 0; k <= 16; ++k) {
        tab_y_[static_cast<size_t>(k)] = {s16((k * sin_) >> 6), s16((k * cos_) >> 6)};
        tab_x_[static_cast<size_t>(k)] = {s16((-k * cos_) >> 6), s16((k * sin_) >> 6)};
    }
}

// xform_points_to_view (0x30cc8)
ViewPoint Renderer::xform(int px, int py) const {
    int dx = px - cam_x_, dy = py - cam_y_;
    return {s16(-((dx * cos_ - dy * sin_) >> 11)), s16((dy * cos_ + dx * sin_) >> 11)};
}

// xform_block_verts (0x30f38): block-local point through the grid tables.
ViewPoint Renderer::xform_local(int lx, int ly, int16_t off_x, int16_t off_z) const {
    size_t i = static_cast<size_t>(std::clamp(lx >> 5, 0, 16));
    size_t j = static_cast<size_t>(std::clamp(ly >> 5, 0, 16));
    return {s16(tab_x_[i].x + tab_y_[j].x - off_x), s16(tab_x_[i].z + tab_y_[j].z - off_z)};
}

void Renderer::render(const Camera& cam, Indexed8& screen, const std::vector<RenderActor>* actors) {
    actors_ = actors;
    setup_view(cam);
    items_.clear();
    object_hits_.clear();
    cells_drawn_ = 0;
    for (const auto& d : kCellOrder) collect_cell(d[0], d[1]);

    draw_sky(screen);
    for (const auto& item : items_) draw_item(item, screen);
}

// One iteration of the render_view_cells loop (0x40ea3..0x410fb).
void Renderer::collect_cell(int dx, int dy) {
    int cell_x = (cam_x_ >> 9) + dx, cell_y = (cam_y_ >> 9) + dy;
    MapCell cell = level_.map.at(cell_x, cell_y);
    const Block* block = level_.blocks.for_cell(cell);
    if (!block) return;
    size_t bi = static_cast<size_t>(cell.block() - 1);

    int x0 = cell_x * kCellSize, y0 = cell_y * kCellSize;
    ViewPoint c = xform(x0 + 256, y0 + 256);
    int zc = c.z + 0x101;
    if (zc <= 0) return;
    int a = std::max(0, std::abs(static_cast<int>(c.x)) - 256);
    if ((a << 8) / zc >= 160) return;

    // V0 = view position of the cell's (0,0) corner, built from the camera
    // cell's corner plus the rotated cell offset, in 16-bit arithmetic.
    ViewPoint o = xform((cam_x_ >> 9) << 9, (cam_y_ >> 9) << 9);
    int rx = dx * tab_x_[16].x + dy * tab_y_[16].x;
    int rz = dx * tab_x_[16].z + dy * tab_y_[16].z;
    int16_t v0x = s16(rx + o.x), v0z = s16(rz + o.z);

    DrawItem base{DrawItem::Kind::Wall, block, 0, cell.variant(), s16(-v0x), s16(-v0z),
                  s16((cam_x_ & 511) - dx * 512), s16((cam_y_ & 511) - dy * 512)};
    const BlockBsp& bsp = level_.bsp[bi];
    // Dynamic objects in this cell go down the BSP too (render_block 0x40499).
    dynamic_leaves_.assign(bsp.nodes.size(), {});
    if (actors_ && bsp.root >= 0) {
        for (size_t i = 0; i < actors_->size(); ++i) {
            const RenderActor& act = (*actors_)[i];
            if ((act.x >> 9) != cell_x || (act.y >> 9) != cell_y) continue;
            int lx = act.x & 511, ly = act.y & 511, lz = act.z - 2;
            int node = bsp.root;
            while (bsp.nodes[static_cast<size_t>(node)].kind != BspNode::Kind::Leaf) {
                const BspNode& nn = bsp.nodes[static_cast<size_t>(node)];
                bool to_a = nn.kind == BspNode::Kind::Wall ? dot32(nn.nx, lx - nn.x, nn.ny, ly - nn.y) > 0 : lz < nn.z;
                node = to_a ? nn.back : nn.front;
            }
            auto& leaf = dynamic_leaves_[static_cast<size_t>(node)];
            leaf.insert(leaf.begin(), static_cast<int>(i));
        }
    }
    if (bsp.root >= 0) visit(*block, bsp, bsp.root, base, leaf_objects_[bi]);
    ++cells_drawn_;
}

// render_block_bsp (0x4012c): far side first; ties draw the +0x20 child first.
void Renderer::visit(const Block& block, const BlockBsp& bsp, int node, const DrawItem& base,
                     const std::vector<std::vector<int>>& leaf_objects) {
    const BspNode& n = bsp.nodes[static_cast<size_t>(node)];
    auto emit = [&](DrawItem::Kind kind, int index) {
        DrawItem it = base;
        it.kind = kind;
        it.index = index;
        items_.push_back(it);
    };
    switch (n.kind) {
        case BspNode::Kind::Wall: {
            int side = dot32(n.nx, base.cam_lx - n.x, n.ny, base.cam_ly - n.y);
            int first = side < 0 ? n.back : n.front, second = side < 0 ? n.front : n.back;
            visit(block, bsp, first, base, leaf_objects);
            emit(DrawItem::Kind::Wall, n.poly);
            visit(block, bsp, second, base, leaf_objects);
            break;
        }
        case BspNode::Kind::Floor: {
            bool below = cam_z_ > n.z;
            int first = below ? n.back : n.front, second = below ? n.front : n.back;
            visit(block, bsp, first, base, leaf_objects);
            emit(DrawItem::Kind::Floor, n.poly);
            visit(block, bsp, second, base, leaf_objects);
            break;
        }
        case BspNode::Kind::Leaf: {
            // render_bsp_objects (0x3ff70): farthest first by squared distance.
            // Static objects are encoded as i >= 0, actors as -1 - i.
            std::vector<std::pair<int, int>> keyed;
            for (int i : leaf_objects[static_cast<size_t>(node)]) {
                const BlockObject& o = block.objects[static_cast<size_t>(i)];
                int ddx = base.cam_lx - o.x, ddy = base.cam_ly - o.y, ddz = cam_z_ - (o.z - 1);
                keyed.emplace_back(ddx * ddx + ddy * ddy + ddz * ddz, i);
            }
            for (int i : dynamic_leaves_[static_cast<size_t>(node)]) {
                const RenderActor& a = (*actors_)[static_cast<size_t>(i)];
                int ddx = base.cam_lx - (a.x & 511), ddy = base.cam_ly - (a.y & 511), ddz = cam_z_ - (a.z - 2);
                keyed.emplace_back(ddx * ddx + ddy * ddy + ddz * ddz, -1 - i);
            }
            std::stable_sort(keyed.begin(), keyed.end(), [](auto& p, auto& q2) { return p.first > q2.first; });
            for (auto& [key, i] : keyed) {
                if (i >= 0) emit(DrawItem::Kind::Object, i);
                else emit(DrawItem::Kind::Actor, -1 - i);
            }
            break;
        }
    }
}

namespace {
constexpr int kWallFogReset = 110;  // fog_distance after every wall
}  // namespace

void Renderer::draw_item(const DrawItem& item, Indexed8& screen) {
    switch (item.kind) {
        case DrawItem::Kind::Wall:
            draw_wall(item, screen);
            fog_distance_ = kWallFogReset;  // 0x40de4: constant, not the previous value
            break;
        case DrawItem::Kind::Floor: draw_floor(item, screen); break;
        case DrawItem::Kind::Object: draw_object(item, screen); break;
        case DrawItem::Kind::Actor: draw_actor(item, screen); break;
    }
}


// ---------------------------------------------------------------------------
// Drawing (renderer_spec §4-§7). Integer arithmetic follows the original;
// one-pixel pipeline lags and a few out-of-bounds reads are not reproduced.

namespace {


int proj_x(int vx, int vz) { return static_cast<int16_t>((vx * 256) / std::max(vz, 12) + 160); }
int proj_y(int h, int cam_z, int vz) { return static_cast<int16_t>(((h - cam_z) * 256) / std::max(vz, 12) + 100); }

// vstep_tab 0x9d500: 128 texels over h rows, 22.10.
uint32_t vstep_for(int h) { return h < 3 ? 0xFFFFu : static_cast<uint32_t>(0x20000 / std::min(h, 1199)); }

// atan2_deg as used for wall.angle = atan2_deg(dx, -dy): whole degrees, 0 = +x, 90 = +y.
int wall_angle(const Wall& w) {
    double deg = std::atan2(static_cast<double>(-w.dy), static_cast<double>(w.dx)) * 180.0 / 3.14159265358979323846;
    int a = static_cast<int>(std::floor(deg + 0.5));
    return (a % 360 + 360) % 360;
}


}  // namespace

bool Renderer::in_view_x(int x) const { return view_.x0 <= x && x <= view_.x1; }

int Renderer::row_divisor(int y) const {
    return (y >= 0 && y < static_cast<int>(row_div_.size())) ? row_div_[static_cast<size_t>(y)] : 0;
}

const Indexed8* Renderer::wall_texture(Style st, uint8_t& flags) const {
    flags = 0;
    st = animator_.resolve(st);
    if (st.set >= 15) return nullptr;
    const auto& frames = level_.sprite_sets[st.set].frames;
    if (st.sprite >= frames.size()) return nullptr;
    if (st.sprite < 12) flags = level_.texture_flags.flags[st.set][st.sprite];
    return &frames[st.sprite];
}

void Renderer::draw_sky(Indexed8& screen) {
    const uint8_t fill = fog_.fill;
    if (level_.city == 5) {  // zone_has_sky = 1 1 1 1 1 0
        screen.clear(fill);
        return;
    }
    int hs = (heading_ & 0xFFF0) / 18;
    int s = (6000 - hs) % 80;
    int voff = std::max(cam_z_ >> 2, 0);
    for (int y = view_.y0; y < view_.y1; ++y) {
        int sr = y + voff;
        uint8_t* row = &screen.px[static_cast<size_t>(y) * kScreenW];
        if (y >= 100 || sr >= 100) {
            std::fill(row, row + kScreenW, fill);
            continue;
        }
        for (int x = 0; x < kScreenW; ++x) row[x] = level_.sky.at((x + 4 * s) % kScreenW, sr);
    }
}

// wall_draw_segment 0x41d9c / wall_draw_slices 0x42258 + wall_draw_span/multi.
void Renderer::draw_wall(const DrawItem& item, Indexed8& screen) {
    const Block& blk = *item.block;
    const Wall& w = blk.walls[static_cast<size_t>(item.index)];
    if (w.len <= 0) return;
    const bool multi = w.per_segment_styles();

    // Fog by viewing angle (render_draw_list 0x40cb4): glancing walls fog sooner.
    int hdeg = heading_ >> 4, ang = wall_angle(w);
    int d = static_cast<int16_t>(ang - hdeg);
    if (d < 0) d = hdeg - ang;
    if (d > 180) d = 360 - d;
    if (d > 120) d = 180 - d;
    const int fogd = std::max(1, 110 - (d >> 1));

    // 1. Vertices in reverse order: P[0] = wall end, P[len] = wall start.
    int n = w.len + 1;
    std::vector<int> vx(static_cast<size_t>(n)), vz(static_cast<size_t>(n));
    for (int k = 0; k < n; ++k) {
        ViewPoint v = xform_local(w.x + (w.len - k) * w.dx, w.y + (w.len - k) * w.dy, item.off_x, item.off_z);
        vx[static_cast<size_t>(k)] = v.x;
        vz[static_cast<size_t>(k)] = v.z;
    }
    int reject = multi ? 12 : 10;
    if (vz[0] < reject && vz[static_cast<size_t>(n - 1)] < reject) return;

    // 2. Near clip at z = 12; only one end is ever clipped.
    int b = 0;
    while (b < n && vz[static_cast<size_t>(b)] < 12) ++b;
    if (b == n) return;
    if (b != 0) {
        size_t p = static_cast<size_t>(b - 1), q = static_cast<size_t>(b);
        int dz = vz[q] - vz[p];
        if (dz) vx[p] = (vx[q] - vx[p]) * (12 - vz[p]) / dz + vx[p];
        vz[p] = 12;
    } else {
        int e = n - 1;
        while (e >= 0 && vz[static_cast<size_t>(e)] < 12) --e;
        if (e != n - 1) {
            size_t p = static_cast<size_t>(e + 1), q = static_cast<size_t>(e);
            int dz = vz[q] - vz[p];
            if (dz) vx[p] = (vx[q] - vx[p]) * (12 - vz[p]) / dz + vx[p];
            vz[p] = 12;
            n = e + 2;
        }
    }

    // 3. Project.
    std::vector<int> sx(static_cast<size_t>(n)), ytop(static_cast<size_t>(n)), ybot(static_cast<size_t>(n));
    for (size_t k = 0; k < static_cast<size_t>(n); ++k) {
        sx[k] = proj_x(vx[k], vz[k]);
        ytop[k] = proj_y(w.top(), cam_z_, vz[k]);
        ybot[k] = proj_y(w.z, cam_z_, vz[k]);
    }

    // 4. Back face: drawn mirrored-order only if the (first) texture is double sided.
    Style first = blk.wall_style(w, item.variant, 0);
    uint8_t first_flags = 0;
    wall_texture(first, first_flags);
    if (sx[0] > sx[static_cast<size_t>(n - 1)]) {
        if (!(first_flags & TextureFlags::DoubleSided)) return;
        std::reverse(sx.begin(), sx.end());
        std::reverse(ytop.begin(), ytop.end());
        std::reverse(ybot.begin(), ybot.end());
        std::swap(vz[0], vz[static_cast<size_t>(n - 1)]);
    }

    // 5. End shades from the full list.
    int s0 = (vz[0] * 256) / fogd, s1 = (vz[static_cast<size_t>(n - 1)] * 256) / fogd;

    // 6. Keep the on-screen run of points (plus one either side).
    int a = 0;
    while (a < n && !in_view_x(sx[static_cast<size_t>(a)])) ++a;
    if (a == n) return;
    if (a == 0) a = 1;
    int last = a;
    while (last < n && in_view_x(sx[static_cast<size_t>(last)])) ++last;
    if (last >= n) last = n - 1;
    if (multi) last = n - 1;
    const int start = a - 1;

    // Texture per screen segment i (style i on screen segment i).
    auto seg_texture = [&](int i, uint8_t& flags) {
        return wall_texture(blk.wall_style(w, item.variant, multi ? i : 0), flags);
    };

    // wall_draw_span: columns across the kept run.
    int wt = sx[static_cast<size_t>(last)] - sx[static_cast<size_t>(start)];
    if (wt <= 0) return;
    s0 = std::clamp(s0, 0, 0xFFF);
    s1 = std::clamp(s1, 0, 0xFFF);
    int ds = (s1 - s0) / wt;
    int top = (ytop[static_cast<size_t>(start)] << 10) + 0x200;
    int dtop = ((ytop[static_cast<size_t>(last)] - ytop[static_cast<size_t>(start)]) << 10) / wt;
    int bot = (ybot[static_cast<size_t>(start)] << 10) + 0x200;
    int dbot = ((ybot[static_cast<size_t>(last)] - ybot[static_cast<size_t>(start)]) << 10) / wt;

    int seg = start, left = 0, frac = 0, ucol = 0, ustep = 0, ufrac = 0;
    const Indexed8* tex = nullptr;
    uint8_t tflags = 0;
    int x = sx[static_cast<size_t>(start)], s = s0;
    for (int cnt = wt; cnt > 0 && x < view_.x1; --cnt) {
        if (--left <= 0) {
            while (left <= 0 && seg <= last - 1) {
                left = sx[static_cast<size_t>(seg + 1)] - sx[static_cast<size_t>(seg)];
                ++seg;
            }
            tex = seg_texture(seg - 1, tflags);
            ucol = 0;  // u restarts for every segment (frac does not)
            if (left > 0 && tex) {
                ustep = (tex->w - 1) / left;
                ufrac = (((tex->w - 1) % left) << 10) / left;
            }
        }
        if (x >= view_.x0 && tex) {
            int y0 = top >> 10, y1 = (bot >> 10) + 1;
            if (view_.y1 > y0 && view_.y0 < y1) {
                const Colormap& cm = fog_.for_shade(s);
                int mip = tex->h < 60 ? 2 : tex->h < 120 ? 1 : 0;
                uint32_t vstep = vstep_for(y1 - y0) >> mip;
                uint32_t v = 0;
                if (y1 > view_.y1) y1 = view_.y1;
                if (view_.y0 > y0) { v = static_cast<uint32_t>(view_.y0 - y0) * vstep; y0 = view_.y0; }
                int col = std::min(ucol, tex->w - 1);
                bool transparent = tflags & TextureFlags::Transparent;
                for (int r = y0; r < y1; ++r, v += vstep) {
                    uint8_t t = tex->at(col, std::min(static_cast<int>(v >> 10), tex->h - 1));
                    if (!transparent || t) screen.at(x, r) = cm[t];
                }
            }
        }
        s += ds;
        ++x;
        top += dtop;
        bot += dbot;
        frac += ufrac;
        if (frac >= 0x400) { ucol += ustep + 1; frac &= 0x3FF; } else ucol += ustep;
    }
}

// draw_floor_poly 0x417b0 + floor_texture_mapper 0x44184 + span 0x36134.
void Renderer::draw_floor(const DrawItem& item, Indexed8& screen) {
    const Floor& f = item.block->floors[static_cast<size_t>(item.index)];
    const auto& styles = item.block->styles[static_cast<size_t>(item.variant)];
    size_t si = static_cast<size_t>(item.index);
    int tile = (si < styles.size() ? styles[si].sprite : f.tile) & 15;
    if (tile >= 15) return;
    const Indexed8& tex = level_.floor_tiles[static_cast<size_t>(tile)];

    const int h = f.z(), dh = h - cam_z_;
    // Cull: the data's winding says whether a quad is a floor (seen from above) or a roof.
    int y0g = static_cast<uint8_t>(f.verts[1]), y2g = static_cast<uint8_t>(f.verts[5]);
    if (!((h > cam_z_ && y0g < y2g) || (h < cam_z_ && y0g > y2g))) return;

    // Transform and near-clip at z = 15.
    struct V { int x, z; };
    std::vector<V> in, pts;
    for (int k = 0; k < 4; ++k) {
        ViewPoint v = xform_local(f.vx(k), f.vy(k), item.off_x, item.off_z);
        in.push_back({v.x, v.z});
    }
    for (size_t i = 0; i < in.size(); ++i) {
        V p = in[(i + in.size() - 1) % in.size()], c = in[i];
        bool pin = p.z >= 15, cin = c.z >= 15;
        if (pin != cin) {
            V out = cin ? p : c, inside = cin ? c : p;
            int dz = inside.z - out.z;
            V cl{out.x + (dz ? (inside.x - out.x) * (15 - out.z) / dz : 0), 15};
            pts.push_back(cl);
        }
        if (cin) pts.push_back(c);
    }
    if (pts.size() < 3) return;

    const size_t n = pts.size();
    std::vector<int> sx(n), sy(n), zv(n);
    for (size_t i = 0; i < n; ++i) {
        sx[i] = proj_x(pts[i].x, pts[i].z);
        sy[i] = proj_y(h, cam_z_, pts[i].z);
        zv[i] = pts[i].z;
    }
    size_t top = 0, bot = 0;
    int minx = sx[0], maxx = sx[0];
    for (size_t i = 0; i < n; ++i) {
        if (sy[i] <= sy[top]) top = i;
        if (sy[i] >= sy[bot]) bot = i;
        minx = std::min(minx, sx[i]);
        maxx = std::max(maxx, sx[i]);
    }
    if (sy[top] >= sy[bot] || view_.y0 >= sy[bot] || view_.y1 <= sy[top] || maxx < view_.x0 || minx > view_.x1) return;

    int sh_t = std::clamp((zv[top] * 256) / fog_distance_, 0, 0xFFF);
    int sh_b = std::clamp((zv[bot] * 256) / fog_distance_, 0, 0xFFF);
    int sh_step = (sh_b - sh_t) / (sy[bot] - sy[top]);

    const long long D = static_cast<long long>(dh) * 256;
    const long long S = -sin_, C = cos_;  // s32 0x8ed2c (= -sin), 0x8ed28 (= cos)
    const int k = f.tex_scale, sh9 = 9 + k, sl = 10 - k;
    const uint8_t flags = level_.floor_flags.flags[static_cast<size_t>(tile)];
    const int flow = static_cast<int>(flow_) & 0xFFFF;
    const int flow_u = (flags & 1) ? flow : 0, flow_v = (flags & 2) ? flow : 0;

    int ylast = std::min(sy[bot], view_.y1 - 1);
    int sh = sh_t;
    for (int y = sy[top]; y <= ylast; ++y, sh += sh_step) {
        if (y < view_.y0) continue;
        // Span extent from the polygon edges (22.10, truncating like the original).
        int xl = INT32_MAX, xr = INT32_MIN;
        for (size_t i = 0; i < n; ++i) {
            size_t j = (i + 1) % n;
            int ya = sy[i], yb = sy[j];
            if (ya == yb) {
                if (y == ya) { xl = std::min({xl, sx[i] << 10, sx[j] << 10}); xr = std::max({xr, sx[i] << 10, sx[j] << 10}); }
                continue;
            }
            size_t u = ya < yb ? i : j, l = ya < yb ? j : i;
            if (y < sy[u] || y > sy[l]) continue;
            int slope = ((sx[l] - sx[u]) << 10) / (sy[l] - sy[u]);
            int xx = (sx[u] << 10) + slope * (y - sy[u]);
            xl = std::min(xl, xx);
            xr = std::max(xr, xx);
        }
        if (xl > xr) continue;
        int x1 = xl >> 10, x2 = (xr >> 10) + 1;
        if (x2 <= view_.x0 || x1 >= view_.x1) continue;
        int div = row_divisor(y);
        if (div == 0) continue;
        long long dd = D / div;
        long long av = S * dd, bv = C * dd;
        int du, dv, base_u, base_v;
        const long long cx = cam_x_, cy = cam_y_;
        switch (f.rotation & 3) {
            case 0: du = static_cast<int>((-bv) >> sh9); dv = static_cast<int>((-av) >> sh9);
                    base_u = static_cast<int>((-((av >> 11) - cx)) << sl); base_v = static_cast<int>(((bv >> 11) + cy) << sl); break;
            case 1: du = static_cast<int>((-av) >> sh9); dv = static_cast<int>(bv >> sh9);
                    base_u = static_cast<int>(((bv >> 11) + cy) << sl); base_v = static_cast<int>(((av >> 11) - cx) << sl); break;
            case 2: du = static_cast<int>(bv >> sh9); dv = static_cast<int>(av >> sh9);
                    base_u = static_cast<int>(((av >> 11) - cx) << sl); base_v = static_cast<int>((-((bv >> 11) + cy)) << sl); break;
            default: du = static_cast<int>(av >> sh9); dv = static_cast<int>((-bv) >> sh9);
                    base_u = static_cast<int>((-((bv >> 11) + cy)) << sl); base_v = static_cast<int>((-((av >> 11) - cx)) << sl); break;
        }
        du = static_cast<int16_t>(du);
        dv = static_cast<int16_t>(dv);
        uint16_t u = static_cast<uint16_t>(du * (x1 - 160) + base_u + flow_u);
        uint16_t v = static_cast<uint16_t>(dv * (x1 - 160) + base_v + flow_v);
        if (x2 > view_.x1) x2 = view_.x1;
        if (x1 < view_.x0) {
            int t = view_.x0 - x1;
            u = static_cast<uint16_t>(u + du * t);
            v = static_cast<uint16_t>(v + dv * t);
            x1 = view_.x0;
        }
        const Colormap& cm = fog_.for_shade(sh);
        uint8_t* row = &screen.px[static_cast<size_t>(y) * kScreenW];
        for (int x = x1; x < x2; ++x) {
            row[x] = cm[tex.at((u >> 10) & 63, (v >> 10) & 63)];
            u = static_cast<uint16_t>(u + du);
            v = static_cast<uint16_t>(v + dv);
        }
    }
}

// spr_scale_blit 0x3b9c0 / _flip 0x3bc0c: dstH+1 rows, 22.10 column stepping.
void Renderer::scale_blit(const Indexed8& spr, int x0, int y0, int dst_w, int dst_h, const Colormap& cm, bool mirror,
                          Indexed8& screen) const {
    const int src_h = spr.h, src_w = spr.w;
    if (dst_w <= 0 || dst_h <= 0 || src_w <= 0 || src_h <= 0) return;
    if (x0 + dst_w <= view_.x0 || x0 > view_.x1) return;
    int ys = y0, ye = y0 + dst_h + 1;
    if (view_.y1 < y0 || view_.y0 >= ye) return;
    uint32_t vstep = static_cast<uint32_t>((src_h << 10) / dst_h);
    uint32_t vstart = 0;
    if (y0 < view_.y0) { vstart = vstep * static_cast<uint32_t>(view_.y0 - y0); ys = view_.y0; }
    if (ye > view_.y1) ye = view_.y1;
    if (ys >= ye) return;
    int col_adv = src_w / dst_w, fstep = ((src_w % dst_w) << 10) / dst_w, facc = 0, col = 0;
    int count = dst_w;
    if (x0 + count > view_.x1) count -= x0 + count - view_.x1;
    for (int x = x0; count > 0; ++x, --count) {
        int sc = mirror ? src_w - 1 - col : col;
        if (x >= view_.x0 && col < src_w) {
            uint32_t vv = vstart;
            for (int y = ys; y < ye; ++y, vv += vstep) {
                int row = static_cast<int>(vv >> 10);
                if (row >= src_h) break;
                uint8_t t = spr.at(sc, row);
                if (t) screen.at(x, y) = cm[t];
            }
        }
        facc += fstep;
        if (facc >= 0x400) { col += col_adv + 1; facc &= 0x3FF; } else col += col_adv;
    }
}

// actor_draw 0x2da48: exact rotation (no grid snap), centred, depth shade.
void Renderer::draw_actor(const DrawItem& item, Indexed8& screen) {
    const RenderActor& a = (*actors_)[static_cast<size_t>(item.index)];
    int lx = a.x & 511, ly = a.y & 511;
    int vx = -((lx * cos_ - ly * sin_) >> 11) - item.off_x;
    int vz = ((ly * cos_ + lx * sin_) >> 11) - item.off_z;
    if (vz <= 15) return;
    int sx = proj_x(vx, vz), sy = proj_y(a.z, cam_z_, vz);
    int s = (a.size << 7) / vz;
    if (s <= 20) return;
    int shade = std::min(vz >> 7, 15);
    const Colormap& cm = a.tint >= 0 && a.tint < 8 ? fog_.tints[static_cast<size_t>(a.tint)][static_cast<size_t>(shade)]
                                                    : fog_.maps[static_cast<size_t>(shade)];
    auto blit_part = [&](const SpriteBank* bank, int frame, int cx, int cy) {
        if (!bank || frame < 0 || static_cast<size_t>(frame) >= bank->frames.size()) return;
        const Indexed8& spr = bank->frames[static_cast<size_t>(frame)];
        int dst_w = (s * spr.w) >> 8, dst_h = (s * spr.h) >> 8;
        scale_blit(spr, cx - (dst_w >> 1), cy - (dst_h >> 1), dst_w, dst_h, cm, a.mirror, screen);
    };
    if (a.nparts <= 0) {
        blit_part(a.bank, a.frame, sx, sy);
        return;
    }
    for (int i = 0; i < a.nparts && i < static_cast<int>(a.parts.size()); ++i) {
        const RenderPart& p = a.parts[static_cast<size_t>(i)];
        int ox = (p.dx * s) >> 8, oy = (p.dy * s) >> 8;
        blit_part(p.bank, p.frame, a.mirror ? sx - ox : sx + ox, sy + oy);
    }
}

// obj_draw_world 0x42730 + spr_scale_blit 0x3b9c0.
void Renderer::draw_object(const DrawItem& item, Indexed8& screen) {
    const BlockObject& o = item.block->objects[static_cast<size_t>(item.index)];
    size_t set = level_.city != 2 ? 15 : static_cast<size_t>(std::clamp(6 + o.page, 6, 15));
    const auto& frames = level_.sprite_sets[set].frames;
    if (o.sprite >= frames.size()) return;
    const Indexed8& spr = frames[o.sprite];

    ViewPoint v = xform_local(o.x, o.y, item.off_x, item.off_z);
    // Contact test, before any culling (the player filters by speed sign).
    if (v.x > -50 && v.x < 50 && v.z > -100 && v.z < 100 && v.z != 0)
        object_hits_.push_back({v.x, v.z, o.page, o.sprite});
    if (v.z <= 12) return;
    int sx = proj_x(v.x, v.z), sy = proj_y(o.z, cam_z_, v.z);
    int k = (o.size << 10) / v.z;
    const Colormap& cm = fog_.for_shade(std::min((v.z * 4) / fog_distance_, 63) << 6);
    int src_h = static_cast<int8_t>(spr.h), src_w = static_cast<int8_t>(spr.w);  // header bytes are signed
    int dst_h = (src_h * k) >> 8, dst_w = (src_w * k) >> 8;
    if (dst_w <= 0 || dst_h <= 0) return;
    int x0 = sx - (dst_w >> 1), y0 = sy - dst_h;

    scale_blit(spr, x0, y0, dst_w, dst_h, cm, false, screen);
}

}  // namespace q
