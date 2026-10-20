#include "world/bsp.h"

#include <cmath>
#include <cstdint>

namespace q {
namespace {

// seg_intersect_test (0x3f074). Returns true when the infinite line through
// segment a crosses segment b strictly inside (10%..90% of its length), i.e.
// choosing a as splitter would cut b. Near-parallel lines never cut.
bool line_cuts_segment(const double* a, const double* b) {
    double dbx = b[2] - b[0], dby = b[3] - b[1];
    double dax = a[2] - a[0], day = a[3] - a[1];
    double ex = a[0] - b[0], ey = a[1] - b[1];
    double den = dby * dax - dbx * day;
    if (den < 0.1 && den > -0.1) return false;
    double t = (-ex * day + dax * ey) / den;
    return t > 0.1 && t < 0.9;
}

void put_be32(std::vector<uint8_t>* trace, int v) {
    if (!trace) return;
    auto u = static_cast<uint32_t>(v);
    trace->push_back(static_cast<uint8_t>(u >> 24));
    trace->push_back(static_cast<uint8_t>(u >> 16));
    trace->push_back(static_cast<uint8_t>(u >> 8));
    trace->push_back(static_cast<uint8_t>(u));
}

// __CHP + fistp: truncate toward zero. A NaN or out-of-range value gives the
// x87 "integer indefinite" 0x80000000 (a zero-length wall's normal is NaN).
int chop(double v) {
    double t = std::trunc(v);
    if (!(t >= -2147483648.0 && t <= 2147483647.0)) return INT32_MIN;
    return static_cast<int>(t);
}

}  // namespace

BlockBsp BspBuilder::build(const Block& block, std::vector<uint8_t>* trace) {
    size_t n = block.walls.size() + block.floors.size();
    if (scratch_.size() < n) scratch_.resize(n);

    // Walls first, then floors, as in load_city_blk_build_bsp (0x4289c).
    size_t i = 0;
    for (size_t w = 0; w < block.walls.size(); ++w, ++i) {
        const Wall& wall = block.walls[w];
        Poly& p = scratch_[i];
        p.type = 0;
        p.v[0] = wall.x;
        p.v[1] = wall.y;
        p.v[2] = wall.x2();
        p.v[3] = wall.y2();
        p.zmin = wall.top();
        p.zmax = wall.z;
        p.src = static_cast<int>(w);
    }
    for (size_t f = 0; f < block.floors.size(); ++f, ++i) {
        const Floor& fl = block.floors[f];
        Poly& p = scratch_[i];
        p.type = 2;
        for (int k = 0; k < 4; ++k) {
            p.v[static_cast<size_t>(2 * k)] = fl.vx(k);
            p.v[static_cast<size_t>(2 * k + 1)] = fl.vy(k);
        }
        p.zmin = fl.z();
        p.src = static_cast<int>(f);
    }

    // The list is linked backwards: head = last record.
    std::vector<int> list;
    for (size_t k = n; k-- > 0;) list.push_back(static_cast<int>(k));
    BlockBsp out;
    out.root = make(std::move(list), out, trace);
    return out;
}

int BspBuilder::make(std::vector<int> list, BlockBsp& out, std::vector<uint8_t>* trace) {
    int id = static_cast<int>(out.nodes.size());
    out.nodes.emplace_back();
    if (list.empty()) return id;  // empty leaf

    // Pick the first polygon that cuts no other polygon.
    int chosen = -1;
    size_t index = 0;
    for (; index < list.size(); ++index) {
        const Poly& cand = scratch_[static_cast<size_t>(list[index])];
        bool cuts = false;
        for (int other_id : list) {
            const Poly& other = scratch_[static_cast<size_t>(other_id)];
            if (&other == &cand) continue;
            if (cand.type == 0) {
                if (other.type == 0) {
                    cuts = line_cuts_segment(cand.v.data(), other.v.data());
                } else {
                    // The game tests the candidate's own 4 "edges" (for a wall:
                    // its segment plus stale vertices) against the floor's first edge.
                    for (int k = 0; k < 4 && !cuts; ++k) {
                        int k2 = (k + 1) % 4;
                        double edge[4] = {cand.v[static_cast<size_t>(2 * k)], cand.v[static_cast<size_t>(2 * k + 1)],
                                          cand.v[static_cast<size_t>(2 * k2)], cand.v[static_cast<size_t>(2 * k2 + 1)]};
                        cuts = line_cuts_segment(edge, other.v.data());
                    }
                }
                if (cuts) break;
            } else if (other.type == 0) {
                // A floor cuts a wall whose height range spans it.
                if (other.zmin + 0.1 < cand.zmin && other.zmax - 0.1 > cand.zmin) {
                    cuts = true;
                    break;
                }
            }
        }
        if (!cuts) {
            chosen = list[index];
            break;
        }
    }
    if (trace) trace->push_back(static_cast<uint8_t>(index));

    if (chosen < 0) {
        ++out.truncated;  // the game drops these polygons
        return id;
    }

    const Poly& sp = scratch_[static_cast<size_t>(chosen)];
    BspNode node;
    node.poly = sp.src;
    if (sp.type == 0) {
        node.kind = BspNode::Kind::Wall;
        node.x = chop(sp.v[0]);
        node.y = chop(sp.v[1]);
        double a = sp.v[1] - sp.v[3];
        double b = sp.v[2] - sp.v[0];
        double inv = 1.0 / std::sqrt(a * a + b * b);
        node.nx = chop(a * inv * 256.0);
        node.ny = chop(b * inv * 256.0);
        put_be32(trace, node.x);
        put_be32(trace, node.y);
        put_be32(trace, node.nx);
        put_be32(trace, node.ny);
    } else {
        node.kind = BspNode::Kind::Floor;
        node.z = chop(sp.zmin);
        put_be32(trace, node.z);
    }

    // Classify the rest; lists are rebuilt by prepending, reversing the order.
    std::vector<int> back, front;
    for (int other_id : list) {
        if (other_id == chosen) continue;
        const Poly& o = scratch_[static_cast<size_t>(other_id)];
        int side = 0;
        if (sp.type == 0) {
            if (o.type == 0) {
                side = chop((sp.v[0] - o.v[0]) * node.nx + (sp.v[1] - o.v[1]) * node.ny);
                if (side == 0) side = chop((sp.v[0] - o.v[2]) * node.nx + (sp.v[1] - o.v[3]) * node.ny);
            } else {
                for (int k = 0; k < 4 && side == 0; ++k)
                    side = chop((sp.v[1] - o.v[static_cast<size_t>(2 * k + 1)]) * node.ny +
                                (sp.v[0] - o.v[static_cast<size_t>(2 * k)]) * node.nx);
            }
        } else {
            side = chop(o.zmin - sp.zmin);
            if (side == 0 && o.type == 0) side = chop(o.zmax - sp.zmin);
        }
        int s = side < 0 ? -1 : 1;
        if (trace) trace->push_back(static_cast<uint8_t>(s));
        (s < 0 ? back : front).insert((s < 0 ? back : front).begin(), other_id);
    }

    int b = make(std::move(back), out, trace);
    int f = make(std::move(front), out, trace);
    node.back = b;
    node.front = f;
    out.nodes[static_cast<size_t>(id)] = node;
    return id;
}

}  // namespace q
