#pragma once
// Software renderer for the 3D city view, following the original
// (render_view_cells 0x40e0c; notes/renderer_spec.md): the 7x7 cells around
// the camera are visited in a fixed far-to-near ring order, each block's BSP
// is walked far-side-first into a draw list, and the list is painted in order.

#include <array>
#include <cstdint>
#include <vector>

#include "core/image.h"
#include "world/anim.h"
#include "world/colormap.h"
#include "world/level.h"

namespace q {

struct Camera {
    double x = 0, y = 0;  // world units, 512 per map cell
    double z = 0;         // eye height; up is negative, street level eye = 0
    double heading = 0;   // degrees; 0 faces +y, 90 faces +x
};

// Clip window in screen pixels: columns [x0, x1), rows [y0, y1). The
// projection centre is always (160, 100) whatever the window (spec §9).
struct ViewWindow {
    int x0 = 0, x1 = kScreenW, y0 = 0, y1 = kScreenH;
};

// One sprite of a composite billboard (actor_draw flag 0x80): a part record
// {set, frame, dx, dy}, centred at (sx +/- dx*s>>8, sy + dy*s>>8).
struct RenderPart {
    const SpriteBank* bank = nullptr;
    int frame = 0;
    int dx = 0, dy = 0;
};

// A moving object drawn as a billboard (actor_draw 0x2da48): centred on its
// projected position, scale size*128/depth, shaded by depth (16 steps).
struct RenderActor {
    int x = 0, y = 0, z = 0;  // world units; z down-positive like everything else
    int size = 64;
    const SpriteBank* bank = nullptr;
    int frame = 0;
    bool mirror = false;      // also negates the parts' dx
    int tint = -1;            // 0..7 recolours the grey ramp; -1 = none
    // Composite: when nparts > 0 these are drawn (in order) instead of bank/frame.
    std::array<RenderPart, 2> parts{};
    int nparts = 0;
};

// A map object seen near the camera during the last render (render_draw_list
// 0x40a7c): the driving code reacts to the first one on the next frame.
struct ObjectHit {
    int view_x, view_z;  // lateral (+ right), depth
    int page, sprite;
};

struct ViewPoint {
    int16_t x, z;  // lateral (right is +), depth
};

class Renderer {
public:
    explicit Renderer(const Level& level);
    void render(const Camera& cam, Indexed8& screen, const std::vector<RenderActor>* actors = nullptr);
    // Driving view through the cab uses rows 37..149; the free camera uses the full screen.
    void set_view_window(const ViewWindow& w) { view_ = w; }
    // fog_distance (word 0x88c58) at the start of the next frame: the floors
    // and map objects drawn before the first wall use it; every wall sets its
    // own (by angle) and leaves 110 behind (render_draw_list 0x40d1a/0x40de4).
    // Only the bomb job's flash raises it (to 300; renderer_spec §8.5).
    void set_fog_distance(int f) { fog_distance_ = f; }
    int fog_distance() const { return fog_distance_; }
    // Advances flowing floors (water): the original adds 2 texels per frame;
    // here that is paced at 20 frames per second.
    void advance(double dt) {
        flow_ += 0x800 * 20.0 * dt;
        if (flow_ >= 65536.0) flow_ -= 65536.0;
        animator_.update(dt);
    }

    // Stats from the last frame, for the viewer's caption.
    int cells_drawn() const { return cells_drawn_; }
    // Objects within 50 units laterally and 100 units in depth (either side).
    const std::vector<ObjectHit>& object_hits() const { return object_hits_; }
    size_t items_drawn() const { return items_.size(); }

private:
    struct DrawItem {
        enum class Kind : uint8_t { Wall, Floor, Object, Actor } kind;
        const Block* block;
        int index;     // wall / floor / object index within the block
        int variant;   // style list
        int16_t off_x, off_z;    // -V0: the cell's (0,0) corner in view space, negated
        int16_t cam_lx, cam_ly;  // camera in the cell's local coordinates
    };

    // Per-frame view state
    void setup_view(const Camera& cam);
    ViewPoint xform(int px, int py) const;
    ViewPoint xform_local(int lx, int ly, int16_t off_x, int16_t off_z) const;

    void collect_cell(int dx, int dy);
    void visit(const Block& block, const BlockBsp& bsp, int node, const DrawItem& base,
               const std::vector<std::vector<int>>& leaf_objects);

    void draw_item(const DrawItem& item, Indexed8& screen);
    void draw_wall(const DrawItem& item, Indexed8& screen);
    void draw_floor(const DrawItem& item, Indexed8& screen);
    void draw_object(const DrawItem& item, Indexed8& screen);
    void draw_actor(const DrawItem& item, Indexed8& screen);
    void scale_blit(const Indexed8& spr, int x0, int y0, int dst_w, int dst_h, const Colormap& cm, bool mirror,
                    Indexed8& screen) const;
    void draw_sky(Indexed8& screen);
    int row_divisor(int y) const;
    bool in_view_x(int x) const;
    const Indexed8* wall_texture(Style st, uint8_t& flags) const;

    const Level& level_;
    // Static map objects assigned to BSP leaves, per block: leaf node -> object indices.
    std::vector<std::vector<std::vector<int>>> leaf_objects_;

    int cam_x_ = 0, cam_y_ = 0, cam_z_ = 0, heading_ = 0;
    int cos_ = 0, sin_ = 0;
    std::array<ViewPoint, 17> tab_x_{}, tab_y_{};
    std::vector<DrawItem> items_;
    int cells_drawn_ = 0;

    FogTables fog_;
    std::array<int, 201> row_div_{};
    double flow_ = 0;
    int fog_distance_ = 110;  // (the original's first frame starts at 100; the port at 110, as after any wall)
    ViewWindow view_;
    TextureAnimator animator_;
    std::vector<ObjectHit> object_hits_;
    const std::vector<RenderActor>* actors_ = nullptr;
    std::vector<std::vector<int>> dynamic_leaves_;  // per BSP node of the cell being collected
};

}  // namespace q
