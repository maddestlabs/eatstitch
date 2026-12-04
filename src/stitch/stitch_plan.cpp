#include "eatstitch/stitch/stitch_plan.hpp"
#include "eatstitch/io/brother_palette.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace eatstitch {

StitchBounds StitchPlan::compute_bounds() const {
    StitchBounds b;
    float min_x = std::numeric_limits<float>::max();
    float min_y = std::numeric_limits<float>::max();
    float max_x = std::numeric_limits<float>::lowest();
    float max_y = std::numeric_limits<float>::lowest();

    for (const auto& block : blocks) {
        for (const auto& st : block.stitches) {
            if (st.op == StitchOp::Stitch || st.op == StitchOp::Jump || st.op == StitchOp::Trim) {
                min_x = std::min(min_x, st.x_mm);
                min_y = std::min(min_y, st.y_mm);
                max_x = std::max(max_x, st.x_mm);
                max_y = std::max(max_y, st.y_mm);
                b.valid = true;
            }
        }
    }
    if (b.valid) {
        b.min_x = min_x;
        b.min_y = min_y;
        b.max_x = max_x;
        b.max_y = max_y;
    }
    return b;
}

size_t StitchPlan::total_stitch_count() const {
    size_t n = 0;
    for (const auto& block : blocks) {
        for (const auto& st : block.stitches) {
            if (st.op == StitchOp::Stitch) ++n;
        }
    }
    return n;
}

size_t StitchPlan::total_jump_count() const {
    size_t n = 0;
    for (const auto& block : blocks) {
        for (const auto& st : block.stitches) {
            if (st.op == StitchOp::Jump || st.op == StitchOp::Trim) ++n;
        }
    }
    return n;
}

bool StitchPlan::fits_in_hoop(float hoop_w_mm, float hoop_h_mm) const {
    StitchBounds b = compute_bounds();
    if (!b.valid) return true;
    float half_w = 0.5f * hoop_w_mm;
    float half_h = 0.5f * hoop_h_mm;
    return (b.min_x >= -half_w - 0.05f) && (b.max_x <= half_w + 0.05f) &&
           (b.min_y >= -half_h - 0.05f) && (b.max_y <= half_h + 0.05f);
}

void StitchPlan::center_at_origin() {
    StitchBounds b = compute_bounds();
    if (!b.valid) return;
    float cx = b.center_x();
    float cy = b.center_y();
    for (auto& block : blocks) {
        for (auto& st : block.stitches) {
            st.x_mm -= cx;
            st.y_mm -= cy;
        }
    }
}

StitchPlan StitchPlan::create_demo_design() {
    StitchPlan plan;
    plan.name = "Eatstitch Demo";

    constexpr float kPi = 3.14159265358979323846f;

    // Block 1: Tatami filled rounded badge (Deep Navy / Prussian Blue)
    {
        ColorBlock blk;
        blk.brother_index = 1; // Prussian Blue
        blk.color = brother_palette_color(blk.brother_index);
        blk.thread_name = brother_palette_name(blk.brother_index);

        const float rx = 34.0f;
        const float ry = 34.0f;
        const float row_spacing = 0.45f;
        const float stitch_len = 3.2f;
        int row_idx = 0;
        bool first = true;

        for (float y = -ry + 0.6f; y <= ry - 0.6f; y += row_spacing, ++row_idx) {
            float t = y / ry;
            float half_x = rx * std::sqrt(std::max(0.0f, 1.0f - t * t));
            if (half_x < 0.8f) continue;

            float x0 = (row_idx % 2 == 0) ? -half_x : half_x;
            float x1 = (row_idx % 2 == 0) ? half_x : -half_x;
            float dir = (x1 >= x0) ? 1.0f : -1.0f;
            float span = std::abs(x1 - x0);
            float stagger = (static_cast<float>(row_idx % 4) / 4.0f) * stitch_len;

            if (first) {
                blk.stitches.push_back({x0, y, StitchOp::Jump});
                first = false;
            }
            blk.stitches.push_back({x0, y, StitchOp::Stitch});
            for (float d = stagger; d < span; d += stitch_len) {
                if (d > 0.35f) {
                    blk.stitches.push_back({x0 + dir * d, y, StitchOp::Stitch});
                }
            }
            blk.stitches.push_back({x1, y, StitchOp::Stitch});
        }
        plan.blocks.push_back(std::move(blk));
    }

    // Block 2: Satin column circular border (Harvest Gold)
    {
        ColorBlock blk;
        blk.brother_index = 58; // Harvest Gold
        blk.color = brother_palette_color(blk.brother_index);
        blk.thread_name = brother_palette_name(blk.brother_index);

        const float r_inner = 32.2f;
        const float r_outer = 36.2f;
        const int steps = 480;
        for (int i = 0; i <= steps; ++i) {
            float a = (2.0f * kPi * static_cast<float>(i)) / static_cast<float>(steps);
            float r = (i % 2 == 0) ? r_inner : r_outer;
            float x = r * std::cos(a);
            float y = r * std::sin(a);
            if (i == 0) {
                blk.stitches.push_back({x, y, StitchOp::Jump});
            }
            blk.stitches.push_back({x, y, StitchOp::Stitch});
        }
        plan.blocks.push_back(std::move(blk));
    }

    // Block 3: Satin 5-point star centerpiece (Crimson / Carmine)
    // Routed like Ink/Stitch Satin Auto-Route: center-walk underlay out to each tip,
    // then satin-stitch back inward to the center hub -> zero jumps and zero stray lines!
    {
        ColorBlock blk;
        blk.brother_index = 48; // Carmine
        blk.color = brother_palette_color(blk.brother_index);
        blk.thread_name = brother_palette_name(blk.brother_index);

        const float r_tip = 24.0f;
        const float r_mid = 10.0f;
        blk.stitches.push_back({0.0f, 0.0f, StitchOp::Jump});
        blk.stitches.push_back({0.0f, 0.0f, StitchOp::Stitch});

        for (int arm = 0; arm < 5; ++arm) {
            float a_tip = -kPi * 0.5f + arm * (2.0f * kPi / 5.0f);
            float a_left = a_tip - (kPi / 5.0f);
            float a_right = a_tip + (kPi / 5.0f);

            float tx = r_tip * std::cos(a_tip);
            float ty = r_tip * std::sin(a_tip);
            float lx = r_mid * std::cos(a_left);
            float ly = r_mid * std::sin(a_left);
            float rx = r_mid * std::cos(a_right);
            float ry = r_mid * std::sin(a_right);

            // 1. Center-walk underlay from hub (0,0) out to tip (buried under satin)
            const int walk_steps = 8;
            for (int w = 1; w <= walk_steps; ++w) {
                float u = static_cast<float>(w) / static_cast<float>(walk_steps);
                blk.stitches.push_back({tx * u, ty * u, StitchOp::Stitch});
            }

            // 2. Satin stitches from tip back inward to the base valleys, ending at hub
            const int zig_steps = 46;
            for (int i = 0; i <= zig_steps; ++i) {
                float u = 1.0f - static_cast<float>(i) / static_cast<float>(zig_steps);
                float x = (i % 2 == 0) ? (lx + (tx - lx) * u) : (rx + (tx - rx) * u);
                float y = (i % 2 == 0) ? (ly + (ty - ly) * u) : (ry + (ty - ry) * u);
                blk.stitches.push_back({x, y, StitchOp::Stitch});
            }
            // Short hidden step back to hub (covered by adjacent arms)
            blk.stitches.push_back({0.0f, 0.0f, StitchOp::Stitch});
        }
        plan.blocks.push_back(std::move(blk));
    }

    // Block 4: Running stitch inner accent ring (White)
    {
        ColorBlock blk;
        blk.brother_index = 29; // White
        blk.color = brother_palette_color(blk.brother_index);
        blk.thread_name = brother_palette_name(blk.brother_index);

        const float r = 28.0f;
        const int segs = 90;
        for (int i = 0; i <= segs; ++i) {
            float a = (2.0f * kPi * static_cast<float>(i)) / static_cast<float>(segs);
            float x = r * std::cos(a);
            float y = r * std::sin(a);
            if (i == 0) blk.stitches.push_back({x, y, StitchOp::Jump});
            blk.stitches.push_back({x, y, StitchOp::Stitch});
        }
        plan.blocks.push_back(std::move(blk));
    }

    plan.center_at_origin();
    return plan;
}

} // namespace eatstitch
