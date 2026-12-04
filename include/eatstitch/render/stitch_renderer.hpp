#pragma once

#include "eatstitch/render/camera_2d.hpp"
#include "eatstitch/stitch/stitch_plan.hpp"

#include <cstdint>
#include <memory>
#include <vector>

struct GLFWwindow;

namespace eatstitch {

struct alignas(16) StitchInstance {
    float x0, y0, x1, y1;          // start/end coordinates in mm
    float r, g, b, width_mm;       // thread color (0..1) + thread width in mm
    float order_t;                 // normalized stitch order [0..1] for live simulator
    float is_jump;                 // 0.0 = stitch, 1.0 = jump/trim indicator
    float pad0;
    float pad1;
};

struct RenderFrameParams {
    Camera2D camera;
    float hoop_w_mm = 100.0f;
    float hoop_h_mm = 100.0f;
    bool out_of_hoop = false;
    float sim_progress = 1.0f;
    bool show_jumps = true;
};

// Converts a StitchPlan into GPU-ready instanced stitch segments.
inline std::vector<StitchInstance> build_stitch_instances(const StitchPlan& plan) {
    std::vector<StitchInstance> out;
    size_t total_ops = 0;
    for (const auto& blk : plan.blocks) total_ops += blk.stitches.size();
    out.reserve(total_ops);

    size_t stitch_idx = 0;
    const size_t total_stitches = std::max<size_t>(1, plan.total_stitch_count());

    bool has_prev = false;
    float prev_x = 0.0f;
    float prev_y = 0.0f;

    for (const auto& blk : plan.blocks) {
        float cr = static_cast<float>(blk.color.r) / 255.0f;
        float cg = static_cast<float>(blk.color.g) / 255.0f;
        float cb = static_cast<float>(blk.color.b) / 255.0f;
        has_prev = false; // Do not draw jump threads across separate color-change spools

        for (const auto& st : blk.stitches) {
            if (st.op == StitchOp::Stitch) {
                if (has_prev) {
                    float t = static_cast<float>(++stitch_idx) / static_cast<float>(total_stitches);
                    out.push_back({
                        prev_x, prev_y, st.x_mm, st.y_mm,
                        cr, cg, cb, 0.42f,
                        t, 0.0f, 0.0f, 0.0f
                    });
                }
                prev_x = st.x_mm;
                prev_y = st.y_mm;
                has_prev = true;
            } else if (st.op == StitchOp::Jump || st.op == StitchOp::Trim) {
                if (has_prev) {
                    float t = static_cast<float>(stitch_idx) / static_cast<float>(total_stitches);
                    out.push_back({
                        prev_x, prev_y, st.x_mm, st.y_mm,
                        0.95f, 0.45f, 0.25f, 0.14f,
                        t, 1.0f, 0.0f, 0.0f
                    });
                }
                prev_x = st.x_mm;
                prev_y = st.y_mm;
                has_prev = true;
            }
        }
    }
    return out;
}

class StitchRenderer {
public:
    virtual ~StitchRenderer() = default;
    virtual bool init(GLFWwindow* window, int fb_width, int fb_height) = 0;
    virtual void resize(int fb_width, int fb_height) = 0;
    virtual void upload_plan(const StitchPlan& plan) = 0;
    virtual void render(const RenderFrameParams& params) = 0;
    virtual void shutdown() = 0;
};

std::unique_ptr<StitchRenderer> create_stitch_renderer();

} // namespace eatstitch
