#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace eatstitch {

struct ColorRGB {
    uint8_t r = 0;
    uint8_t g = 0;
    uint8_t b = 0;
};

enum class StitchOp : uint8_t {
    Stitch = 0,
    Jump,
    Trim,
    Stop,
    ColorChange,
    End
};

struct StitchPoint {
    float x_mm = 0.0f;
    float y_mm = 0.0f;
    StitchOp op = StitchOp::Stitch;
};

struct ColorBlock {
    ColorRGB color{30, 80, 180};
    std::string thread_name;
    uint8_t brother_index = 1; // 1..64 PEC palette index
    std::vector<StitchPoint> stitches;
};

struct HoopPreset {
    const char* name;
    float width_mm;
    float height_mm;
};

inline constexpr HoopPreset kBrotherHoops[] = {
    {"4x4 in (100x100 mm)",  100.0f, 100.0f},
    {"5x7 in (130x180 mm)",  130.0f, 180.0f},
    {"6x10 in (160x260 mm)", 160.0f, 260.0f},
    {"8x12 in (200x300 mm)", 200.0f, 300.0f},
};
inline constexpr int kBrotherHoopCount = 4;

struct StitchBounds {
    float min_x = 0.0f;
    float min_y = 0.0f;
    float max_x = 0.0f;
    float max_y = 0.0f;
    bool valid = false;

    float width() const { return valid ? (max_x - min_x) : 0.0f; }
    float height() const { return valid ? (max_y - min_y) : 0.0f; }
    float center_x() const { return valid ? 0.5f * (min_x + max_x) : 0.0f; }
    float center_y() const { return valid ? 0.5f * (min_y + max_y) : 0.0f; }
};

struct StitchPlan {
    std::string name = "Untitled";
    std::vector<ColorBlock> blocks;

    StitchBounds compute_bounds() const;
    size_t total_stitch_count() const;
    size_t total_jump_count() const;
    bool fits_in_hoop(float hoop_w_mm, float hoop_h_mm) const;
    void center_at_origin();

    // Generates a multi-color procedural sample design (tatami leaf/badge, satin ring, running detail)
    // so the viewer and simulator can be inspected immediately before loading external files.
    static StitchPlan create_demo_design();
};

} // namespace eatstitch
